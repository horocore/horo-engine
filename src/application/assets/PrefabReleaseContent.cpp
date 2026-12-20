#include "Horo/Application/PrefabSceneCookHost.h"
#include "Horo/Prefab/CookedPrefab.h"
#include "Horo/Prefab/PrefabErrors.h"

#include <algorithm>
#include <map>
#include <new>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>

namespace Horo::Application {
    namespace {
        constexpr std::size_t MaximumExtensionBytes = 16'384;
        using Json = nlohmann::ordered_json;

        using Chunk = Assets::AssetChunkDefinition;

        /** @brief Maps each cooked asset to its unique chunk in the frozen player plan. */
        class ReleaseChunks final {
        public:
            explicit ReleaseChunks(const Assets::AssetChunkPlan &plan) : chunks_(plan.Chunks()) {
                for (const auto &chunk : chunks_) {
                    if (chunk.kind == Assets::AssetChunkKind::Base)
                        bases_.push_back(&chunk);
                    for (const auto &asset : chunk.assets)
                        owners_.emplace(asset, &chunk);
                }
            }

            /** @brief Selects only chunks guaranteed to accompany this scene or spawnable template. */
            bool Select(const Assets::AssetId &asset) {
                const auto owner = owners_.find(asset);
                if (owner == owners_.end() || bases_.empty())
                    return false;
                available_.clear();
                std::vector<const Chunk *> pending;
                Enqueue(owner->second, pending);
                // Every player mount includes a base, even when optional chunks omit that explicit edge.
                MountRequirements mount;
                if (bases_.size() == 1) {
                    mount.base = bases_.front();
                    Enqueue(mount.base, pending);
                }
                while (!pending.empty()) {
                    const auto *chunk = pending.back();
                    pending.pop_back();
                    if (!mount.Accept(*chunk) || !EnqueueDependencies(*chunk, pending))
                        return false;
                }
                return !mount.base || std::ranges::all_of(available_, [base = mount.base](const Chunk *chunk) {
                    return chunk->mountPriority >= base->mountPriority;
                });
            }

            /** @brief Tests membership without treating unrelated optional content as a required resource. */
            [[nodiscard]] bool Contains(const Assets::AssetId &asset) const {
                const auto owner = owners_.find(asset);
                return owner != owners_.end() && available_.contains(owner->second);
            }

        private:
            /** @brief Each mount has one compatible base and manifest requirement, independent of other roots. */
            struct MountRequirements final {
                const Chunk *base{};
                std::optional<Sha256Digest> requiredBase;

                bool Accept(const Chunk &chunk) {
                    if (chunk.kind == Assets::AssetChunkKind::Base) {
                        if (base && base != &chunk)
                            return false;
                        base = &chunk;
                    }
                    if (chunk.requiredBaseManifest) {
                        if (requiredBase && requiredBase != chunk.requiredBaseManifest)
                            return false;
                        requiredBase = chunk.requiredBaseManifest;
                    }
                    return true;
                }
            };

            /** @brief Schedule each reachable chunk at most once for this selection. */
            void Enqueue(const Chunk *chunk, std::vector<const Chunk *> &pending) {
                if (available_.insert(chunk).second)
                    pending.push_back(chunk);
            }

            /** @brief Require every dependency to be present no later than its dependent chunk. */
            bool EnqueueDependencies(const Chunk &chunk, std::vector<const Chunk *> &pending) {
                for (const auto &id : chunk.dependencies) {
                    const auto required = std::ranges::lower_bound(chunks_, id, {}, &Chunk::id);
                    if (required == chunks_.end() || required->id != id || required->mountPriority > chunk.mountPriority)
                        return false;
                    Enqueue(&*required, pending);
                }
                return true;
            }

            std::span<const Chunk> chunks_;
            std::map<Assets::AssetId, const Chunk *> owners_;
            std::vector<const Chunk *> bases_;
            std::set<const Chunk *> available_;
        };

        /** @brief Resolves one exact required artifact against the sorted, verified generation inventory. */
        const Assets::AssetCookManifestEntry *ResolveDependency(std::span<const Assets::AssetCookManifestEntry> entries,
                                                                const Assets::AssetDependency &dependency) {
            const auto found = std::ranges::lower_bound(entries, dependency.id, {}, &Assets::AssetCookManifestEntry::assetId);
            return found != entries.end() && found->assetId == dependency.id && found->assetType == dependency.expectedType ? &*found
                                                                                                                            : nullptr;
        }

        /** @brief Verifies exact v6 child revisions in the same bounded release generation. */
        Result<void> VerifySceneChildren(const Runtime::RuntimeSceneDefinition &scene,
                                         const Assets::AssetCookGenerationContents &generation, const Assets::AssetCookLimits &limits,
                                         const ReleaseChunks &chunks, const CancellationToken &cancellation) {
            if (scene.ChildScenes().empty())
                return Result<void>::Success();
            const auto type = Assets::AssetTypeId::Parse("core.scene").Value();
            std::set<Assets::AssetId> verified;
            const std::span inventory{generation.entries};
            for (const auto &child : scene.ChildScenes()) {
                if (cancellation.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(PrefabSceneCookErrors::Cancelled));
                if (!verified.insert(child.asset).second)
                    continue;
                const auto *entry = ResolveDependency(inventory, {child.asset, type});
                if (!entry || !chunks.Contains(child.asset))
                    return Result<void>::Failure(MakeError(Prefab::PrefabErrors::DependencyUnavailable));
                const auto index = static_cast<std::size_t>(entry - inventory.data());
                const auto envelope = Assets::DecodeCookedArtifact(generation.artifacts[index], limits);
                if (envelope.HasError())
                    return Result<void>::Failure(envelope.ErrorValue());
                const auto decoded = SceneCook::DecodeCookedChildScene(envelope.Value().payload, child);
                if (decoded.HasError())
                    return Result<void>::Failure(decoded.ErrorValue());
            }
            return Result<void>::Success();
        }

        /** @brief Checks typed prefab and Scene closure against the exact envelope digests packaged here. */
        Result<void> VerifyRuntimeArtifact(const Assets::AssetCookManifestEntry &entry, const std::span<const std::uint8_t> bytes,
                                           const Assets::AssetCookLimits &limits, const Assets::AssetCookGenerationContents &generation,
                                           const ReleaseChunks &chunks, const CancellationToken &cancellation) {
            const std::span inventory{generation.entries};
            const auto envelope = Assets::DecodeCookedArtifact(bytes, limits);
            if (envelope.HasError())
                return Result<void>::Failure(envelope.ErrorValue());
            if (entry.assetType.Value() == "core.prefab") {
                const auto profile = Prefab::PrefabLimitProfile::Create({}).Value();
                const auto prefab = Prefab::CookedPrefab::Parse(std::as_bytes(std::span{envelope.Value().payload}), entry.assetId, profile);
                if (prefab.HasError())
                    return Result<void>::Failure(prefab.ErrorValue());
                for (const auto &dependency : prefab.Value().Data().dependencies) {
                    if (!chunks.Contains(dependency.asset.id))
                        return Result<void>::Failure(MakeError(Prefab::PrefabErrors::DependencyUnavailable));
                    const auto *resolved = ResolveDependency(inventory, dependency.asset);
                    if (!resolved || resolved->artifactHash != dependency.artifactDigest)
                        return Result<void>::Failure(MakeError(Prefab::PrefabErrors::DependencyRevisionMismatch));
                }
            } else {
                const auto scene = SceneCook::DecodeCookedSceneWithEmbeddedRevision(envelope.Value().payload,
                                                                                    SceneCook::SceneDefinitionIdForAsset(entry.assetId));
                if (scene.HasError())
                    return Result<void>::Failure(scene.ErrorValue());
                for (const auto &dependency : scene.Value().AssetDependencies()) {
                    if (!chunks.Contains(dependency.id) || !ResolveDependency(inventory, dependency))
                        return Result<void>::Failure(MakeError(Prefab::PrefabErrors::DependencyUnavailable));
                }
                return VerifySceneChildren(scene.Value(), generation, limits, chunks, cancellation);
            }
            return Result<void>::Success();
        }

        /** @brief Projects verified Scene and template digests in canonical manifest order. */
        Result<Json> ProjectReleaseEvidence(const Assets::AssetCookGenerationContents &generation, const Assets::AssetCookLimits &limits,
                                            std::span<const Assets::AssetId> roots, const Assets::AssetChunkPlan &plan,
                                            const CancellationToken &cancellation) {
            ReleaseChunks chunks{plan};
            auto records = Json::array();
            std::size_t remainingRoots = roots.size();
            for (std::size_t index = 0; index < generation.entries.size(); ++index) {
                if (cancellation.IsCancellationRequested())
                    return Result<Json>::Failure(MakeError(PrefabSceneCookErrors::Cancelled));
                const auto &entry = generation.entries[index];
                const auto &type = entry.assetType.Value();
                if (type == "core.prefab") {
                    if (!std::ranges::binary_search(roots, entry.assetId))
                        return Result<Json>::Failure(MakeError(PrefabSceneCookErrors::Invalid));
                    --remainingRoots;
                } else if (type != "core.scene") {
                    continue;
                }
                constexpr std::string_view EmptyRecord{R"({"id":"","type":"","envelope":""})"};
                constexpr std::size_t MinimumRecordBytes = EmptyRecord.size() + 36 + 71 + std::string_view{"core.scene"}.size();
                if (records.size() >= MaximumExtensionBytes / MinimumRecordBytes)
                    return Result<Json>::Failure(MakeError(Prefab::PrefabErrors::PayloadTooLarge));
                if (!chunks.Select(entry.assetId))
                    return Result<Json>::Failure(MakeError(Prefab::PrefabErrors::DependencyUnavailable));
                if (const auto checked =
                        VerifyRuntimeArtifact(entry, generation.artifacts[index], limits, generation, chunks, cancellation);
                    checked.HasError())
                    return Result<Json>::Failure(checked.ErrorValue());
                records.push_back({{"id", entry.assetId.ToString()}, {"type", type}, {"envelope", FormatSha256(entry.artifactHash)}});
            }
            if (remainingRoots)
                return Result<Json>::Failure(MakeError(Prefab::PrefabErrors::DependencyUnavailable));
            return Result<Json>::Success(std::move(records));
        }

        /** @brief Bound the inventory before copying caller-owned release inputs. */
        Result<std::size_t> ExpectedAssetCount(const Assets::AssetChunkPlan &chunks, const Assets::AssetArchiveLimits &bounds,
                                               std::size_t maximumAssets) {
            if (chunks.Chunks().size() > bounds.maximumChunks)
                return Result<std::size_t>::Failure(MakeError(Prefab::PrefabErrors::PayloadTooLarge));
            std::size_t expectedAssets{};
            for (const auto &chunk : chunks.Chunks()) {
                if (chunk.assets.size() > maximumAssets - expectedAssets ||
                    chunk.dependencies.size() > Assets::AssetChunkPlanLimits{}.maximumDependenciesPerChunk)
                    return Result<std::size_t>::Failure(MakeError(Prefab::PrefabErrors::PayloadTooLarge));
                expectedAssets += chunk.assets.size();
            }
            return Result<std::size_t>::Success(expectedAssets);
        }

        /** @brief Pin unique valid spawnable roots in manifest order before any filesystem callback. */
        Result<std::vector<Assets::AssetId>> PinRuntimeRoots(std::span<const Assets::AssetId> runtimePrefabRoots,
                                                             std::size_t expectedAssets) {
            if (runtimePrefabRoots.size() > expectedAssets)
                return Result<std::vector<Assets::AssetId>>::Failure(MakeError(PrefabSceneCookErrors::Invalid));
            std::vector<Assets::AssetId> roots(runtimePrefabRoots.begin(), runtimePrefabRoots.end());
            std::ranges::sort(roots);
            if (std::ranges::adjacent_find(roots) != roots.end() || !std::ranges::all_of(roots, &Assets::AssetId::IsValid))
                return Result<std::vector<Assets::AssetId>>::Failure(MakeError(PrefabSceneCookErrors::Invalid));
            return Result<std::vector<Assets::AssetId>>::Success(std::move(roots));
        }

        /** @brief Build the archive and its evidence from the same verified generation and frozen chunk plan. */
        Result<PreparedPrefabReleaseContent> PackageReleaseContent(const Assets::AssetCookGenerationContents &contents,
                                                                   const Assets::AssetChunkPlan &plan,
                                                                   const Assets::AssetCookGeneration &pinned,
                                                                   const Assets::AssetArchiveLimits &bounds, Json records,
                                                                   const CancellationToken &stop) {
            using Return = Result<PreparedPrefabReleaseContent>;
            std::vector<Assets::AssetArchiveInput> inputs;
            inputs.reserve(contents.entries.size());
            for (std::size_t index = 0; index < contents.entries.size(); ++index)
                inputs.emplace_back(contents.entries[index].assetId, contents.artifacts[index]);
            auto archive = Assets::BuildAssetArchive(plan, pinned.target, inputs, bounds);
            if (archive.HasError())
                return Return::Failure(archive.ErrorValue());
            if (stop.IsCancellationRequested())
                return Return::Failure(MakeError(PrefabSceneCookErrors::Cancelled));
            const auto digest = ComputeSha256(std::as_bytes(std::span{archive.Value()}));
            auto json = Json{{"target", pinned.target.Value()},
                             {"cookManifest", FormatSha256(pinned.manifestDigest)},
                             {"archive", FormatSha256(digest)},
                             {"assets", std::move(records)}}
                            .dump();
            if (stop.IsCancellationRequested())
                return Return::Failure(MakeError(PrefabSceneCookErrors::Cancelled));
            if (json.size() > MaximumExtensionBytes)
                return Return::Failure(MakeError(Prefab::PrefabErrors::PayloadTooLarge));
            return Return::Success({std::move(archive).Value(), {"horo.prefab.content", 1, std::move(json)}});
        }
    }  // namespace

    /** @copydoc PreparePrefabReleaseContent */
    Result<PreparedPrefabReleaseContent> PreparePrefabReleaseContent(const DurableFileSystem &files,
                                                                     const Release::ReleaseCookedPayload &cooked,
                                                                     const AssetCookTargetId &target, const Assets::AssetChunkPlan &chunks,
                                                                     std::span<const Assets::AssetId> runtimePrefabRoots,
                                                                     const Assets::AssetArchiveLimits &limits,
                                                                     const CancellationToken &cancellation) {
        using Return = Result<PreparedPrefabReleaseContent>;
        const auto stop = cancellation;
        const auto bounds = limits;
        if (stop.IsCancellationRequested())
            return Return::Failure(MakeError(PrefabSceneCookErrors::Cancelled));
        Assets::AssetCookLimits cookLimits;
        cookLimits.maximumArtifactBytes = std::min(cookLimits.maximumArtifactBytes, bounds.maximumAssetBytes);
        cookLimits.maximumAssets = std::min(cookLimits.maximumAssets, bounds.maximumAssets);
        const auto count = ExpectedAssetCount(chunks, bounds, cookLimits.maximumAssets);
        if (count.HasError())
            return Return::Failure(count.ErrorValue());
        if (!target.IsValid() || cooked.root.empty())
            return Return::Failure(MakeError(PrefabSceneCookErrors::Invalid));
        try {
            auto roots = PinRuntimeRoots(runtimePrefabRoots, count.Value());
            if (roots.HasError())
                return Return::Failure(roots.ErrorValue());
            // A filesystem callback can rebind any caller-owned release input.
            const auto plan = chunks;
            const Assets::AssetCookGeneration pinned{target, cooked.bytesDigest, cooked.root, count.Value()};
            auto loaded = Assets::ReadCookGenerationContents(files, pinned, bounds.maximumArchiveBytes, cookLimits, stop);
            if (stop.IsCancellationRequested())
                return Return::Failure(MakeError(PrefabSceneCookErrors::Cancelled));
            if (loaded.HasError())
                return Return::Failure(loaded.ErrorValue());
            auto &contents = loaded.Value();
            auto records = ProjectReleaseEvidence(contents, cookLimits, roots.Value(), plan, stop);
            if (records.HasError())
                return Return::Failure(records.ErrorValue());
            return PackageReleaseContent(contents, plan, pinned, bounds, std::move(records).Value(), stop);
        } catch (const std::bad_alloc &) {
            return Return::Failure(MakeError(Prefab::PrefabErrors::PayloadTooLarge));
        }
    }
}  // namespace Horo::Application
