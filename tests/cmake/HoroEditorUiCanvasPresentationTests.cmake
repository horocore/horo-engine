add_executable(HoroEditorUiCanvasPresentationTests unit/editor/UiCanvasPresentationTests.cpp)
target_include_directories(HoroEditorUiCanvasPresentationTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(HoroEditorUiCanvasPresentationTests PRIVATE HoroEditorUiCanvasPresentationInternal
    HoroEngine::EditorTheme HoroEngine::EditorSettings HoroEngine::EditorDataBus HoroEngine::EditorLocalization)
add_dependencies(HoroEditorUiCanvasPresentationTests HoroEditorUiCanvasEditTypesPublicHeaderConsumer)

horo_collect_linked_targets(canvas_presentation_dependencies HoroEditorUiCanvasPresentationTests)
foreach(dependency IN ITEMS HoroGui HoroEditorServices HoroRuntime HoroRenderOpenGL HoroRenderVulkan HoroRenderMetal
        HoroRenderD3D12 HoroEditorUiCanvasDocument HoroUiCanvasSourceHostInternal HoroEditorUiInspectorResources
        HoroEditorDocumentRecovery HoroUiInspectorInternal)
    if(dependency IN_LIST canvas_presentation_dependencies)
        message(FATAL_ERROR "HoroEditorUiCanvasPresentationTests reaches an unrelated owner via ${dependency}")
    endif()
endforeach()
horo_register_catch_test(HoroEditorUiCanvasPresentationTests LABELS "unit;editor;ui;headless")

add_executable(HoroEditorViewportPlayCaptionsTests unit/editor/ViewportPlayCaptionsRenderTests.cpp)
target_include_directories(HoroEditorViewportPlayCaptionsTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/helpers")
target_link_libraries(HoroEditorViewportPlayCaptionsTests PRIVATE HoroEditorViewportPlayCaptionsInternal
    HoroEngine::RuntimeUiCore HoroEngine::EditorTheme HoroEngine::EditorLocalization HoroThirdParty::ImGui)
horo_register_catch_test(HoroEditorViewportPlayCaptionsTests LABELS "unit;editor;viewport;captions;headless;sonar-coverage")
