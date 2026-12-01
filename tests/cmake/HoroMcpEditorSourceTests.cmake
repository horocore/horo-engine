add_executable(HoroMcpEditorSourceTests unit/editor/EditorSourceMcpToolsTests.cpp)
target_link_libraries(HoroMcpEditorSourceTests PRIVATE
    HoroEditorSourceNavigationInternal HoroMcpEditorCommandsInternal HoroEngine::McpSession)
horo_register_catch_test(HoroMcpEditorSourceTests LABELS "unit;editor;mcp;source;headless")

horo_collect_linked_targets(mcp_source_test_dependencies HoroMcpEditorSourceTests)
foreach(dependency IN ITEMS HoroGui HoroEditorServices HoroRuntime HoroThirdPartyImGui)
    if(dependency IN_LIST mcp_source_test_dependencies)
        message(FATAL_ERROR "HoroMcpEditorSourceTests reaches GUI composition or runtime via ${dependency}")
    endif()
endforeach()
