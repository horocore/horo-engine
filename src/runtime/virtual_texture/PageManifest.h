#pragma once

/**
 * @file PageManifest.h
 * @brief Canonical V1 manifest and Assets envelope construction shared by page store workers.
 */

#include "Horo/VirtualTexture/PageStore.h"

namespace Horo::VirtualTexture::Detail {
    /** @brief Stable role, geometry and dependency evidence for one cook invocation. */
    struct ManifestInputs final {
        const ImportRequest &source;
        const TargetProfile &profile;
        const PageCookOptions &options;
        const PageEncoding &encoding;
        Sha256Digest sourceDigest;
    };

    /** @brief Classifies a differing root without interpreting untrusted pack counts or page ranges. */
    [[nodiscard]] PageCacheCondition ClassifyManifest(std::span<const std::uint8_t> envelope, const PageArtifact &expected);

    /** @brief Calculates the exact manifest payload length before allocating the page inventory. */
    [[nodiscard]] Result<std::size_t> ManifestBytes(std::size_t pages, std::size_t packs, std::size_t maximum);

    /** @brief Derives a stable pack identity from the parent asset and canonical zero-based ordinal. */
    [[nodiscard]] Assets::AssetId PackId(Assets::AssetId source, std::uint64_t ordinal) noexcept;

    /** @brief Builds a complete, verified generic envelope for the root or one derived pack. */
    [[nodiscard]] Result<PageArtifact> SealArtifact(const ManifestInputs &inputs, Assets::AssetId id,
                                                   std::vector<std::uint8_t> payload, std::size_t remaining);

    /** @brief Serializes a complete page inventory with explicit little-endian lengths and no padding. */
    [[nodiscard]] Result<PageArtifact> SealManifest(const ManifestInputs &inputs, const PageGeneration &generation,
                                                   std::size_t remaining);
}  // namespace Horo::VirtualTexture::Detail
