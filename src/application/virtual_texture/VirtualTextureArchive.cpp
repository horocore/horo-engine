#include "Horo/Application/VirtualTexturePublication.h"

#include <algorithm>
#include <map>
#include <new>
#include <stdexcept>

namespace Horo::Application {
    namespace {
        using namespace VirtualTexture;
        using Staged = Result<VirtualTextureArchive>;

        /** @brief Maps only host-selected roots and consumes each exact published artifact at most once. */
        struct ArchiveSelection final {
            Assets::AssetCookGenerationContents &contents;
            const CancellationToken &stop;
            std::map<Assets::AssetId, std::size_t> locations;
            std::map<Assets::AssetId, const PageGeneration *> textures;
            std::vector<Assets::AssetArchiveInput> inputs;

            /** @brief Rejects missing or reused IDs before copying any untrusted membership into the release plan. */
            Result<void> Take(const Assets::AssetId id, const PageArtifact *expected) {
                if (stop.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(ExtractionCancelled));
                const auto found = locations.find(id);
                if (found == locations.end())
                    return Result<void>::Failure(MakeError(ImportErrors::Stale, id.ToString() + " Missing or duplicate archive member."));
                const auto index = found->second;
                const auto &entry = contents.entries[index];
                auto &bytes = contents.artifacts[index];
                if (expected) {
                    if (entry.artifactHash != expected->digest || bytes != expected->envelope)
                        return Result<void>::Failure(MakeError(ImportErrors::Stale, id.ToString() + " Published texture changed."));
                } else if (entry.assetType.Value() == "core.vtx" || entry.assetType.Value() == "core.vtx.pack") {
                    return Result<void>::Failure(MakeError(ImportErrors::InvalidSource,
                        id.ToString() + " Select the sealed texture root. Packs are derived from that root."));
                }
                inputs.push_back({id, std::move(bytes)});
                locations.erase(found);
                return Result<void>::Success();
            }

            /** @brief Expands one validated chunk without changing its dependencies, priority or release role. */
            Result<void> Expand(Assets::AssetChunkDefinition &chunk) {
                const auto roots = chunk.assets.size();
                for (std::size_t i = 0; i < roots; ++i) {
                    const auto id = chunk.assets[i];
                    const auto found = textures.find(id);
                    const auto *texture = found == textures.end() ? nullptr : found->second;
                    if (auto added = Take(id, texture ? &texture->manifest : nullptr); added.HasError())
                        return added;
                    if (!texture)
                        continue;
                    for (const auto &pack : texture->packs) {
                        if (auto added = Take(pack.id, &pack); added.HasError())
                            return added;
                        chunk.assets.push_back(pack.id);
                    }
                    textures.erase(found);
                }
                return Result<void>::Success();
            }
        };

        /** @brief Uses the same build-output reader and generic chunk/archive validators as ordinary release assets. */
        Staged Assemble(const DurableFileSystem &files, const Assets::AssetCookGeneration &generation,
                        const Assets::AssetChunkPlan &roots, const std::span<const PageGenerationLease> textures,
                        const Assets::AssetArchiveLimits &limits, const CancellationToken &stop) {
            Assets::AssetCookLimits bounds;
            bounds.maximumArtifactBytes = std::min(bounds.maximumArtifactBytes, limits.maximumAssetBytes);
            bounds.maximumAssets = std::min(bounds.maximumAssets, limits.maximumAssets);
            const Assets::AssetChunkPlanLimits planLimits{limits.maximumChunks, bounds.maximumAssets};
            if (stop.IsCancellationRequested())
                return Staged::Failure(MakeError(ExtractionCancelled));
            if (!limits.maximumArchiveBytes || !bounds.maximumArtifactBytes || textures.size() > bounds.maximumAssets ||
                generation.artifactCount > bounds.maximumAssets || roots.Chunks().size() > planLimits.maximumChunks)
                return Staged::Failure(MakeError(ImportErrors::Capacity));
            auto available = bounds.maximumAssets;
            for (const auto &chunk : roots.Chunks()) {
                if (chunk.dependencies.size() > planLimits.maximumDependenciesPerChunk || chunk.assets.size() > available)
                    return Staged::Failure(MakeError(ImportErrors::Capacity));
                available -= chunk.assets.size();
            }

            Assets::AssetCookGenerationContents inventory;
            ArchiveSelection selection{inventory, stop, {}, {}, {}};
            for (const auto &lease : textures) {
                if (!lease || lease->image.profile.target != generation.target ||
                    !selection.textures.emplace(lease->manifest.id, lease.get()).second)
                    return Staged::Failure(MakeError(ImportErrors::InvalidSource, "Supply one exact cook lease per selected texture."));
                if (lease->packs.size() > available)
                    return Staged::Failure(MakeError(ImportErrors::Capacity));
                available -= lease->packs.size();
            }
            auto read = Assets::ReadCookGenerationContents(files, generation, limits.maximumArchiveBytes, bounds);
            if (read.HasError())
                return Staged::Failure(read.ErrorValue());
            inventory = std::move(read).Value();
            for (std::size_t i = 0; i < inventory.entries.size(); ++i)
                selection.locations.emplace(inventory.entries[i].assetId, i);
            std::vector<Assets::AssetChunkDefinition> chunks(roots.Chunks().begin(), roots.Chunks().end());
            for (auto &chunk : chunks)
                if (auto expanded = selection.Expand(chunk); expanded.HasError())
                    return Staged::Failure(expanded.ErrorValue());
            if (!selection.textures.empty())
                return Staged::Failure(MakeError(ImportErrors::InvalidSource, "A supplied texture is unreachable from the release plan."));
            auto plan = Assets::AssetChunkPlan::Create(chunks, planLimits);
            if (plan.HasError())
                return Staged::Failure(plan.ErrorValue());
            if (stop.IsCancellationRequested())
                return Staged::Failure(MakeError(ExtractionCancelled));
            auto bytes = Assets::BuildAssetArchive(plan.Value(), generation.target, selection.inputs, limits);
            if (bytes.HasError())
                return Staged::Failure(bytes.ErrorValue());
            if (stop.IsCancellationRequested())
                return Staged::Failure(MakeError(ExtractionCancelled));
            return Staged::Success({generation.manifestDigest, std::move(plan).Value(), std::move(bytes).Value()});
        }
    }  // namespace

    /** @copydoc StageVirtualTextureArchive */
    Result<VirtualTextureArchive> StageVirtualTextureArchive(const DurableFileSystem &files,
                                                           const Assets::AssetCookGeneration &generation,
                                                           const Assets::AssetChunkPlan &roots,
                                                           const std::span<const VirtualTexture::PageGenerationLease> textures,
                                                           const Assets::AssetArchiveLimits &limits,
                                                           const CancellationToken &cancellation) {
        try {
            return Assemble(files, generation, roots, textures, limits, cancellation);
        } catch (const std::bad_alloc &) {
            return Staged::Failure(MakeError(VirtualTexture::ImportErrors::Capacity));
        } catch (const std::length_error &) {
            return Staged::Failure(MakeError(VirtualTexture::ImportErrors::Capacity));
        }
    }
}  // namespace Horo::Application
