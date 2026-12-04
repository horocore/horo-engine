add_library(HoroEditorTransformGizmoControllerInternal STATIC
    editor/screens/workspace/panels/viewport/gizmo/TransformGizmoController.cpp)
target_compile_features(HoroEditorTransformGizmoControllerInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorTransformGizmoControllerInternal
    PUBLIC HoroEditorTransformGizmoMathInternal HoroEngine::Input HoroEngine::SceneIdentity HoroThirdParty::ImGui
    PRIVATE HoroEditorTransformGizmoGeometryInternal HoroEditorViewportCaptureInternal)
set(_horo_gizmo_controller_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-gizmo-controller")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/TransformGizmoController.h"
    "${_horo_gizmo_controller_headers}/editor/screens/workspace/panels/viewport/gizmo/TransformGizmoController.h")
target_include_directories(HoroEditorTransformGizmoControllerInternal INTERFACE "${_horo_gizmo_controller_headers}")
