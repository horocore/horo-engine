add_library(HoroEditorStatusBarInternal STATIC editor/status_bar/EditorStatusBar.cpp)
target_compile_features(HoroEditorStatusBarInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorStatusBarInternal
    PUBLIC HoroEngine::EditorStatusBarModel HoroThirdParty::ImGui
    PRIVATE HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization)

set(_horo_status_bar_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-status-bar")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/EditorStatusBar.h"
    "${_horo_status_bar_headers}/editor/status_bar/EditorStatusBar.h")
target_include_directories(HoroEditorStatusBarInternal INTERFACE "${_horo_status_bar_headers}")
