if(TARGET HoroEditorViewportInteractionInternal)
    add_executable(HoroEditorViewportInteractionTests unit/editor/ViewportInteractionControllerTests.cpp)
    target_include_directories(HoroEditorViewportInteractionTests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
    target_link_libraries(HoroEditorViewportInteractionTests PRIVATE HoroEditorViewportInteractionInternal
        HoroEditorViewportCameraInternal HoroEngine::EditorTheme HoroEngine::EditorLocalization)
    horo_register_catch_test(HoroEditorViewportInteractionTests LABELS "unit;editor;viewport;headless")
endif()
