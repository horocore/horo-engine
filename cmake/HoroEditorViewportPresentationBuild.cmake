include(HoroImGuiDependency)

horo_add_isolated_sources(
    cmake/AuthoringCommonTargets.cmake
    cmake/SceneAuthoringTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/EditorWidgetContracts.cmake
    runtime/navigation/ApiTargets.cmake
    application/navigation/BakeSourceModelTargets.cmake
    editor/core/document/RevisionTargets.cmake
    editor/core/project_model/ViewportCameraTargets.cmake
    editor/localization/Targets.cmake
    editor/navigation/ViewportSnapshotTargets.cmake
    editor/renderer/ViewportProjectionTargets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/screens/workspace/assets/DropPolicyTargets.cmake
    editor/screens/workspace/panels/viewport/gizmo/MathTargets.cmake
    editor/screens/workspace/panels/viewport/PresentationTargets.cmake
    editor/screens/workspace/panels/viewport/navigation/OverlayTargets.cmake
    editor/screens/workspace/terrain/viewport/CookControlsTargets.cmake)
set(_horo_viewport_presentation_dependencies
    HoroEditorAssetDropPolicyInternal HoroAssetIdentity HoroSceneIdentity HoroEditorDocumentRevisionInternal
    HoroEditorTransformGizmoMathInternal HoroEditorViewportCameraInternal HoroFoundationCore HoroSceneCameraContract
    HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme HoroEditorIcons HoroEditorLocalization
    HoroInputPresentation HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroUiAccessibilityTypes
    HoroFoundation HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
horo_verify_isolated_links(HoroEditorViewportPresentationInternal ${_horo_viewport_presentation_dependencies})
horo_verify_isolated_links(HoroEditorTerrainViewportCookControlsInternal
    HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme HoroEditorIcons HoroEditorLocalization
    HoroInputPresentation HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroUiAccessibilityTypes
    HoroFoundation HoroFoundationCore HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
horo_verify_isolated_links(HoroEditorNavigationOverlayInternal
    HoroEditorViewportPresentationInternal ${_horo_viewport_presentation_dependencies}
    HoroEditorNavigationViewport HoroEditorViewportProjectionInternal HoroNavigationBakeSourceModel HoroNavigationApi
    HoroNavigationAuthoringModel HoroSceneSourceModel HoroSceneAuthoring HoroSceneComponentValues HoroScenePrimitiveValues
    HoroSceneColliderShapeContract HoroUiSceneContracts HoroAudioSceneModel HoroPhysicsModel HoroPhysicsAuthoring
    HoroGameplayAuthoringModel HoroGameplayTypeIdentity HoroAnimationApi HoroAISceneModel HoroPrefabOverrideModel HoroPrefab HoroAssetCatalog
    HoroAssetRegistrySnapshot HoroProjectVersion)
horo_add_isolated_tests(cmake/HoroEditorViewportPresentationTests.cmake)
