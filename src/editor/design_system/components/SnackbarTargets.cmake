add_library(HoroEditorSnackbar STATIC editor/design_system/components/EditorSnackbarHost.cpp)
add_library(HoroEngine::EditorSnackbar ALIAS HoroEditorSnackbar)
target_compile_features(HoroEditorSnackbar PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSnackbar
    PUBLIC HoroEditorGuiContext HoroEngine::EditorDataBus HoroEngine::EditorNotifications
    PRIVATE HoroEngine::EditorDesignSystem)
