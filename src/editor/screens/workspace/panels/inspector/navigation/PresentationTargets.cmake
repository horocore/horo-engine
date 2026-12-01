set(_horo_navigation_inspector_view "editor/screens/workspace/panels/inspector/navigation")
add_library(HoroEditorNavigationInspectorPresentationInternal STATIC "${_horo_navigation_inspector_view}/NavigationInspectorView.cpp")
target_compile_features(HoroEditorNavigationInspectorPresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorNavigationInspectorPresentationInternal
    PUBLIC HoroEditorNavigationInspectorSessionInternal
    PRIVATE HoroEditorGuiContext HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization HoroEngine::NavigationAuthoringModel)

set(_horo_navigation_inspector_view_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/navigation-inspector-view")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_navigation_inspector_view}/NavigationInspectorView.h"
    "${_horo_navigation_inspector_view_headers}/${_horo_navigation_inspector_view}/NavigationInspectorView.h")
target_include_directories(HoroEditorNavigationInspectorPresentationInternal PUBLIC
    "$<BUILD_INTERFACE:${_horo_navigation_inspector_view_headers}>")
