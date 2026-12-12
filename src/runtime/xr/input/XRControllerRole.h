#pragma once

/** @file XRControllerRole.h @brief Shared controller role boundary for binding resolution and Input projection. */
#include "Horo/XR/XRTrackingSnapshot.h"

namespace Horo::XR::BindingInternal {
    /** @brief Checks whether the role can own a controller action. */
    [[nodiscard]] constexpr bool Controller(const XRTrackedDeviceRole role) noexcept {
        return role == XRTrackedDeviceRole::LeftController || role == XRTrackedDeviceRole::RightController;
    }
}  // namespace Horo::XR::BindingInternal
