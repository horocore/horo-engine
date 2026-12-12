#pragma once

/**
 * @file PageMetadata.h
 * @brief Shared geometry validation for decoded sources and sealed manifest metadata.
 */

#include "Horo/VirtualTexture/SourceImport.h"

namespace Horo::VirtualTexture::Detail {
    /** @brief Rejects incomplete host configuration before querying any source or publication. */
    inline bool Configured(const TargetProfile &profile) noexcept {
        return profile.target.IsValid() && profile.revision && profile.maxDimension && profile.maxSourceBytes && profile.maxPages;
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
