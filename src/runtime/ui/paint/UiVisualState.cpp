#include "Horo/Runtime/Ui/UiVisualState.h"

namespace Horo::Runtime::Ui {
    namespace {
        constexpr std::uint16_t KnownVisualStateBits =
            static_cast<std::uint16_t>(UiVisualState::Checked) | static_cast<std::uint16_t>(UiVisualState::Selected) |
            static_cast<std::uint16_t>(UiVisualState::Focused) | static_cast<std::uint16_t>(UiVisualState::Hovered) |
            static_cast<std::uint16_t>(UiVisualState::Pressed) | static_cast<std::uint16_t>(UiVisualState::Dragging) |
            static_cast<std::uint16_t>(UiVisualState::Disabled) | static_cast<std::uint16_t>(UiVisualState::Invalid) |
            static_cast<std::uint16_t>(UiVisualState::Busy) | static_cast<std::uint16_t>(UiVisualState::HighContrast);
    }  // namespace

    /** @copydoc UiVisualStateMask::IsValid */
    bool UiVisualStateMask::IsValid() const noexcept {
        return (bits & static_cast<std::uint16_t>(~KnownVisualStateBits)) == 0;
    }
}  // namespace Horo::Runtime::Ui
