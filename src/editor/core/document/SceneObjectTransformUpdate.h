#pragma once

/** @file SceneObjectTransformUpdate.h @brief Detached replacement of one authored local transform. */
#include "Horo/Math/SceneMath.h"
#include "Horo/Scene/SceneObjectId.h"

namespace Horo::Editor {
    /** @brief One object-local transform replacement inside a batch edit. */
    struct SceneObjectTransformUpdate {
        SceneSource::SceneObjectId object;
        Math::Transform localTransform;

        [[nodiscard]] constexpr bool operator==(const SceneObjectTransformUpdate &) const noexcept = default;
    };
}  // namespace Horo::Editor
