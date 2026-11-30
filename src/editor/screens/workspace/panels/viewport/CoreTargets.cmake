add_library(HoroEditorTransformGizmoMathInternal STATIC
    editor/screens/workspace/panels/viewport/gizmo/TransformGizmoMath.cpp)
target_compile_features(HoroEditorTransformGizmoMathInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorTransformGizmoMathInternal PUBLIC HoroEngine::Foundation)
set(_horo_gizmo_math_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-gizmo-math")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/gizmo/TransformGizmoMath.h"
    "${_horo_gizmo_math_headers}/editor/screens/workspace/panels/viewport/gizmo/TransformGizmoMath.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/project_model/EditorTransformTool.h"
    "${_horo_gizmo_math_headers}/editor/project_model/EditorTransformTool.h")
target_include_directories(HoroEditorTransformGizmoMathInternal INTERFACE "${_horo_gizmo_math_headers}")

add_library(HoroEditorViewportCaptureInternal STATIC
    editor/screens/workspace/panels/viewport/interaction/ViewportInteractionCapture.cpp)
target_compile_features(HoroEditorViewportCaptureInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorViewportCaptureInternal PUBLIC HoroEngine::Input)
set(_horo_viewport_capture_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-viewport-capture")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/interaction/ViewportInteractionCapture.h"
    "${_horo_viewport_capture_headers}/editor/screens/workspace/panels/viewport/interaction/ViewportInteractionCapture.h")
target_include_directories(HoroEditorViewportCaptureInternal INTERFACE "${_horo_viewport_capture_headers}")
