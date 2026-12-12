#pragma once

/**
 * @file VirtualTexturePublication.h
 * @brief Publishes one verified virtual texture through the Assets generation writer.
 */

#include "Horo/Assets/AssetCookOutput.h"
#include "Horo/VirtualTexture/PageStore.h"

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
    [[nodiscard]] Result<Assets::AssetCookGeneration>
    PublishVirtualTexture(const VirtualTexturePublication &host, const VirtualTexture::PageGenerationLease &previous,
                          const VirtualTexture::PageGenerationLease &candidate, const CancellationToken &cancellation = {});
}  // namespace Horo::Application
