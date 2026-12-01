add_library(HoroEditorSourceWorkspaceProjectionInternal STATIC editor/screens/workspace/source/SourceTabProjection.cpp)
target_compile_features(HoroEditorSourceWorkspaceProjectionInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSourceWorkspaceProjectionInternal
    PUBLIC HoroEngine::EditorSourceSnapshots
    PRIVATE HoroEngine::EditorSourceDocuments HoroEngine::EditorWorkspaceLayout)

set(_horo_source_tab_projection_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-source-tab-projection")
set(_horo_source_tab_projection_header "editor/screens/workspace/source/SourceTabProjection.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_source_tab_projection_header}"
    "${_horo_source_tab_projection_headers}/${_horo_source_tab_projection_header}")
target_include_directories(HoroEditorSourceWorkspaceProjectionInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_source_tab_projection_headers}>")
