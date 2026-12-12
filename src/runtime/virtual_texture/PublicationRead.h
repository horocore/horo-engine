#pragma once

/**
 * @file PublicationRead.h
 * @brief Shared error boundary for warm and cold texture publication reads.
 */

#include "Horo/Assets/AssetProvider.h"

namespace Horo::VirtualTexture::Detail {
    /** @brief Reads one published envelope, preserving provider failures beneath the VTX admission decision. */
    [[nodiscard]] Result<std::vector<std::uint8_t>> ReadPublication(const Assets::IAssetProvider &provider, Assets::AssetId id,
                                                                    const CancellationToken &stop);
}  // namespace Horo::VirtualTexture::Detail
