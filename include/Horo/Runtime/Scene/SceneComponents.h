#pragma once

/**
 * @file SceneComponents.h
 * @brief Aggregate include for the backend-neutral core authored scene components.
 */

#include "Horo/Runtime/Scene/AudioSceneComponents.h"
#include "Horo/Runtime/Scene/CameraComponent.h"
#include "Horo/Runtime/Scene/LightComponent.h"
#include "Horo/Runtime/Scene/TriggerVolumeComponent.h"
#include "Horo/Runtime/Ui/UiCanvasAssetReference.h"

#include <compare>

namespace Horo::Runtime {
    /** @brief Authored scene component that instantiates one canvas asset without owning Runtime UI lifetime. */
    struct UiCanvasComponent final {
        Ui::UiCanvasAssetReference canvas; /**< Stable canvas asset reference resolved by the Runtime UI owner. */
        /** @brief Compares serialized component evidence. @return Structural ordering and equality. */
        [[nodiscard]] constexpr auto operator<=>(const UiCanvasComponent &) const noexcept = default;
    };
}  // namespace Horo::Runtime
