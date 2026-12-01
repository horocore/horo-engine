include(editor/widgets/theme/Targets.cmake)

add_library(HoroEditorUiLayout STATIC
    "${CMAKE_CURRENT_LIST_DIR}/controls/EditorUiLayout.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/controls/EditorUiModal.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/controls/EditorUiStack.cpp")
add_library(HoroEngine::EditorUiLayout ALIAS HoroEditorUiLayout)
target_compile_features(HoroEditorUiLayout PUBLIC cxx_std_20)
target_link_libraries(HoroEditorUiLayout PUBLIC HoroEngine::EditorTheme)

add_library(HoroEditorUiDockLayout STATIC "${CMAKE_CURRENT_LIST_DIR}/controls/EditorUiDockLayout.cpp")
add_library(HoroEngine::EditorUiDockLayout ALIAS HoroEditorUiDockLayout)
target_compile_features(HoroEditorUiDockLayout PUBLIC cxx_std_20)
target_link_libraries(HoroEditorUiDockLayout PUBLIC HoroEngine::EditorUiLayout)
