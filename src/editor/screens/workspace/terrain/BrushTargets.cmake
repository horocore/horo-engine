add_library(HoroEditorTerrainBrushesInternal STATIC
    editor/screens/workspace/terrain/TerrainBrushGeometry.cpp
    editor/screens/workspace/terrain/brushes/FoliagePaintProducer.cpp
    editor/screens/workspace/terrain/brushes/TerrainPaintProducer.cpp
    editor/screens/workspace/terrain/brushes/TerrainSculptProducer.cpp
    editor/screens/workspace/terrain/foliage/FoliagePaletteModel.cpp
    editor/screens/workspace/terrain/foliage/FoliageSelectionModel.cpp
)
target_compile_features(HoroEditorTerrainBrushesInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorTerrainBrushesInternal PUBLIC HoroEngine::TerrainAuthoring)

set(_horo_editor_terrain_brush_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-terrain-brushes")
foreach(header IN ITEMS brushes/FoliagePaintProducer.h brushes/TerrainPaintProducer.h brushes/TerrainSculptProducer.h
        foliage/FoliagePaletteModel.h foliage/FoliageSelectionModel.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_editor_terrain_brush_headers}/editor/screens/workspace/terrain/${header}")
endforeach()
target_include_directories(HoroEditorTerrainBrushesInternal INTERFACE "$<BUILD_INTERFACE:${_horo_editor_terrain_brush_headers}>")
