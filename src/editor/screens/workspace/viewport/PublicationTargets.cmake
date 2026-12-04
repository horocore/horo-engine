add_library(HoroEditorWorkspaceViewportPublicationInternal STATIC
    editor/screens/workspace/viewport/EditorWorkspaceViewportPublication.cpp)
target_compile_features(HoroEditorWorkspaceViewportPublicationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorkspaceViewportPublicationInternal PUBLIC
    HoroEngine::PrimitiveMesh HoroEngine::EditorRenderExtraction HoroEditorViewportSnapshotInternal
    HoroEditorViewportStateInternal HoroEditorXrSceneInternal)

set(_horo_workspace_viewport_publication_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-workspace-viewport-publication")
set(_horo_workspace_viewport_publication_header "editor/screens/workspace/viewport/EditorWorkspaceViewportPublication.h")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_workspace_viewport_publication_header}"
    "${_horo_workspace_viewport_publication_headers}/${_horo_workspace_viewport_publication_header}")
target_include_directories(HoroEditorWorkspaceViewportPublicationInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_workspace_viewport_publication_headers}>")
