include(editor/gameplay/host/PlayStateTargets.cmake)

add_library(HoroEditorWorkspaceToolbarInternal STATIC "${CMAKE_CURRENT_LIST_DIR}/WorkspaceToolbar.cpp")
target_compile_features(HoroEditorWorkspaceToolbarInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorkspaceToolbarInternal
    PUBLIC HoroEditorPlayStateInternal
    PRIVATE HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization HoroEngine::EditorTheme HoroThirdParty::ImGui)

set(_horo_toolbar_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-workspace-toolbar")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/WorkspaceToolbar.h"
    "${_horo_toolbar_headers}/editor/screens/workspace/toolbar/WorkspaceToolbar.h")
target_include_directories(HoroEditorWorkspaceToolbarInternal INTERFACE "$<BUILD_INTERFACE:${_horo_toolbar_headers}>")
horo_configure_target_header_boundary(HoroEditorWorkspaceToolbarInternal NO_PRIVATE_SOURCE_ROOT)
