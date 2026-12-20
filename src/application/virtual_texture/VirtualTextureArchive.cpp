#include "Horo/Application/VirtualTexturePublication.h"

#include <algorithm>
#include <map>
#include <new>
#include <stdexcept>

namespace Horo::Application {
    namespace {
        using namespace VirtualTexture;
        using Staged = Result<VirtualTextureArchive>;

        enum class ArchiveProfile {
            Client,
            NonVisual
        };

        /** @brief An empty selection still has an explicit product profile. */
        struct ArchiveRequest final {
            ArchiveProfile profile;
            std::span<const PageGenerationLease> textures;
            std::span<const OrdinaryTextureFallback> fallbacks;
        };

        /** @brief Maps only host-selected roots and consumes each exact published artifact at most once. */
        struct ArchiveSelection final {
            Assets::AssetCookGenerationContents contents;
            const CancellationToken &stop;
            ArchiveProfile profile;
            std::map<Assets::AssetId, std::size_t> locations;
            std::map<Assets::AssetId, PageGenerationLease> textures;
            std::map<Assets::AssetId, OrdinaryTextureFallback> fallbacks;
            std::vector<Assets::AssetArchiveInput> inputs;

            ArchiveSelection(const CancellationToken &cancellation, ArchiveProfile selectedProfile)
                : stop(cancellation), profile(selectedProfile) {}

            /** @brief Own the exact fallback evidence before the first host read. */
            Result<void> CaptureFallbacks(std::span<const OrdinaryTextureFallback> choices) {
                for (const auto &item : choices) {
                    if (!item.texture.IsValid() || !item.alternative.IsValid() || item.texture == item.alternative ||
                        item.digest == Sha256Digest{} || !fallbacks.emplace(item.texture, item).second)
                        return Result<void>::Failure(
                            MakeError(ImportErrors::InvalidSource, "Specify one distinct, pinned fallback per slot."));
                }
                return Result<void>::Success();
            }

            /** @brief Pin the selected textures and charge derived pack membership against the remaining release budget. */
            Result<void> CaptureTextures(std::span<const PageGenerationLease> selected, const AssetCookTargetId &target,
                                         std::size_t available) {
                for (const auto &lease : selected) {
                    if (!lease || lease->image.profile.target != target || !textures.emplace(lease->manifest.id, lease).second)
                        return Result<void>::Failure(
                            MakeError(ImportErrors::InvalidSource, "Supply one exact cook lease per selected texture."));
                    if (lease->packs.size() > available)
                        return Result<void>::Failure(MakeError(ImportErrors::Capacity));
                    available -= lease->packs.size();
                }
                return Result<void>::Success();
            }

            /** @brief Index the complete verified publication before any member is consumed. */
            Result<void> LoadInventory(const DurableFileSystem &files, const Assets::AssetCookGeneration &generation,
                                       std::size_t maximumBytes, const Assets::AssetCookLimits &bounds) {
                auto read = Assets::ReadCookGenerationContents(files, generation, maximumBytes, bounds, stop);
                if (stop.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(ExtractionCancelled));
                if (read.HasError())
                    return Result<void>::Failure(read.ErrorValue());
                contents = std::move(read).Value();
                for (std::size_t i = 0; i < contents.entries.size(); ++i)
                    locations.emplace(contents.entries[i].assetId, i);
                return Result<void>::Success();
            }

            /** @brief Resolves only explicitly selected alternatives, even when the server cook omitted the client root. */
            Result<void> ApplyFallback(Assets::AssetId &id) {
                const auto choice = fallbacks.find(id);
                if (choice == fallbacks.end())
                    return Result<void>::Success();
                const auto original = locations.find(id);
                if (original != locations.end() && contents.entries[original->second].assetType.Value() != "core.vtx")
                    return Result<void>::Failure(MakeError(ImportErrors::InvalidSource, id.ToString() + " Not a virtual texture slot."));
                const auto &alternative = choice->second;
                const auto found = locations.find(alternative.alternative);
                if (found == locations.end() || contents.entries[found->second].artifactHash != alternative.digest)
                    return Result<void>::Failure(
                        MakeError(ImportErrors::Stale, alternative.alternative.ToString() + " Missing or superseded ordinary fallback."));
                const auto &type = contents.entries[found->second].assetType.Value();
                if (type != "core.texture" && type != "core.material")
                    return Result<void>::Failure(
                        MakeError(ImportErrors::Unsupported,
                                  alternative.alternative.ToString() + " Expected a cooked ordinary texture or material."));
                id = alternative.alternative;
                fallbacks.erase(choice);
                return Result<void>::Success();
            }

            /** @brief Resolve every chunk before Take consumes any location, including shared ordinary assets. */
            Result<void> ResolveFallbacks(std::span<Assets::AssetChunkDefinition> chunks) {
                if (fallbacks.empty())
                    return Result<void>::Success();
                for (auto &chunk : chunks) {
                    for (auto &id : chunk.assets) {
                        if (stop.IsCancellationRequested())
                            return Result<void>::Failure(MakeError(ExtractionCancelled));
                        if (auto resolved = ApplyFallback(id); resolved.HasError())
                            return resolved;
                    }
                    // Distinct slots may share one verified ordinary asset within a single release role.
                    std::ranges::sort(chunk.assets);
                    const auto duplicates = std::ranges::unique(chunk.assets);
                    chunk.assets.erase(duplicates.begin(), duplicates.end());
                }
                return Result<void>::Success();
            }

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
                } else if (profile == ArchiveProfile::NonVisual && entry.assetType.Value() == "core.vtx") {
                    return Result<void>::Failure(
                        MakeError(ImportErrors::Unsupported,
                                  id.ToString() + " Nonvisual products require an explicit ordinary texture or material fallback."));
                } else if (entry.assetType.Value() == "core.vtx" || entry.assetType.Value() == "core.vtx.pack") {
                    return Result<void>::Failure(
                        MakeError(ImportErrors::InvalidSource,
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
                    const auto *texture = found == textures.end() ? nullptr : found->second.get();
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

            /** @brief Require every supplied lease and fallback to be consumed by exactly one reachable root. */
            Result<void> SelectMembers(std::span<Assets::AssetChunkDefinition> chunks) {
                if (auto resolved = ResolveFallbacks(chunks); resolved.HasError())
                    return resolved;
                for (auto &chunk : chunks)
                    if (auto expanded = Expand(chunk); expanded.HasError())
                        return expanded;
                if (!textures.empty() || !fallbacks.empty())
                    return Result<void>::Failure(
                        MakeError(ImportErrors::InvalidSource, "A supplied texture is unreachable from the release plan."));
                return Result<void>::Success();
            }
        };

        /** @brief Bound the caller's root inventory before copying it or reserving optional page packs. */
        Result<std::size_t> RemainingPackCapacity(const Assets::AssetChunkPlan &roots, const Assets::AssetChunkPlanLimits &planLimits,
                                                  const ArchiveRequest &request) {
            using Capacity = Result<std::size_t>;
            if (request.textures.size() > planLimits.maximumAssets || request.fallbacks.size() > planLimits.maximumAssets ||
                roots.Chunks().size() > planLimits.maximumChunks)
                return Capacity::Failure(MakeError(ImportErrors::Capacity));
            auto available = planLimits.maximumAssets;
            for (const auto &chunk : roots.Chunks()) {
                if (!request.textures.empty() && chunk.kind == Assets::AssetChunkKind::DedicatedServer)
                    return Capacity::Failure(
                        MakeError(ImportErrors::Unsupported, "Stage client pages separately from the dedicated server."));
                if (chunk.dependencies.size() > planLimits.maximumDependenciesPerChunk || chunk.assets.size() > available)
                    return Capacity::Failure(MakeError(ImportErrors::Capacity));
                available -= chunk.assets.size();
            }
            return Capacity::Success(available);
        }

        /** @brief Validate the final membership and return only a completely built archive. */
        Staged BuildArchive(const Assets::AssetCookGeneration &generation, std::span<const Assets::AssetChunkDefinition> chunks,
                            const Assets::AssetChunkPlanLimits &planLimits, const Assets::AssetArchiveLimits &limits,
                            const ArchiveSelection &selection) {
            auto plan = Assets::AssetChunkPlan::Create(chunks, planLimits);
            if (plan.HasError())
                return Staged::Failure(plan.ErrorValue());
            if (selection.stop.IsCancellationRequested())
                return Staged::Failure(MakeError(ExtractionCancelled));
            auto bytes = Assets::BuildAssetArchive(plan.Value(), generation.target, selection.inputs, limits);
            if (bytes.HasError())
                return Staged::Failure(bytes.ErrorValue());
            if (selection.stop.IsCancellationRequested())
                return Staged::Failure(MakeError(ExtractionCancelled));
            return Staged::Success({generation.manifestDigest, std::move(plan).Value(), std::move(bytes).Value()});
        }

        /** @brief Uses the same build-output reader and generic chunk/archive validators as ordinary release assets. */
        Staged Assemble(const DurableFileSystem &files, const Assets::AssetCookGeneration generation, const Assets::AssetChunkPlan &roots,
                        const ArchiveRequest &request, const Assets::AssetArchiveLimits limits, const CancellationToken stop) {
            Assets::AssetCookLimits bounds;
            bounds.maximumArtifactBytes = std::min(bounds.maximumArtifactBytes, limits.maximumAssetBytes);
            bounds.maximumAssets = std::min(bounds.maximumAssets, limits.maximumAssets);
            const Assets::AssetChunkPlanLimits planLimits{limits.maximumChunks, bounds.maximumAssets};
            if (stop.IsCancellationRequested())
                return Staged::Failure(MakeError(ExtractionCancelled));
            if (!limits.maximumArchiveBytes || !bounds.maximumArtifactBytes || generation.artifactCount > bounds.maximumAssets)
                return Staged::Failure(MakeError(ImportErrors::Capacity));
            const auto available = RemainingPackCapacity(roots, planLimits, request);
            if (available.HasError())
                return Staged::Failure(available.ErrorValue());
            ArchiveSelection selection{stop, request.profile};
            if (auto captured = selection.CaptureFallbacks(request.fallbacks); captured.HasError())
                return Staged::Failure(captured.ErrorValue());
            if (auto captured = selection.CaptureTextures(request.textures, generation.target, available.Value()); captured.HasError())
                return Staged::Failure(captured.ErrorValue());
            std::vector<Assets::AssetChunkDefinition> chunks(roots.Chunks().begin(), roots.Chunks().end());
            if (auto loaded = selection.LoadInventory(files, generation, limits.maximumArchiveBytes, bounds); loaded.HasError())
                return Staged::Failure(loaded.ErrorValue());
            if (auto selected = selection.SelectMembers(chunks); selected.HasError())
                return Staged::Failure(selected.ErrorValue());
            return BuildArchive(generation, chunks, planLimits, limits, selection);
        }

        /** @brief Both release profiles use the same bounded staging and exception boundary. */
        Staged Stage(const DurableFileSystem &files, const Assets::AssetCookGeneration &generation, const Assets::AssetChunkPlan &roots,
                     const ArchiveRequest &request, const Assets::AssetArchiveLimits &limits, const CancellationToken &cancellation) {
            try {
                return Assemble(files, generation, roots, request, limits, cancellation);
            } catch (const std::bad_alloc &) {
                return Staged::Failure(MakeError(ImportErrors::Capacity));
            } catch (const std::length_error &) {
                return Staged::Failure(MakeError(ImportErrors::Capacity));
            }
        }
    }  // namespace

    /** @copydoc StageVirtualTextureArchive */
    Result<VirtualTextureArchive> StageVirtualTextureArchive(const DurableFileSystem &files, const Assets::AssetCookGeneration &generation,
                                                             const Assets::AssetChunkPlan &roots,
                                                             const std::span<const VirtualTexture::PageGenerationLease> textures,
                                                             const Assets::AssetArchiveLimits &limits,
                                                             const CancellationToken &cancellation) {
        return Stage(files, generation, roots, {ArchiveProfile::Client, textures, {}}, limits, cancellation);
    }

    /** @copydoc StageNonVisualArchive */
    Result<VirtualTextureArchive> StageNonVisualArchive(const DurableFileSystem &files, const Assets::AssetCookGeneration &generation,
                                                        const Assets::AssetChunkPlan &roots,
                                                        const std::span<const OrdinaryTextureFallback> fallbacks,
                                                        const Assets::AssetArchiveLimits &limits, const CancellationToken &cancellation) {
        return Stage(files, generation, roots, {ArchiveProfile::NonVisual, {}, fallbacks}, limits, cancellation);
    }
}  // namespace Horo::Application
