#pragma once

/** @file SceneObjectPreview.h @brief Detached editor viewport preview values. */
#include "Horo/Runtime/Scene/SceneComponents.h"
#include "Horo/Scene/SceneObjectId.h"

namespace Horo::Editor {
    using SceneObjectId = SceneSource::SceneObjectId;

    /** @brief One transient local-transform override keyed by stable scene-object identity. */
    struct SceneObjectTransformPreview {
        SceneObjectId object;
        Math::Transform localTransform;

        [[nodiscard]] constexpr bool operator==(const SceneObjectTransformPreview &) const noexcept = default;
    };

    /** @brief One transient Light-component override keyed by stable scene-object identity. */
    struct SceneObjectLightPreview {
        SceneObjectId object;
        Runtime::LightComponent light;

        [[nodiscard]] constexpr bool operator==(const SceneObjectLightPreview &) const noexcept = default;
    };
}  // namespace Horo::Editor
