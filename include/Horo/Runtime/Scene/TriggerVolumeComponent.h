#pragma once

/** @file TriggerVolumeComponent.h @brief Legacy authored overlap-volume values. */

#include "Horo/Runtime/Scene/ColliderShapeType.h"

#include <compare>

namespace Horo::Runtime {
    /**
     * @brief Legacy authored overlap-volume convenience component.
     *
     * Scene-document conversion normalizes enabled values into an explicit static
     * sensor body and collider before producing a RuntimeSceneDefinition. This
     * authoring-only value is not part of the runtime component payload.
     */
    struct TriggerVolumeComponent {
        ColliderShapeType shape{ColliderShapeType::Box};
        bool enabled{true}; /**< Whether runtime overlap behavior is active. */

        [[nodiscard]] constexpr auto operator<=>(const TriggerVolumeComponent &) const noexcept = default;
    };
}  // namespace Horo::Runtime
