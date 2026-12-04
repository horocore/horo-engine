add_library(HoroEditorPCGWorkspaceModelInternal STATIC
    editor/screens/workspace/pcg/PCGWorkspace.cpp
    editor/screens/workspace/pcg/PCGEditorCatalog.cpp)
target_compile_features(HoroEditorPCGWorkspaceModelInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPCGWorkspaceModelInternal PUBLIC HoroEngine::EditorPCGDocument)

set(_horo_pcg_workspace_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-pcg-workspace")
foreach(_horo_pcg_workspace_header IN ITEMS PCGEditorRequest.h PCGWorkspace.h PCGWorkspaceTypes.h)
    set(_horo_pcg_workspace_path "editor/screens/workspace/pcg/${_horo_pcg_workspace_header}")
    horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/${_horo_pcg_workspace_path}"
        "${_horo_pcg_workspace_headers}/${_horo_pcg_workspace_path}")
endforeach()
target_include_directories(HoroEditorPCGWorkspaceModelInternal INTERFACE "$<BUILD_INTERFACE:${_horo_pcg_workspace_headers}>")
