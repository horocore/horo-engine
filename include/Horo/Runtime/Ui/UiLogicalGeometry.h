#pragma once

/** @file UiLogicalGeometry.h
 * @brief Logical geometry shared by Runtime UI layout and paint.
 */
#include <array>
#include <compare>
#include <cstdint>

namespace Horo::Runtime::Ui {
    /** @brief Signed logical fixed-point value in 1/64-DIP units. */
    using UiScalar = std::int32_t;
    inline constexpr UiScalar UiScalarUnitsPerDip = 64;
    inline constexpr UiScalar UiScalarUnit = UiScalarUnitsPerDip;

    /** @brief Signed logical point in deterministic 1/64-DIP units. */
    struct UiLogicalPoint final {
        std::int32_t x{}; /**< Horizontal 1/64-DIP coordinate. */
        std::int32_t y{}; /**< Vertical 1/64-DIP coordinate. */
        [[nodiscard]] auto operator<=>(const UiLogicalPoint &) const noexcept = default;
    };

    /** @brief Non-negative logical extent in deterministic 1/64-DIP units. */
    struct UiLogicalExtent final {
        std::int32_t width{};  /**< Non-negative 1/64-DIP width. */
        std::int32_t height{}; /**< Non-negative 1/64-DIP height. */
        /** @brief Checks non-negative logical dimensions. @return Whether both axes are valid. */
        [[nodiscard]] bool IsValid() const noexcept;
        [[nodiscard]] auto operator<=>(const UiLogicalExtent &) const noexcept = default;
    };

    /** @brief Logical rectangle produced by layout. */
    struct UiLogicalRect final {
        UiLogicalPoint origin;  /**< Signed logical origin. */
        UiLogicalExtent extent; /**< Non-negative logical extent. */
        /** @brief Checks the logical extent. @return Whether this rectangle is valid. */
        [[nodiscard]] bool IsValid() const noexcept;
        [[nodiscard]] auto operator<=>(const UiLogicalRect &) const noexcept = default;
    };

    /** @brief Finite affine transform in canonical logical 1/64-DIP units. */
    struct UiLogicalTransform final {
        std::array<float, 6> values{1.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F}; /**< [m00, m01, m10, m11, tx, ty]. */
        /** @brief Checks that all affine coefficients are finite. @return Whether the transform is representable. */
        [[nodiscard]] bool IsValid() const noexcept;
        [[nodiscard]] auto operator<=>(const UiLogicalTransform &) const noexcept = default;
    };
}  // namespace Horo::Runtime::Ui
