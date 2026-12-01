include(HoroImGuiDependency)

horo_add_isolated_sources(
    cmake/AssetIdentityTargets.cmake
    cmake/FoundationJsonTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/EditorWidgetContracts.cmake
    cmake/SceneIdentityTargets.cmake
    runtime/scene/CameraContractTargets.cmake
    editor/core/document/RevisionTargets.cmake
    editor/core/project_model/ViewportCameraTargets.cmake
    editor/localization/Targets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/screens/workspace/assets/DropPolicyTargets.cmake
    editor/screens/workspace/panels/viewport/gizmo/MathTargets.cmake
    editor/screens/workspace/panels/viewport/PresentationTargets.cmake)
horo_verify_isolated_links(HoroEditorViewportPresentationInternal
    HoroEditorAssetDropPolicyInternal HoroAssetIdentity HoroSceneIdentity HoroEditorDocumentRevisionInternal
    HoroEditorTransformGizmoMathInternal HoroEditorViewportCameraInternal HoroFoundationCore HoroSceneCameraContract
    HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme HoroEditorIcons HoroEditorLocalization
    HoroInputPresentation HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroUiAccessibilityTypes
    HoroFoundation HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
horo_add_isolated_tests(cmake/HoroEditorViewportPresentationTests.cmake)
