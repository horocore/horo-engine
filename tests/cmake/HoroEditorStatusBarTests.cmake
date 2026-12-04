add_executable(HoroEditorStatusBarModelTests unit/editor/EditorStatusBarModelTests.cpp)
target_link_libraries(HoroEditorStatusBarModelTests PRIVATE HoroEngine::EditorStatusBarModel)
horo_register_catch_test(HoroEditorStatusBarModelTests LABELS "native")

if(TARGET HoroEditorStatusBarInternal)
    add_executable(HoroEditorStatusBarRenderTests unit/editor/EditorStatusBarRenderTests.cpp)
    target_include_directories(HoroEditorStatusBarRenderTests PRIVATE "${PROJECT_SOURCE_DIR}/tests")
    target_link_libraries(HoroEditorStatusBarRenderTests PRIVATE
        HoroEditorStatusBarInternal HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization)
    horo_register_catch_test(HoroEditorStatusBarRenderTests LINUX_FOCUSED LINUX_ISOLATED_PROFILE editor-widgets
        LABELS "editor;headless;sonar-coverage")
endif()
