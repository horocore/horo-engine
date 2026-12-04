add_library(HoroEditorInputActionsInternal STATIC
    editor/input/EditorInputActions.cpp editor/input/WorkspaceInputShortcut.cpp editor/input/WorkspaceSceneShortcut.cpp)
target_compile_features(HoroEditorInputActionsInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorInputActionsInternal PUBLIC HoroEngine::Input)

set(_horo_editor_input_action_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-input-actions")
foreach(header IN ITEMS editor/input/EditorInputActions.h editor/input/WorkspaceHistoryShortcut.h editor/input/WorkspaceInputShortcut.h
        editor/input/WorkspaceSceneShortcut.h editor/project_model/EditorTransformTool.h)
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${header}" "${_horo_editor_input_action_headers}/${header}")
endforeach()
target_include_directories(HoroEditorInputActionsInternal INTERFACE "${_horo_editor_input_action_headers}")
