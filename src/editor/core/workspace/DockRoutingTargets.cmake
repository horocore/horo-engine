add_library(HoroEditorWorkspaceDockRoutingInternal STATIC editor/core/workspace/WorkspaceDockLayoutState.cpp)
target_compile_features(HoroEditorWorkspaceDockRoutingInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorWorkspaceDockRoutingInternal PUBLIC HoroEngine::EditorWorkspaceLayoutModel HoroEngine::FoundationCore)
horo_verify_isolated_links(HoroEditorWorkspaceDockRoutingInternal
    HoroEditorWorkspaceLayoutModel HoroWorkspaceCommandContracts HoroFoundationCore)

set(_horo_dock_routing_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/workspace-dock-routing")
foreach(header IN ITEMS WorkspaceDockLayoutState.h WorkspaceDockPlacement.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_dock_routing_headers}/editor/core/workspace/${header}")
endforeach()
target_include_directories(HoroEditorWorkspaceDockRoutingInternal INTERFACE "$<BUILD_INTERFACE:${_horo_dock_routing_headers}>")
