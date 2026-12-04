include(editor/screens/workspace/panels/viewport/gizmo/MathTargets.cmake)

include(editor/screens/workspace/panels/viewport/interaction/CaptureTargets.cmake)

add_library(HoroEditorViewportNavigationInternal STATIC
    editor/screens/workspace/panels/viewport/navigation/ViewportNavigationController.cpp)
target_compile_features(HoroEditorViewportNavigationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorViewportNavigationInternal
    PUBLIC HoroEngine::FoundationCore HoroEditorViewportCameraInternal
    PRIVATE HoroEditorViewportCaptureInternal)
set(_horo_viewport_navigation_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-viewport-navigation")
set(_horo_viewport_navigation_private_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-viewport-navigation-private")
file(REMOVE "${_horo_viewport_navigation_headers}/editor/core/workspace/EditorViewportNavigationTypes.h")
set(_horo_viewport_navigation_header "editor/screens/workspace/panels/viewport/navigation/ViewportNavigationController.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_viewport_navigation_header}"
    "${_horo_viewport_navigation_headers}/${_horo_viewport_navigation_header}")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/editor/input/EditorInputActions.h"
    "${_horo_viewport_navigation_private_headers}/editor/input/EditorInputActions.h")
target_include_directories(HoroEditorViewportNavigationInternal
    INTERFACE "${_horo_viewport_navigation_headers}"
    PRIVATE "${_horo_viewport_navigation_headers}" "${_horo_viewport_navigation_private_headers}")
