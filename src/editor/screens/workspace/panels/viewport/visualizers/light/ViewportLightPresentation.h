#pragma once

/** @file ViewportLightPresentation.h @brief Detached light marker data for the viewport. */

#include "Horo/Runtime/Render/RenderLight.h"
#include "Horo/Scene/SceneObjectId.h"

namespace Horo::Editor {
    /** @brief One world-space light marker projected from the current viewport render snapshot. */
    struct ViewportLightPresentation {
        SceneSource::SceneObjectId object;
        Render::RenderLight light;
    };
}  // namespace Horo::Editor
