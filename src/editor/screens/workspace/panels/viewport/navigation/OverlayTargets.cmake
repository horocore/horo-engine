add_library(HoroEditorNavigationOverlayInternal STATIC
    editor/screens/workspace/panels/viewport/navigation/NavigationOverlayLayer.cpp)
target_compile_features(HoroEditorNavigationOverlayInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorNavigationOverlayInternal
    PUBLIC HoroEngine::EditorNavigationViewport HoroEditorViewportCameraInternal HoroThirdParty::ImGui
    PRIVATE HoroEditorViewportProjectionInternal HoroEditorViewportPresentationInternal HoroEditorGuiLiveApi
        HoroEngine::NavigationAuthoringModel HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization HoroEngine::EditorTheme)

set(_horo_navigation_overlay_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-navigation-overlay")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/NavigationOverlayLayer.h"
    "${_horo_navigation_overlay_headers}/editor/screens/workspace/panels/viewport/navigation/NavigationOverlayLayer.h")
target_include_directories(HoroEditorNavigationOverlayInternal INTERFACE "$<BUILD_INTERFACE:${_horo_navigation_overlay_headers}>")
horo_configure_target_header_boundary(HoroEditorNavigationOverlayInternal)
