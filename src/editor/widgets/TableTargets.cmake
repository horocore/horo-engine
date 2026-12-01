add_library(HoroEditorUiTable STATIC "${CMAKE_CURRENT_LIST_DIR}/controls/EditorUiTable.cpp")
add_library(HoroEngine::EditorUiTable ALIAS HoroEditorUiTable)
target_compile_features(HoroEditorUiTable PUBLIC cxx_std_20)
target_link_libraries(HoroEditorUiTable PUBLIC HoroEngine::EditorTheme)
