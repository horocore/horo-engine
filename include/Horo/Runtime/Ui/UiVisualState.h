#pragma once

/** @file UiVisualState.h
 * @brief Closed interaction evidence consumed by style and paint.
 */
#include <compare>
#include <cstdint>

namespace Horo::Runtime::Ui {
    enum class UiVisualState : std::uint16_t;

    /** @brief Closed evidence bits published by input/focus/control owners. */
    struct UiVisualStateMask final {
        std::uint16_t bits{};

        constexpr UiVisualStateMask() noexcept = default;

        constexpr explicit UiVisualStateMask(const std::uint16_t value) noexcept : bits(value) {}

        constexpr explicit UiVisualStateMask(const UiVisualState state) noexcept : bits(static_cast<std::uint16_t>(state)) {}

        [[nodiscard]] constexpr bool Contains(const UiVisualStateMask other) const noexcept {
            return (bits & other.bits) == other.bits;
        }

        [[nodiscard]] bool IsValid() const noexcept;
        [[nodiscard]] auto operator<=>(const UiVisualStateMask &) const noexcept = default;
    };

    /** @brief One named visual-state evidence bit. */
    enum class UiVisualState : std::uint16_t {
        Checked = 1U << 0U,
        Selected = 1U << 1U,
        Focused = 1U << 2U,
        Hovered = 1U << 3U,
        Pressed = 1U << 4U,
        Dragging = 1U << 5U,
        Disabled = 1U << 6U,
        Invalid = 1U << 7U,
        Busy = 1U << 8U,
        HighContrast = 1U << 9U, /**< Immutable host preference, composable with Focused and other control state. */
    };

    /** @brief Converts one named state bit to a mask. @param state Closed state bit. */
    [[nodiscard]] constexpr UiVisualStateMask operator|(const UiVisualState left, const UiVisualState right) noexcept {
        return UiVisualStateMask{static_cast<std::uint16_t>(static_cast<std::uint16_t>(left) | static_cast<std::uint16_t>(right))};
    }

    /** @brief Combines one mask with a named state bit. @param left Existing bits. @param right Additional bit. */
    [[nodiscard]] constexpr UiVisualStateMask operator|(const UiVisualStateMask left, const UiVisualState right) noexcept {
        return UiVisualStateMask{static_cast<std::uint16_t>(left.bits | static_cast<std::uint16_t>(right))};
    }
}  // namespace Horo::Runtime::Ui
