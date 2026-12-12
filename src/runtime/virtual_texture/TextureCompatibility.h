#pragma once

/**
 * @file TextureCompatibility.h
 * @brief Shared binding checks for source and sealed page providers.
 */

#include "Horo/VirtualTexture/TextureReference.h"

namespace Horo::VirtualTexture::Detail {
    /** @brief Checks an authored slot against validated image metadata and host capability admission. */
    [[nodiscard]] Result<void> MatchTextureReference(const TextureReference &reference, const ImportPlan &image, TextureTier admitted);
}  // namespace Horo::VirtualTexture::Detail
