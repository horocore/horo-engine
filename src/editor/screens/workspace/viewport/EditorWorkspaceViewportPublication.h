#pragma once

/** @file EditorWorkspaceViewportPublication.h @brief Viewport navigation, mesh caches and captures for one workspace. */

#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Runtime/Scene/PrimitiveMesh.h"
#include "editor/document/EditorAssetMeshCache.h"
#include "editor/document/EditorViewportSceneSnapshot.h"
#include "editor/project_model/EditorViewportModel.h"
#include "editor/renderer/xr/EditorXrSceneSourcePort.h"

#include <optional>
#include <span>
#include <vector>

namespace Horo::Editor {
    class SceneDocument;

    /** @brief Stable viewport publication storage whose Scene document outlives the viewport owner. */
    struct EditorWorkspaceViewportPublication final {
        /** @brief Owned draw values and display-only lifetime for one existing-mesh Scene review. */
        struct XrReviewGhosts final {
            /** @brief Copies the validated viewport draw tail for the same Scene revision.
             * @param scene Exact committed runtime occurrence. @param definitionRevision Authored definition in that occurrence.
             * @param review Workspace review ID. @param parent Review authority. @param draws Bounded non-pickable values.
             */
            XrReviewGhosts(Runtime::SceneRuntimeId scene, Runtime::SceneDefinitionRevision definitionRevision, std::uint64_t review,
                           const CancellationToken &parent, std::span<const EditorViewportInstance> draws);
            /** @brief Revokes any borrowed presentation before releasing draw storage. */
            ~XrReviewGhosts();

            XrReviewGhosts(const XrReviewGhosts &) = delete;
            XrReviewGhosts &operator=(const XrReviewGhosts &) = delete;

            Runtime::SceneRuntimeId scene;
            Runtime::SceneDefinitionRevision definitionRevision;
            std::uint64_t review;
            CancellationSource lifetime;
            std::vector<EditorViewportInstance> draws;
        };

        /** @brief Binds viewport state and the XR publication fence to this workspace.
         * @param document Canonical Scene, which outlives this publication.
         * @param events Editor-session bus, which outlives the viewport model.
         */
        EditorWorkspaceViewportPublication(const SceneDocument &document, EditorDataBus &events);

        EditorViewportModel model;
        bool retiringAgentViewport{}; /**< Blocks numeric recapture from synchronous image retirement callbacks. */
        Runtime::PrimitiveMeshCache primitiveMeshes;
        EditorAssetMeshCache assetMeshes;
        EditorXrSceneSourceOwner xrSource; /**< Revokes before either cache is destroyed. */
        EditorViewportSceneSnapshot scene;
        EditorViewportSceneSnapshot prefabScene;
        std::optional<XrReviewGhosts> xrReviewGhosts;
    };
}  // namespace Horo::Editor
