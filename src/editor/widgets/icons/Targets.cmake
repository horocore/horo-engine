add_library(HoroEditorIcons STATIC "${CMAKE_CURRENT_LIST_DIR}/EditorIcons.cpp")
add_library(HoroEngine::EditorIcons ALIAS HoroEditorIcons)
target_compile_features(HoroEditorIcons PUBLIC cxx_std_20)
target_link_libraries(HoroEditorIcons PUBLIC HoroThirdParty::ImGui)
