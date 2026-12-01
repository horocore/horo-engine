add_library(HoroEditorInputActionsInternal STATIC editor/input/EditorInputActions.cpp)
target_compile_features(HoroEditorInputActionsInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorInputActionsInternal PUBLIC HoroEngine::Input)

set(_horo_editor_input_action_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-input-actions")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/EditorInputActions.h"
    "${_horo_editor_input_action_headers}/editor/input/EditorInputActions.h")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/WorkspaceHistoryShortcut.h"
    "${_horo_editor_input_action_headers}/editor/input/WorkspaceHistoryShortcut.h")
target_include_directories(HoroEditorInputActionsInternal INTERFACE "${_horo_editor_input_action_headers}")
