include(HoroImGuiDependency)

horo_add_isolated_sources(
    cmake/FoundationJsonTargets.cmake
    cmake/AssetIdentityTargets.cmake
    cmake/SceneIdentityTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    physics/ModelTargets.cmake
    runtime/scene/CameraContractTargets.cmake
    editor/core/document/SceneTransactionContractTargets.cmake
    editor/core/collider/Targets.cmake
    editor/core/project_model/ViewportCameraTargets.cmake
    editor/renderer/ViewportProjectionTargets.cmake
    editor/localization/Targets.cmake
    editor/widgets/theme/Targets.cmake
    editor/screens/workspace/panels/viewport/CoreTargets.cmake
    editor/screens/workspace/panels/viewport/gizmo/GeometryTargets.cmake
    editor/screens/workspace/panels/viewport/gizmo/ControllerTargets.cmake
    editor/screens/workspace/panels/viewport/interaction/InteractionTargets.cmake)

horo_verify_isolated_links(HoroEditorViewportInteractionInternal
    HoroEditorColliderPresentation HoroEditorSceneTransactionContracts HoroEditorTransformGizmoControllerInternal
    HoroEditorTransformGizmoMathInternal HoroEditorTransformGizmoGeometryInternal HoroEditorViewportCaptureInternal
    HoroEditorViewportNavigationInternal HoroEditorViewportCameraInternal HoroEditorViewportProjectionInternal
    HoroEditorTheme HoroEditorLocalization HoroPhysicsModel HoroPhysicsAuthoring HoroPhysicsDiagnostics HoroInput HoroInputPresentation
    HoroSceneCameraContract HoroSceneIdentity HoroAssetIdentity HoroFoundation HoroFoundationCore
    HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
horo_add_isolated_tests(cmake/HoroEditorViewportInteractionTests.cmake)
