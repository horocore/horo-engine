add_executable(HoroEditorInputMappingTests
    unit/editor/InputMappingPresentationTests.cpp
    unit/editor/InputMappingAccessibilityTests.cpp
    unit/editor/InputGyroscopeEditorTests.cpp)
target_include_directories(HoroEditorInputMappingTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroEditorInputMappingTests PRIVATE
    HoroEditorInputMappingPresentationInternal HoroEngine::EditorSettings HoroEngine::EditorTheme)
horo_register_catch_test(HoroEditorInputMappingTests LABELS native editor input headless sonar-coverage)

horo_collect_linked_targets(_horo_input_mapping_test_dependencies HoroEditorInputMappingTests)
foreach(dependency IN ITEMS HoroGui HoroEditorServices HoroEditorWorkspaceLayout HoroInputSdl HoroRuntime
        HoroRenderOpenGL HoroRenderMetal HoroRenderVulkan HoroRenderD3D12)
    if(dependency IN_LIST _horo_input_mapping_test_dependencies)
        message(FATAL_ERROR "Input Mapping tests reach an editor host, native Input, runtime or backend via ${dependency}")
    endif()
endforeach()
