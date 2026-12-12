#pragma once

/** @file XRBindingValidation.h @brief Shared identity checks for binding resolution and Input projection. */
#include "Horo/XR/XRActionBindings.h"

namespace Horo::XR::BindingInternal {
    /** @brief Bounds both names before comparing or copying a resolved schema. */
    [[nodiscard]] inline bool ValidNames(const Input::ActionId &action, const Input::InputContextId &context) noexcept {
        return action.IsValid() && context.IsValid() && action.Value().size() <= XRActionBindingLimits::MaximumNameBytes &&
               context.Value().size() <= XRActionBindingLimits::MaximumNameBytes;
    }

    /** @brief Checks whether the role can own a controller action. */
    [[nodiscard]] constexpr bool Controller(const XRTrackedDeviceRole role) noexcept {
        return role == XRTrackedDeviceRole::LeftController || role == XRTrackedDeviceRole::RightController;
    }
}  // namespace Horo::XR::BindingInternal
