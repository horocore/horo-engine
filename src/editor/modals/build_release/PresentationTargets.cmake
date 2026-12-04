add_library(HoroEditorBuildReleasePresentationInternal STATIC
    editor/modals/build_release/BuildActivity.cpp
    editor/modals/build_release/BuildModal.cpp
    editor/modals/build_release/BuildReleaseModal.cpp)
target_compile_features(HoroEditorBuildReleasePresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorBuildReleasePresentationInternal
    PUBLIC HoroEditorGuiContext HoroEditorBuildReleaseModalSessionInternal HoroEngine::EditorModalHost
        HoroEngine::EditorStatusBarModel HoroEngine::GameplayBuild
    PRIVATE HoroEngine::EditorDesignSystem)

set(_horo_build_release_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-build-release-presentation")
foreach(header IN ITEMS BuildActivity.h BuildModal.h BuildReleaseModal.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_build_release_headers}/editor/modals/build_release/${header}")
endforeach()
target_include_directories(HoroEditorBuildReleasePresentationInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_build_release_headers}>")
