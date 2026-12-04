add_library(HoroEditorThemeLiveReloadInternal STATIC editor/app/EditorThemeLiveReload.cpp)
target_compile_features(HoroEditorThemeLiveReloadInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorThemeLiveReloadInternal
    PUBLIC HoroEngine::EditorTheme
    PRIVATE HoroEngine::EditorDataBus HoroEngine::Foundation)
