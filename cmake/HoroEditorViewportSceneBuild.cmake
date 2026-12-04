horo_add_isolated_sources(
    cmake/AssetIdentityTargets.cmake
    cmake/SceneIdentityTargets.cmake
    audio/SceneModelTargets.cmake
    runtime/scene/ComponentValueTargets.cmake
    runtime/scene/PrimitiveValuesTargets.cmake
    HoroMeshData
    runtime/scene/PrimitiveMeshTargets.cmake
    cmake/RenderSurfaceTargets.cmake
    cmake/RenderLightTargets.cmake
    cmake/RenderSceneDataTargets.cmake
    editor/core/project_model/ScenePresentationTargets.cmake
    editor/core/document/RevisionTargets.cmake
    editor/renderer/ViewportProjectionTargets.cmake
    editor/renderer/ViewportSceneTargets.cmake
    editor/document/ViewportSnapshotTargets.cmake
    editor/document/ViewportPickingTargets.cmake
    editor/screens/workspace/assets/ViewportPlacementTargets.cmake)

set(viewport_scene_dependencies
    HoroEditorViewportScene HoroEditorViewportCameraInternal HoroEditorViewportProjectionInternal
    HoroRenderSceneData HoroRenderSurface HoroRenderResourceIdentity HoroRenderLightTypes HoroMeshData
    HoroSceneIdentity HoroSceneCameraContract HoroFoundation)
horo_verify_isolated_links(HoroEditorViewportPickingInternal ${viewport_scene_dependencies})
horo_verify_isolated_links(HoroEditorAssetViewportPlacementInternal
    ${viewport_scene_dependencies} HoroEditorViewportSnapshotInternal HoroEditorDocumentRevisionInternal
    HoroEditorScenePresentationValuesInternal HoroSceneComponentValues HoroPrimitiveMesh HoroScenePrimitiveValues
    HoroSceneColliderShapeContract HoroAudioSceneModel HoroUiSceneContracts HoroAssetIdentity)

add_custom_target(HoroEditorViewportSceneChecks
    DEPENDS HoroEditorViewportPickingInternal HoroEditorAssetViewportPlacementInternal)
horo_add_isolated_tests(cmake/HoroEditorViewportSceneTests.cmake)
