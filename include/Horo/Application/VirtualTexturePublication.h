#pragma once

/**
 * @file VirtualTexturePublication.h
 * @brief Publishes one verified virtual texture through the Assets generation writer.
 */

#include "Horo/Assets/AssetArchive.h"
#include "Horo/Assets/AssetCookOutput.h"
#include "Horo/VirtualTexture/PageStore.h"

#include <span>
#include <vector>

namespace Horo::Application {
    /** @brief Host-selected authority and bounds for replacing a texture inside a shared target generation. */
    struct VirtualTexturePublication final {
        std::filesystem::path targetRoot;
        AssetCookTargetId target;
        Assets::AssetCookLimits limits;
        std::size_t maximumGenerationBytes{};
        Assets::AssetCookPublicationPolicy policy; /**< Requires the live writer lease and a final source/profile freshness check. */
    };

    /**
     * @brief Replaces an exact prior root and its packs in one atomic Assets publication.
     * @param host Host-owned filesystem and writer lease, valid until the operation returns.
     * @param previous Expected selected texture, empty only on first insertion.
     * @param candidate Immutable, verified cook result for the same texture.
     * @param cancellation Stop signal rechecked immediately before the current-generation pointer changes.
     * @return Committed Assets generation or a typed rejection. A durability warning still denotes a committed generation.
     * @pre Call on a publication worker with exclusive ownership of the target writer lock.
     */
    [[nodiscard]] Result<Assets::AssetCookGeneration> PublishVirtualTexture(const VirtualTexturePublication &host,
                                                                            const VirtualTexture::PageGenerationLease &previous,
                                                                            const VirtualTexture::PageGenerationLease &candidate,
                                                                            const CancellationToken &cancellation = {});

    /** @brief Detached release candidate. The owner signs and publishes the expanded plan with its archive. */
    struct VirtualTextureArchive final {
        Sha256Digest cookManifest;   /**< Identity of the complete verified build output. */
        Assets::AssetChunkPlan plan; /**< Selected roots plus the exact packs in each texture's chunk. */
        std::vector<std::uint8_t> bytes;
    };

    /**
     * @brief Closes an explicit release selection over the packs in sealed texture manifests.
     * @param files Host-owned generation reader borrowed for this worker call.
     * @param generation Immutable published build output selected by the Release owner.
     * @param roots Authored chunk membership before derived texture packs. Ordinary assets are preserved.
     * @param textures Exact cook leases for all and only selected texture roots.
     * @param limits Bounds on input inventory, staging and resulting archive.
     * @param cancellation Stop signal rechecked before returning any staging bytes.
     * @return Complete package candidate or typed rejection without writing or selecting any release.
     */
    [[nodiscard]] Result<VirtualTextureArchive> StageVirtualTextureArchive(const DurableFileSystem &files,
                                                                           const Assets::AssetCookGeneration &generation,
                                                                           const Assets::AssetChunkPlan &roots,
                                                                           std::span<const VirtualTexture::PageGenerationLease> textures,
                                                                           const Assets::AssetArchiveLimits &limits,
                                                                           const CancellationToken &cancellation = {});

    /** @brief Explicit ordinary texture or material chosen by the host for an optional visual slot. */
    struct OrdinaryTextureFallback final {
        Assets::AssetId texture;     /**< Logical virtual texture in the authored root plan. */
        Assets::AssetId alternative; /**< Independently cooked ordinary texture or material. */
        Sha256Digest digest;         /**< Expected envelope digest of the alternative. */
    };

    /**
     * @brief Stages a headless or dedicated-server product without virtual texture pages or runtime services.
     * @param files Build-output reader borrowed on the release worker.
     * @param generation Exact published generation selected by Release.
     * @param roots Server-reachable ordinary assets and any declared optional texture slots.
     * @param fallbacks Host-selected ordinary replacements. No implicit replacement or quality downgrade is allowed.
     * @param limits Finite build-output and archive ceilings.
     * @param cancellation Stop signal rechecked before staging completes.
     * @return Verified nonvisual package candidate or failure when a required virtual asset remains reachable.
     */
    [[nodiscard]] Result<VirtualTextureArchive> StageNonVisualArchive(const DurableFileSystem &files,
                                                                      const Assets::AssetCookGeneration &generation,
                                                                      const Assets::AssetChunkPlan &roots,
                                                                      std::span<const OrdinaryTextureFallback> fallbacks,
                                                                      const Assets::AssetArchiveLimits &limits,
                                                                      const CancellationToken &cancellation = {});
}  // namespace Horo::Application
