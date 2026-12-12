#pragma once

/**
 * @file PublicationRead.h
 * @brief Shared error boundary for warm and cold texture publication reads.
 */

#include "Horo/VirtualTexture/PageProvider.h"

namespace Horo::VirtualTexture::Detail {
    /** @brief Checks selection and provider budgets before reserving replacement or reading a root. */
    [[nodiscard]] Result<void> ValidateSelection(const PageOpenRequest &request, PageProviderLimits limits);

    /** @brief Reads one published envelope, preserving provider failures beneath the VTX admission decision. */
    [[nodiscard]] Result<std::vector<std::uint8_t>> ReadPublication(const Assets::IAssetProvider &provider, Assets::AssetId id,
                                                                    const CancellationToken &stop);
}  // namespace Horo::VirtualTexture::Detail
