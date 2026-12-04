add_library(HoroEditorStartupScreens STATIC
    editor/screens/welcome/WelcomeScreen.cpp
    editor/screens/project_creation/ProjectCreationScreen.cpp
    editor/screens/project_loading/ProjectLoadingScreen.cpp)
add_library(HoroEngine::EditorStartupScreens ALIAS HoroEditorStartupScreens)
target_compile_features(HoroEditorStartupScreens PUBLIC cxx_std_20)
target_include_directories(HoroEditorStartupScreens PRIVATE "${PROJECT_SOURCE_DIR}/vendor/pfd")
target_link_libraries(HoroEditorStartupScreens PRIVATE
    HoroEngine::GuiScreenHost HoroGuiScreenHostSupportInternal HoroEditorStartupViewsInternal HoroEditorProjectCreationViewInternal
    HoroEngine::EditorProjectCreation HoroEngine::EditorProjectOpen HoroEngine::EditorRecentProjects HoroEngine::EditorWelcome
    HoroEditorProjectMetadataInternal HoroEditorGuiLiveApi HoroEditorRendererAvailabilityInternal
    HoroEngine::EditorModalHost HoroEngine::Input HoroThirdParty::ImGui)
