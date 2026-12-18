#pragma once

/**
 * @file EditorViewportSceneExtractor.h
 * @brief Immutable conversion from runtime scene views to editor viewport render snapshots.
 */

#include "EditorViewportSceneSnapshot.h"
#include "editor/core/project_model/SceneObjectTransformPreview.h"

#include <span>

namespace Horo::Runtime {
    class RuntimeSceneView;
}

namespace Horo::Editor {
    class EditorAssetMeshCache;
    struct SceneDocumentSnapshot;

    /** @brief Resolved object and parent world matrices used by editor manipulation tools. */
    struct SceneObjectWorldTransforms {
        Math::Mat4 localToWorld{Math::Mat4::Identity()};
        Math::Mat4 parentToWorld{Math::Mat4::Identity()};
    };

    /** @brief Resolves world and parent matrices from an immutable runtime scene view.
     * @param scene Borrowed only during this synchronous query; no view or callback escapes.
     * @param object Exact authored object. @return Owned matrices or the original extraction error.
     */
    [[nodiscard]] Result<SceneObjectWorldTransforms> ResolveSceneObjectWorldTransforms(const Runtime::RuntimeSceneView &scene,
                                                                                       SceneObjectId object);

    /** @brief Explicit cold extraction policy; the desktop default preserves its original unbounded scene capacity. */
    struct EditorGeometryExtractionPolicy {
        std::size_t maximumInstances{static_cast<std::size_t>(-1)};
        bool requireImportedMeshes{};
    };

    /** @brief Extracts canonical geometry without selecting or manufacturing a camera.
     * @param scene Exact candidate runtime scene. @param documentRevision Canonical authored revision.
     * @param meshCache Existing primitive owner. @param document Optional authored asset mapping.
     * @param assetMeshes Existing imported owner. @param respectEditorVisibility Existing visibility policy.
     * @param policy Explicit bounded strict admission for selected XR; desktop uses defaults.
     * @return Owned geometry and leases, or atomic extraction failure. Camera remains unset.
     * @details Runtime-only extraction cannot recover disabled components removed by scene conversion.
     * Disabled-light preview eligibility requires the matching document revision and runtime definition
     * state; only owned visual metadata is retained, with exact runtime entity identity.
     */
    [[nodiscard]] Result<EditorViewportSceneSnapshot> ExtractEditorViewportGeometry(
        const Runtime::RuntimeSceneView &scene, DocumentRevision documentRevision, Runtime::PrimitiveMeshCache &meshCache,
        const SceneDocumentSnapshot *document, const EditorAssetMeshCache *assetMeshes, bool respectEditorVisibility,
        EditorGeometryExtractionPolicy policy = {});

    /** @brief Extracts supported renderable instances from an immutable runtime scene view. */
    [[nodiscard]] Result<EditorViewportSceneSnapshot> ExtractEditorViewportScene(
        const Runtime::RuntimeSceneView &scene, DocumentRevision documentRevision, const EditorViewportCamera &camera,
        Runtime::PrimitiveMeshCache &meshCache, const SceneDocumentSnapshot *document = nullptr,
        const EditorAssetMeshCache *assetMeshes = nullptr, bool respectEditorVisibility = true);

    /** @brief Applies editor-owned transient transform overlays without mutating runtime state.
     * @param scene Immutable view borrowed only during this synchronous query.
     * @param previews Existing transient overlays. @param snapshot Owning viewport projection updated in place.
     * @return Success or original validation/extraction failure; no Scene borrow is retained.
     * @details Successful updates retain the component overlay. Failure preserves published instances,
     * lights and applied overlay metadata; only reusable unpublished scratch may change. Cold-extracted
     * snapshot storage is reused without heap allocation on successful preview updates.
     */
    [[nodiscard]] Result<void> ApplyEditorViewportTransformPreview(const Runtime::RuntimeSceneView &scene,
                                                                   std::span<const SceneObjectTransformPreview> previews,
                                                                   EditorViewportSceneSnapshot &snapshot);

    /** @brief Transient mesh and placement for a reviewed root creation. */
    struct SceneReviewPrimitiveGhost final {
        Runtime::PrimitiveMeshDescriptor mesh;
        Math::Transform transform;
    };

    /** @brief Stages a complete set of non-pickable ghosts for one Scene review.
     * @param scene Exact immutable authored preview scene.
     * @param transforms Validated local transforms for the review.
     * @param creations Validated catalog meshes and root placements.
     * @param meshCache Owner of the retained preview mesh leases.
     * @param snapshot Canonical viewport snapshot with no active transient draws.
     * @return True when ghosts were published, false for text-only review, or a validation failure.
     * @post A text-only result or error leaves the published draws and resources intact.
     */
    [[nodiscard]] Result<bool> StageEditorViewportSceneReviewGhosts(const Runtime::RuntimeSceneView &scene,
                                                                    std::span<const SceneObjectTransformPreview> transforms,
                                                                    std::span<const SceneReviewPrimitiveGhost> creations,
                                                                    Runtime::PrimitiveMeshCache &meshCache,
                                                                    EditorViewportSceneSnapshot &snapshot);

    /** @brief Removes review ghosts while preserving canonical geometry and other transient draws.
     * @return Whether any ghosts were removed. */
    bool ClearEditorViewportSceneReviewGhosts(EditorViewportSceneSnapshot &snapshot) noexcept;

    /**
     * @brief Applies or clears one editor-owned transient Light-component overlay.
     * @param scene Active immutable view borrowed only during this synchronous query.
     * @param preview Light override, or null to restore authored runtime values.
     * @param snapshot Owning viewport snapshot updated in place.
     * @return Success, or a typed extraction error without a document mutation.
     * @details Disabled visible sources remain eligible for enable previews. Hidden sources stay excluded.
     * Clearing this overlay preserves the transform overlay. Failure preserves all published values and
     * applied overlay metadata; only reusable unpublished scratch may change.
     */
    [[nodiscard]] Result<void> ApplyEditorViewportLightPreview(const Runtime::RuntimeSceneView &scene,
                                                               const SceneObjectLightPreview *preview,
                                                               EditorViewportSceneSnapshot &snapshot);
    /** @brief Stage a complete set of transient light edits before replacing the published bank. */
    [[nodiscard]] Result<void> ApplyEditorViewportLightPreviews(const Runtime::RuntimeSceneView &scene,
                                                                const SceneLightPreviewSet *previews,
                                                                EditorViewportSceneSnapshot &snapshot);
}  // namespace Horo::Editor
