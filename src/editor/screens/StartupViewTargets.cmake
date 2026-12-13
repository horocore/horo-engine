include("${CMAKE_CURRENT_LIST_DIR}/../widgets/controls/LabelWrapTargets.cmake")

add_library(HoroEditorStartupViewsInternal STATIC
    editor/screens/welcome/WelcomeView.cpp
    editor/screens/project_loading/ProjectLoadingView.cpp)
target_compile_features(HoroEditorStartupViewsInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorStartupViewsInternal
    PUBLIC HoroEditorGuiContext HoroEngine::EditorStartupViewModel HoroEngine::EditorLocalization HoroThirdParty::ImGui
    PRIVATE HoroEngine::EditorDesignSystem HoroEditorLabelWrapInternal)

set(_horo_startup_view_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-startup-views")
foreach(header welcome/WelcomeView.h project_loading/ProjectLoadingView.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_startup_view_headers}/editor/screens/${header}")
endforeach()
target_include_directories(HoroEditorStartupViewsInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_startup_view_headers}>")
