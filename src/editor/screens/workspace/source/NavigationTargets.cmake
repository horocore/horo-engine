add_library(HoroEditorSourceNavigationInternal STATIC editor/screens/workspace/source/EditorSourcePresentation.cpp)
target_compile_features(HoroEditorSourceNavigationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSourceNavigationInternal
    PUBLIC HoroEngine::EditorSourceDocuments HoroEngine::EditorWorkspaceLayout HoroEditorLanguageResultInternal
    PRIVATE HoroEditorLanguageToolsInternal)

set(source_navigation_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-source-navigation")
set(source_navigation_header "editor/screens/workspace/source/EditorSourcePresentation.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${source_navigation_header}"
    "${source_navigation_headers}/${source_navigation_header}")
target_include_directories(HoroEditorSourceNavigationInternal INTERFACE "$<BUILD_INTERFACE:${source_navigation_headers}>")
