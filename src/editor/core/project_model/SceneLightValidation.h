#pragma once

/** @file SceneLightValidation.h @brief Authored light validation shared by the document and preview. */
#include "Horo/Math/SceneMath.h"
#include "Horo/Runtime/Scene/SceneComponents.h"

#include <cmath>

namespace Horo::Editor {
    /**
     * @brief Reports whether authored light values satisfy document and runtime conversion constraints.
     * @param light Light component value to validate.
     * @return True when kind, color, intensity, range, and cone values are valid.
     */
    [[nodiscard]] inline bool IsValidLightComponent(const Runtime::LightComponent &light) noexcept {
        using enum Runtime::LightKind;
        const bool kindValid = light.kind == Directional || light.kind == Point || light.kind == Spot;
        return kindValid && Math::IsFinite(light.color) && light.color.x >= 0.0F && light.color.y >= 0.0F && light.color.z >= 0.0F &&
               std::isfinite(light.intensity) && light.intensity >= 0.0F && std::isfinite(light.range) && light.range >= 0.0F &&
               std::isfinite(light.innerConeRadians) && light.innerConeRadians >= 0.0F && std::isfinite(light.outerConeRadians) &&
               light.outerConeRadians >= light.innerConeRadians && light.outerConeRadians <= Math::Pi;
    }
}  // namespace Horo::Editor
