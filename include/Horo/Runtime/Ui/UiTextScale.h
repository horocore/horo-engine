#pragma once

/** @file UiTextScale.h
 * @brief Shared logical scale for text layout and glyph raster resources.
 */
#include "Horo/Foundation/Result.h"

#include <compare>
#include <cstdint>

namespace Horo::Runtime::Ui {
    inline constexpr std::uint32_t MaximumUiTextLayoutScale = 16U * 1024U;
    inline constexpr std::uint32_t UiTextLayoutScaleUnit = 1024U;

    /**
     * @brief Positive fixed-point text scale in 1/1024 units.
     * @details Scaling is applied with checked ties-to-even rounding in the logical 1/64-DIP domain. A renderer or device DPI
     *          value is never queried by this type.
     */
    struct UiTextScale final {
        std::uint32_t value{UiTextLayoutScaleUnit}; /**< Positive scale in 1/1024 units. */

        /**
         * @brief Creates a bounded positive scale.
         * @param value Scale in 1/1024 units.
         * @return Valid scale or UiErrors::TextLayoutInputInvalid.
         */
        [[nodiscard]] static Result<UiTextScale> Create(std::uint32_t value);
        /** @brief Checks positivity and the hard scale bound. @return Whether the scale is representable. */
        [[nodiscard]] bool IsValid() const noexcept;
        [[nodiscard]] auto operator<=>(const UiTextScale &) const noexcept = default;
    };
}  // namespace Horo::Runtime::Ui
