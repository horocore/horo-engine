add_library(HoroEditorTheme STATIC "${CMAKE_CURRENT_LIST_DIR}/EditorTheme.cpp")
add_library(HoroEngine::EditorTheme ALIAS HoroEditorTheme)
target_compile_features(HoroEditorTheme PUBLIC cxx_std_20)
target_link_libraries(HoroEditorTheme PUBLIC HoroThirdParty::ImGui PRIVATE HoroFoundationJsonInternal)
