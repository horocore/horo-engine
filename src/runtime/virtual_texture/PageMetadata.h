#pragma once

/**
 * @file PageMetadata.h
 * @brief Shared geometry validation for decoded sources and sealed manifest metadata.
 */

#include "Horo/VirtualTexture/SourceImport.h"

#include <string_view>

namespace Horo::VirtualTexture::Detail {
    inline constexpr std::size_t MinimumPageEdge = 64;

    /** @brief Returns the first missing profile field or an empty path for a complete configuration. */
    inline std::string_view MissingProfileField(const TargetProfile &profile) noexcept {
        if (!profile.target.IsValid())
            return "/profile/target";
        if (!profile.revision)
            return "/profile/revision";
        if (!profile.maxDimension)
            return "/profile/maxDimension";
        if (!profile.maxSourceBytes)
            return "/profile/maxSourceBytes";
        if (!profile.maxPages)
            return "/profile/maxPages";
        if (profile.formats > PageFormats::Rgba8Only)
            return "/profile/formats";
        return {};
    }

    /** @brief Rejects incomplete configuration before any provider access. */
    inline bool Configured(const TargetProfile &profile) noexcept {
        return MissingProfileField(profile).empty();
    }

    /** @brief Validates identity, settings and dimensions without requiring the original image bytes. */
    [[nodiscard]] Result<ImportPlan> ValidateMetadata(const ImportRequest &request, std::uint64_t currentSourceRevision,
                                                      const TargetProfile &profile);

    /** @brief Returns a single bordered page extent after schema and format admission. */
    inline std::size_t PageBytes(const ImportPlan &plan) noexcept {
        const auto edge = plan.settings.pageSize + 2 * plan.settings.border;
        const std::size_t channels = plan.format == PixelFormat::R8 ? 1 : 4;
        return channels * edge * edge;
    }
}  // namespace Horo::VirtualTexture::Detail
