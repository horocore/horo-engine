include(HoroImGuiDependency)

horo_add_isolated_sources(
    cmake/FoundationJsonTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    cmake/SceneIdentityTargets.cmake
    cmake/RenderLightTargets.cmake
    runtime/scene/CameraContractTargets.cmake
    editor/core/project_model/ViewportCameraTargets.cmake
    editor/renderer/ViewportProjectionTargets.cmake
    editor/widgets/icons/Targets.cmake
    editor/widgets/theme/Targets.cmake
    editor/screens/workspace/panels/viewport/gizmo/MathTargets.cmake
    editor/screens/workspace/panels/viewport/gizmo/GeometryTargets.cmake
    editor/screens/workspace/panels/viewport/interaction/CaptureTargets.cmake
    editor/screens/workspace/panels/viewport/gizmo/ControllerTargets.cmake
    editor/screens/workspace/panels/viewport/visualizers/light/Targets.cmake)
horo_verify_isolated_links(HoroEditorViewportLightMarkersInternal
    HoroEditorViewportProjectionInternal HoroEditorViewportCameraInternal HoroSceneCameraContract
    HoroSceneIdentity HoroRenderLightTypes HoroEditorIcons HoroEditorTheme
    HoroFoundationCore HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
horo_verify_isolated_links(HoroEditorTransformGizmoGeometryInternal
    HoroEditorTransformGizmoMathInternal HoroEditorViewportProjectionInternal HoroEditorViewportCameraInternal
    HoroSceneCameraContract HoroEditorTheme HoroFoundationCore HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
horo_verify_isolated_links(HoroEditorTransformGizmoControllerInternal
    HoroEditorTransformGizmoMathInternal HoroEditorTransformGizmoGeometryInternal HoroEditorViewportCaptureInternal
    HoroEditorViewportProjectionInternal HoroEditorViewportCameraInternal HoroSceneCameraContract HoroSceneIdentity
    HoroInput HoroInputPresentation HoroEditorTheme HoroFoundationCore HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
horo_add_isolated_tests(cmake/HoroEditorViewportVisualizersTests.cmake)
