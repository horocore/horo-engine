add_library(HoroEditorTerrainViewportCookControlsInternal STATIC
    editor/screens/workspace/terrain/viewport/TerrainViewportCookControls.cpp)
target_compile_features(HoroEditorTerrainViewportCookControlsInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorTerrainViewportCookControlsInternal PRIVATE
    HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization HoroEngine::EditorTheme HoroEngine::FoundationCore)

set(_horo_terrain_cook_controls_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-terrain-viewport-cook-controls")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/TerrainViewportCookControls.h"
    "${_horo_terrain_cook_controls_headers}/editor/screens/workspace/terrain/viewport/TerrainViewportCookControls.h")
target_include_directories(HoroEditorTerrainViewportCookControlsInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_terrain_cook_controls_headers}>")
horo_configure_target_header_boundary(HoroEditorTerrainViewportCookControlsInternal)
