if(TARGET HoroEditorViewportPresentationInternal)
    add_executable(HoroEditorViewportPresentationTests
        unit/editor/ViewportAssetDropRenderTests.cpp
        unit/editor/ViewportOverlayRenderTests.cpp
        unit/editor/ViewportSurfacePresentationTests.cpp)
    target_include_directories(HoroEditorViewportPresentationTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/helpers"
        "${CMAKE_CURRENT_SOURCE_DIR}/support")
    target_link_libraries(HoroEditorViewportPresentationTests PRIVATE
        HoroEditorViewportPresentationInternal HoroEditorAssetDropPolicyInternal HoroEditorViewportSurfaceInternal
        HoroEngine::EditorTheme HoroEngine::EditorLocalization)
    horo_register_catch_test(HoroEditorViewportPresentationTests
        LINUX_ISOLATED_PROFILE editor-viewport-presentation
        LINUX_FOCUSED_SOURCES
            unit/editor/ViewportAssetDropRenderTests.cpp
            unit/editor/ViewportOverlayRenderTests.cpp
            unit/editor/ViewportSurfacePresentationTests.cpp
        LABELS "unit;editor;viewport;headless;native")
endif()

if(TARGET HoroEditorTerrainViewportCookControlsInternal)
    add_executable(HoroTerrainViewportCookControlsTests unit/editor/TerrainViewportCookControlsTests.cpp)
    target_include_directories(HoroTerrainViewportCookControlsTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/helpers")
    target_link_libraries(HoroTerrainViewportCookControlsTests PRIVATE
        HoroEditorTerrainViewportCookControlsInternal HoroEngine::EditorTheme HoroEngine::EditorLocalization HoroEngine::FoundationCore)
    horo_register_catch_test(HoroTerrainViewportCookControlsTests LABELS "unit;editor;terrain;viewport;headless;native")
endif()

if(TARGET HoroEditorNavigationOverlayInternal)
    add_executable(HoroEditorNavigationOverlayTests unit/editor/NavigationOverlayRenderTests.cpp)
    target_include_directories(HoroEditorNavigationOverlayTests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/helpers" "${CMAKE_CURRENT_SOURCE_DIR}/support")
    target_link_libraries(HoroEditorNavigationOverlayTests PRIVATE
        HoroEditorNavigationOverlayInternal HoroEngine::EditorTheme HoroEngine::EditorLocalization)
    if(HORO_ISOLATED_BUILD_MODULE)
        target_sources(HoroEditorNavigationViewportPublicHeaderConsumer PRIVATE support/NavigationViewportHeaderBoundary.cpp)
    endif()
    add_dependencies(HoroEditorNavigationOverlayTests HoroEditorNavigationViewportPublicHeaderConsumer
        HoroEditorNavigationViewportAccessPublicHeaderConsumer)
    horo_register_catch_test(HoroEditorNavigationOverlayTests LABELS "unit;editor;viewport;navigation;headless;native")
endif()
