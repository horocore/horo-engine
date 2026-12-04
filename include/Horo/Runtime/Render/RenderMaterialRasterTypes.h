#pragma once

/** @file RenderMaterialRasterTypes.h @brief Shared bounds and region for material raster passes. */

#include <cstddef>
#include <cstdint>

namespace Horo::Render {
    /** @brief Maximum material draws admitted by one immediate or graph raster pass. */
    inline constexpr std::size_t MaximumMaterialRasterDraws = 128;

    /** @brief Bounded raster subrectangle within the retained target extent. */
    struct RenderMaterialRegion {
        std::uint32_t x{}, y{}, width{}, height{};
    };
}  // namespace Horo::Render
