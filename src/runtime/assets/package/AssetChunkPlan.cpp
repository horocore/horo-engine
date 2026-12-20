#include "Horo/Assets/AssetChunkPlan.h"

#include <algorithm>
#include <memory>
#include <queue>
#include <ranges>
#include <utility>

namespace Horo::Assets {
    namespace {
        const ErrorDomainId Domain{"horo.asset"};
        const ErrorCodeDescriptor InvalidId{Domain, ErrorCode{"asset.chunk.invalid_id"}, ErrorSeverity::Error, "Chunk identity is invalid.",
                                            "Use a lowercase portable chunk ID."};
        const ErrorCodeDescriptor InvalidPlan{Domain, ErrorCode{"asset.chunk.invalid_plan"}, ErrorSeverity::Error,
                                              "Release chunk plan is invalid.", "Check chunk roles and membership."};
        const ErrorCodeDescriptor ResourceLimit{Domain, ErrorCode{"asset.chunk.resource_limit"}, ErrorSeverity::Error,
                                                "Release chunk plan exceeds its finite bounds.", "Reduce the chunk graph."};
        const ErrorCodeDescriptor DependencyInvalid{Domain, ErrorCode{"asset.chunk.dependency_invalid"}, ErrorSeverity::Error,
                                                    "Release chunk dependency graph is invalid.", "Remove missing or cyclic edges."};
        const ErrorCodeDescriptor SelectionInvalid{Domain, ErrorCode{"asset.chunk.selection_invalid"}, ErrorSeverity::Error,
                                                   "Installed chunk selection is invalid.",
                                                   "Check base version, dependencies, mount priorities, and pending removal."};

        [[nodiscard]] bool IsChunkId(const std::string_view text) noexcept {
            if (text.empty() || text.size() > 64U || text.front() < 'a' || text.front() > 'z')
                return false;
            return std::ranges::all_of(text, [](const unsigned char ch) {
                return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
            });
        }

        [[nodiscard]] bool IsKnownKind(const AssetChunkKind kind) noexcept {
            using enum AssetChunkKind;
            switch (kind) {
                case Base:
                case Optional:
                case Language:
                case Dlc:
                case DedicatedServer:
                    return true;
            }
            return false;
        }

        [[nodiscard]] bool IsZeroDigest(const Sha256Digest &digest) noexcept {
            return std::ranges::all_of(digest.bytes, [](const std::uint8_t byte) {
                return byte == 0U;
            });
        }

        /** @brief Temporary reverse edges into a fixed, ID-sorted graph. Definitions stay owned by the caller. */
        struct ChunkNode final {
            const AssetChunkDefinition *chunk;
            std::size_t remaining{};
            std::vector<std::size_t> dependents{};

            [[nodiscard]] const AssetChunkId &Id() const noexcept {
                return chunk->id;
            }
        };

        /** @brief Resolve each edge once. Mount priority applies to installed selections, not the complete release catalog. */
        [[nodiscard]] bool IndexDependencies(std::span<ChunkNode> graph, const bool mounting) {
            for (std::size_t index = 0; index < graph.size(); ++index) {
                auto &node = graph[index];
                node.remaining = node.chunk->dependencies.size();
                for (const auto &id : node.chunk->dependencies) {
                    auto required = std::ranges::lower_bound(graph, id, {}, &ChunkNode::Id);
                    if (required == graph.end() || required->Id() != id ||
                        (mounting && required->chunk->mountPriority > node.chunk->mountPriority))
                        return false;
                    required->dependents.push_back(index);
                }
            }
            return true;
        }

        /** @brief Validate dependency closure and acyclicity, optionally emitting a dependency-first mount order. */
        [[nodiscard]] bool TraverseChunks(std::span<ChunkNode> graph, std::vector<AssetChunkId> *mountOrder = nullptr) {
            if (!IndexDependencies(graph, mountOrder != nullptr))
                return false;
            // Canonical indices break equal-priority ties by ID without copying or comparing ID strings.
            const auto later = [graph](std::size_t left, std::size_t right) {
                return std::pair{graph[left].chunk->mountPriority, left} > std::pair{graph[right].chunk->mountPriority, right};
            };
            std::priority_queue<std::size_t, std::vector<std::size_t>, decltype(later)> ready(later);
            for (std::size_t index = 0; index < graph.size(); ++index)
                if (graph[index].remaining == 0)
                    ready.push(index);

            std::size_t visited{};
            while (!ready.empty()) {
                const auto &finished = graph[ready.top()];
                ready.pop();
                ++visited;
                if (mountOrder)
                    mountOrder->push_back(finished.Id());
                for (const auto index : finished.dependents)
                    if (--graph[index].remaining == 0)
                        ready.push(index);
            }
            return visited == graph.size();
        }

        /** @brief Finds a chunk in the canonical release plan without accepting unknown IDs. */
        [[nodiscard]] const AssetChunkDefinition *FindChunk(const AssetChunkPlan &plan, const AssetChunkId &id) {
            const auto chunks = plan.Chunks();
            const auto found = std::ranges::lower_bound(chunks, id, {}, &AssetChunkDefinition::id);
            return found != chunks.end() && found->id == id ? std::to_address(found) : nullptr;
        }

        /** @brief Tests exact ID membership without relying on caller order. */
        [[nodiscard]] bool ContainsId(const std::span<const AssetChunkId> ids, const AssetChunkId &id) {
            return std::ranges::find(ids, id) != ids.end();
        }

        /** @brief Check the selected base and compatible chunks before indexing the selected subgraph. */
        [[nodiscard]] bool CollectSelection(const AssetChunkPlan &plan, const std::span<const AssetChunkId> selected,
                                            const Sha256Digest &baseManifest, std::vector<ChunkNode> &graph) {
            const AssetChunkDefinition *base = nullptr;
            for (const auto &id : selected) {
                const auto *chunk = FindChunk(plan, id);
                if (!chunk || (chunk->requiredBaseManifest && chunk->requiredBaseManifest != baseManifest))
                    return false;
                if (chunk->kind == AssetChunkKind::Base) {
                    if (base)
                        return false;
                    base = chunk;
                }
                graph.push_back({chunk});
            }
            if (!base || std::ranges::any_of(graph, [base](const ChunkNode &node) {
                return node.chunk->mountPriority < base->mountPriority;
            }))
                return false;
            std::ranges::sort(graph, {}, &ChunkNode::Id);
            return std::ranges::adjacent_find(graph, {}, &ChunkNode::Id) == graph.end();
        }
    }  // namespace

    /** @copydoc AssetChunkId::AssetChunkId */
    AssetChunkId::AssetChunkId(std::string value) : value_(std::move(value)) {}

    /** @copydoc AssetChunkId::Parse */
    Result<AssetChunkId> AssetChunkId::Parse(const std::string_view text) {
        if (!IsChunkId(text))
            return Result<AssetChunkId>::Failure(MakeError(InvalidId));
        return Result<AssetChunkId>::Success(AssetChunkId{std::string{text}});
    }

    /** @copydoc AssetChunkId::Value */
    const std::string &AssetChunkId::Value() const noexcept {
        return value_;
    }

    /** @copydoc AssetChunkPlan::AssetChunkPlan */
    AssetChunkPlan::AssetChunkPlan(std::vector<AssetChunkDefinition> chunks) : chunks_(std::move(chunks)) {}

    /** @copydoc AssetChunkPlan::Create */
    Result<AssetChunkPlan> AssetChunkPlan::Create(const std::span<const AssetChunkDefinition> definitions,
                                                  const AssetChunkPlanLimits &limits) {
        if (limits.maximumChunks == 0U || limits.maximumAssets == 0U || limits.maximumDependenciesPerChunk == 0U || definitions.empty())
            return Result<AssetChunkPlan>::Failure(MakeError(InvalidPlan));
        if (definitions.size() > limits.maximumChunks)
            return Result<AssetChunkPlan>::Failure(MakeError(ResourceLimit));

        // Check the borrowed inventory before copying any nested asset or dependency arrays.
        std::size_t assetCount{};
        for (const auto &chunk : definitions) {
            if (chunk.assets.size() > limits.maximumAssets - assetCount || chunk.dependencies.size() > limits.maximumDependenciesPerChunk)
                return Result<AssetChunkPlan>::Failure(MakeError(ResourceLimit));
            assetCount += chunk.assets.size();
        }
        std::vector<AssetChunkDefinition> chunks(definitions.begin(), definitions.end());
        std::ranges::sort(chunks, {}, &AssetChunkDefinition::id);
        std::vector<AssetId> allAssets;
        allAssets.reserve(assetCount);
        for (auto &chunk : chunks) {
            if (!IsChunkId(chunk.id.Value()) || !IsKnownKind(chunk.kind) ||
                (chunk.kind == AssetChunkKind::Dlc && !chunk.requiredBaseManifest.has_value()) ||
                ((chunk.kind == AssetChunkKind::Base || chunk.kind == AssetChunkKind::DedicatedServer) &&
                 chunk.requiredBaseManifest.has_value()) ||
                (chunk.requiredBaseManifest.has_value() && IsZeroDigest(*chunk.requiredBaseManifest)) || chunk.assets.empty())
                return Result<AssetChunkPlan>::Failure(MakeError(InvalidPlan));
            std::ranges::sort(chunk.assets);
            if (std::ranges::adjacent_find(chunk.assets) != chunk.assets.end() || !std::ranges::all_of(chunk.assets, &AssetId::IsValid))
                return Result<AssetChunkPlan>::Failure(MakeError(InvalidPlan));
            allAssets.insert(allAssets.end(), chunk.assets.begin(), chunk.assets.end());

            std::ranges::sort(chunk.dependencies);
            if (std::ranges::adjacent_find(chunk.dependencies) != chunk.dependencies.end() ||
                std::ranges::binary_search(chunk.dependencies, chunk.id))
                return Result<AssetChunkPlan>::Failure(MakeError(DependencyInvalid));
        }
        if (std::ranges::adjacent_find(chunks, {}, &AssetChunkDefinition::id) != chunks.end())
            return Result<AssetChunkPlan>::Failure(MakeError(InvalidPlan));
        std::ranges::sort(allAssets);
        if (std::ranges::adjacent_find(allAssets) != allAssets.end())
            return Result<AssetChunkPlan>::Failure(MakeError(InvalidPlan));
        std::vector<ChunkNode> graph;
        graph.reserve(chunks.size());
        for (const auto &chunk : chunks)
            graph.push_back({&chunk});
        if (!TraverseChunks(graph))
            return Result<AssetChunkPlan>::Failure(MakeError(DependencyInvalid));
        return Result<AssetChunkPlan>::Success(AssetChunkPlan{std::move(chunks)});
    }

    /** @copydoc AssetChunkPlan::Chunks */
    std::span<const AssetChunkDefinition> AssetChunkPlan::Chunks() const noexcept {
        return chunks_;
    }

    /** @copydoc ResolveAssetChunkMountOrder */
    Result<std::vector<AssetChunkId>> ResolveAssetChunkMountOrder(const AssetChunkPlan &plan, const std::span<const AssetChunkId> selected,
                                                                  const Sha256Digest &baseManifest) {
        const auto invalid = [] {
            return Result<std::vector<AssetChunkId>>::Failure(MakeError(SelectionInvalid));
        };
        if (selected.empty() || IsZeroDigest(baseManifest) || selected.size() > plan.Chunks().size())
            return invalid();

        std::vector<ChunkNode> graph;
        graph.reserve(selected.size());
        if (!CollectSelection(plan, selected, baseManifest, graph))
            return invalid();
        std::vector<AssetChunkId> order;
        order.reserve(graph.size());
        if (!TraverseChunks(graph, &order))
            return invalid();
        return Result<std::vector<AssetChunkId>>::Success(std::move(order));
    }

    /** @copydoc PlanAssetChunkRemoval */
    Result<std::vector<AssetChunkId>> PlanAssetChunkRemoval(const AssetChunkPlan &plan, const std::span<const AssetChunkId> installed,
                                                            const AssetChunkId &removed, const Sha256Digest &baseManifest) {
        if (const auto current = ResolveAssetChunkMountOrder(plan, installed, baseManifest);
            current.HasError() || !ContainsId(installed, removed))
            return Result<std::vector<AssetChunkId>>::Failure(MakeError(SelectionInvalid));
        std::vector<AssetChunkId> remaining;
        remaining.reserve(installed.size() - 1U);
        for (const auto &id : installed)
            if (id != removed)
                remaining.push_back(id);
        if (remaining.empty())
            return Result<std::vector<AssetChunkId>>::Success({});
        return ResolveAssetChunkMountOrder(plan, remaining, baseManifest);
    }
}  // namespace Horo::Assets
