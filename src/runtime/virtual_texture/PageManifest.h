#pragma once

/**
 * @file PageManifest.h
 * @brief Canonical V1 manifest and Assets envelope construction shared by page store workers.
 */

#include "Horo/VirtualTexture/PageStore.h"

#include <algorithm>
#include <string_view>

namespace Horo::VirtualTexture::Detail {
    inline constexpr std::string_view Magic = "HOROVTX1";
    inline constexpr std::size_t HeaderBytes = Magic.size() + 10 * 4 + 5 * 8 + 2 * 32;
    inline constexpr std::size_t PackBytes = 16 + 32 + 32 + 8;
    inline constexpr std::size_t RangeBytes = 3 * 4 + 3 * 8 + 2 * 32;

    /** @brief Every nonempty V1 texture has at least one pack and one logical page, before envelope overhead. */
    inline constexpr std::size_t MinimumManifestBytes = HeaderBytes + PackBytes + RangeBytes;

    /** @brief Visits every coordinate in canonical order after inventory size validation. */
    template <class Visitor> Result<void> VisitPages(const ImportRequest &source, const std::uint32_t mipCount, Visitor visit) {
        const auto edge = source.settings.pageSize;
        auto width = source.width;
        auto height = source.height;
        for (std::uint32_t mip = 0; mip < mipCount; ++mip) {
            for (std::uint32_t y = 0; y <= (height - 1) / edge; ++y) {
                for (std::uint32_t x = 0; x <= (width - 1) / edge; ++x) {
                    if (auto result = visit(PageCoordinate{mip, x, y}); result.HasError())
                        return result;
                }
            }
            width = std::max(1U, width / 2);
            height = std::max(1U, height / 2);
        }
        return Result<void>::Success();
    }

    /** @brief Keeps mutable candidates inside cook and verification workers. */
    struct GenerationBuilder final {
        static std::shared_ptr<PageGeneration> Begin(const ImportPlan &image, PageEncoding encoding) {
            return std::make_shared<PageGeneration>(PageGeneration::Admission{}, image, encoding);
        }

        static PageEncoding Restore(const ImportRequest &source, const TargetProfile &profile, std::size_t bytes) {
            return PageEncoding::FromValidated(source, profile, bytes);
        }
    };

    /** @brief Stable role, geometry and dependency evidence for one cook invocation. */
    struct ManifestInputs final {
        const ImportRequest &source;
        const TargetProfile &profile;
        const PageCookOptions &options;
        const PageEncoding &encoding;
        Sha256Digest sourceDigest;
    };

    /** @brief Derives the exact cache identity for an envelope on both sides of publication. */
    [[nodiscard]] Result<Assets::AssetCookCacheKey> ArtifactKey(const ManifestInputs &inputs, Assets::AssetId id,
                                                                const Assets::AssetTypeId &type);

    /** @brief Classifies a differing root without interpreting untrusted pack counts or page ranges. */
    [[nodiscard]] PageCacheCondition ClassifyManifest(std::span<const std::uint8_t> envelope, const PageArtifact &expected);

    /** @brief Calculates the exact manifest payload length before allocating the page inventory. */
    [[nodiscard]] Result<std::size_t> ManifestBytes(std::size_t pages, std::size_t packs, std::size_t maximum);

    /** @brief Derives a stable pack identity from the parent asset and canonical zero-based ordinal. */
    [[nodiscard]] Assets::AssetId PackId(Assets::AssetId source, std::uint64_t ordinal) noexcept;

    /** @brief Builds a complete, verified generic envelope for the root or one derived pack. */
    [[nodiscard]] Result<PageArtifact> SealArtifact(const ManifestInputs &inputs, Assets::AssetId id, std::vector<std::uint8_t> payload,
                                                    std::size_t remaining);

    /** @brief Serializes a complete page inventory with explicit little-endian lengths and no padding. */
    [[nodiscard]] Result<PageArtifact> SealManifest(const ManifestInputs &inputs, const PageGeneration &generation, std::size_t remaining);
}  // namespace Horo::VirtualTexture::Detail
