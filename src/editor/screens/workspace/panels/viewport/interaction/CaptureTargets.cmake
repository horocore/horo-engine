add_library(HoroEditorViewportCaptureInternal STATIC
    editor/screens/workspace/panels/viewport/interaction/ViewportInteractionCapture.cpp)
target_compile_features(HoroEditorViewportCaptureInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorViewportCaptureInternal PUBLIC HoroEngine::Input)
set(_horo_viewport_capture_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-viewport-capture")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/ViewportInteractionCapture.h"
    "${_horo_viewport_capture_headers}/editor/screens/workspace/panels/viewport/interaction/ViewportInteractionCapture.h")
target_include_directories(HoroEditorViewportCaptureInternal INTERFACE "${_horo_viewport_capture_headers}")
