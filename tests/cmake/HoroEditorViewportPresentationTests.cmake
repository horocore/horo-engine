if(TARGET HoroEditorViewportPresentationInternal)
    add_executable(HoroEditorViewportPresentationTests
        unit/editor/ViewportAssetDropRenderTests.cpp
        unit/editor/ViewportOverlayRenderTests.cpp
        unit/editor/ViewportSurfacePresentationTests.cpp)
    target_include_directories(HoroEditorViewportPresentationTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/helpers")
    target_link_libraries(HoroEditorViewportPresentationTests PRIVATE
        HoroEditorViewportPresentationInternal HoroEngine::EditorTheme HoroEngine::EditorLocalization)
    horo_register_catch_test(HoroEditorViewportPresentationTests LABELS "unit;editor;viewport;headless;native")
endif()
