add_executable(HoroEditorAgentWorkspaceTests unit/editor/EditorLocalAgentContextTests.cpp)
target_include_directories(HoroEditorAgentWorkspaceTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/unit/mcp")
target_link_libraries(HoroEditorAgentWorkspaceTests PRIVATE
    HoroMcpEditorContextReviewInternal HoroMcpEditorAgentToolsInternal HoroEngine::PlatformProjectReadFiles HoroEngine::Security)
horo_register_catch_test(HoroEditorAgentWorkspaceTests LABELS "unit;agent;headless;ci-windows")

horo_collect_linked_targets(agent_workspace_test_dependencies HoroEditorAgentWorkspaceTests)
foreach(dependency IN ITEMS HoroGui HoroEditorServices HoroRuntime HoroRenderOpenGL HoroRenderVulkan HoroRenderMetal HoroRenderD3D12)
    if(dependency IN_LIST agent_workspace_test_dependencies)
        message(FATAL_ERROR "HoroEditorAgentWorkspaceTests reaches GUI composition, runtime, or a renderer backend via ${dependency}")
    endif()
endforeach()

if(TARGET HoroGui)
    add_executable(HoroEditorImmersiveWorkspaceSceneReviewTests unit/editor/ImmersiveWorkspaceSceneReviewTests.cpp
        support/AllocationProbe.cpp)
    target_include_directories(HoroEditorImmersiveWorkspaceSceneReviewTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/unit/mcp")
    target_link_libraries(HoroEditorImmersiveWorkspaceSceneReviewTests PRIVATE
        HoroEngine::Gui HoroEditorTestInternals HoroEditorWorkspaceTestContracts HoroEngine::RuntimeScene
        HoroEngine::EditorRenderExtraction HoroEngine::Security HoroMcpEditorAgentToolsInternal
        HoroMcpEditorImmersiveInternal HoroMcpEditorCommandsInternal HoroXRSimulatorPlayHost HoroEditorPlaySceneHostInternal)
    horo_register_catch_test(HoroEditorImmersiveWorkspaceSceneReviewTests LABELS "unit;agent;headless;ci-windows")
endif()
