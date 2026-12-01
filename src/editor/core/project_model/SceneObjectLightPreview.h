#pragma once

/** @file SceneObjectLightPreview.h @brief Detached editor viewport authored light override. */

#include "EditorSceneObjectId.h"
#include "Horo/Runtime/Scene/LightComponent.h"

namespace Horo::Editor {
    /** @brief One transient Light-component override keyed by stable scene-object identity. */
    struct SceneObjectLightPreview {
        SceneObjectId object;
        Runtime::LightComponent light;

        [[nodiscard]] constexpr bool operator==(const SceneObjectLightPreview &) const noexcept = default;
    };
}  // namespace Horo::Editor
