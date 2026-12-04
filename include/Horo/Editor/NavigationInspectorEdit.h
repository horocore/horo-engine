#pragma once

/** @file NavigationInspectorEdit.h @brief Detached replacement of one authored Navigation component. */

#include "Horo/Runtime/Scene/NavigationSceneComponents.h"
#include "Horo/Scene/SceneObjectId.h"

#include <variant>

namespace Horo::Editor {
    /** @brief Closed typed component replacement; stable identity and generation remain source-owned. */
    using NavigationInspectorValue =
        std::variant<Runtime::NavigationSurfaceComponent, Runtime::NavigationRegionComponent, Runtime::NavigationModifierComponent,
                     Runtime::NavigationLinkComponent, Runtime::NavigationAgentComponent>;

    /** @brief Exact object and one complete proposed component value. */
    struct NavigationInspectorEdit final {
        SceneSource::SceneObjectId object;
        NavigationInspectorValue value;
    };
}  // namespace Horo::Editor
