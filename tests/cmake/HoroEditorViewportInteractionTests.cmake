if(TARGET HoroEditorViewportInteractionInternal)
    add_executable(HoroEditorViewportInteractionTests unit/editor/ViewportInteractionControllerTests.cpp)
    target_include_directories(HoroEditorViewportInteractionTests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
    target_link_libraries(HoroEditorViewportInteractionTests PRIVATE HoroEditorViewportInteractionInternal
        HoroEditorViewportCameraInternal HoroEngine::EditorTheme HoroEngine::EditorLocalization)
    add_dependencies(HoroEditorViewportInteractionTests HoroEditorColliderPresentationPublicHeaderConsumer
        HoroEditorSceneTransactionContractsPublicHeaderConsumer)
    horo_register_catch_test(HoroEditorViewportInteractionTests LINUX_FOCUSED LINUX_ISOLATED_PROFILE editor-viewport-interaction
        LABELS "unit;editor;viewport;headless")
endif()
