#pragma once

/** @file EditorViewportPickingView.h @brief Borrowed render and identity input for synchronous viewport picking. */

#include "Horo/Runtime/Scene/SceneIdentity.h"
#include "Horo/Scene/SceneObjectId.h"
#include "editor/renderer/EditorViewportScene.h"

#include <cstdint>
#include <span>

namespace Horo::Editor {
    /** @brief Scene view and parallel identity arrays borrowed from one immutable snapshot. */
    struct EditorViewportPickingView {
        EditorViewportSceneView scene;
        Runtime::SceneRuntimeId runtimeScene;
        std::span<const SceneSource::SceneObjectId> objects;
        std::span<const std::uint8_t> pickable; /**< Empty means every instance is pickable. */
    };
}  // namespace Horo::Editor
