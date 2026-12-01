#pragma once

/** @file SceneObjectTransformPreview.h @brief Detached editor viewport transform override. */

#include "EditorSceneObjectId.h"
#include "Horo/Math/SceneMath.h"

namespace Horo::Editor {
    /** @brief One transient local-transform override keyed by stable scene-object identity. */
    struct SceneObjectTransformPreview {
        SceneObjectId object;
        Math::Transform localTransform;

        [[nodiscard]] constexpr bool operator==(const SceneObjectTransformPreview &) const noexcept = default;
    };
}  // namespace Horo::Editor
