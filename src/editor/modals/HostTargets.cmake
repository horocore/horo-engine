add_library(HoroEditorModalHost STATIC editor/modals/EditorModalHost.cpp)
add_library(HoroEngine::EditorModalHost ALIAS HoroEditorModalHost)
target_compile_features(HoroEditorModalHost PUBLIC cxx_std_20)
target_link_libraries(HoroEditorModalHost
    PUBLIC HoroEngine::EditorDataBus HoroEngine::EditorLocalization HoroEngine::Foundation HoroEngine::Input
    PRIVATE HoroEditorGuiLiveApi HoroEditorServiceErrorsInternal)
