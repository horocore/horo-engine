#pragma once

/** @file CameraComponent.h @brief Backend-neutral authored camera values. */

#include "Horo/Runtime/Scene/CameraProjection.h"

#include <compare>

namespace Horo::Runtime {
    /** @brief Backend-neutral authored camera values. */
    struct CameraComponent {
        CameraProjection projection{CameraProjection::Perspective};
        float verticalFieldOfViewRadians{1.0471976F};
        float orthographicHeight{10.0F};
        float nearPlane{0.1F};
        float farPlane{1000.0F};
        bool enabled{true}; /**< Whether runtime camera behavior is active. */

        [[nodiscard]] constexpr auto operator<=>(const CameraComponent &) const noexcept = default;
    };
}  // namespace Horo::Runtime
