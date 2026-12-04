#pragma once

/** @file EditorWorkspaceViewportPublication.h @brief Viewport navigation, mesh caches and captures for one workspace. */

#include "Horo/Runtime/Scene/PrimitiveMesh.h"
#include "editor/document/EditorAssetMeshCache.h"
#include "editor/document/EditorViewportSceneSnapshot.h"
#include "editor/project_model/EditorViewportModel.h"
#include "editor/renderer/xr/EditorXrSceneSourcePort.h"

namespace Horo::Editor {
    class SceneDocument;

    /** @brief Stable viewport publication storage whose Scene document outlives the viewport owner. */
    struct EditorWorkspaceViewportPublication final {
        /** @brief Binds viewport state and the XR publication fence to this workspace.
         * @param document Canonical Scene, which outlives this publication.
         * @param events Editor-session bus, which outlives the viewport model.
         */
        EditorWorkspaceViewportPublication(const SceneDocument &document, EditorDataBus &events);

        EditorViewportModel model;
        Runtime::PrimitiveMeshCache primitiveMeshes;
        EditorAssetMeshCache assetMeshes;
        EditorXrSceneSourceOwner xrSource; /**< Revokes before either cache is destroyed. */
        EditorViewportSceneSnapshot scene;
        EditorViewportSceneSnapshot prefabScene;
    };
}  // namespace Horo::Editor
