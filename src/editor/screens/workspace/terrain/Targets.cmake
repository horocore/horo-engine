add_library(HoroEditorTerrainBrushesInternal STATIC
    editor/screens/workspace/terrain/TerrainBrushGeometry.cpp
    editor/screens/workspace/terrain/brushes/TerrainPaintProducer.cpp
    editor/screens/workspace/terrain/brushes/TerrainSculptProducer.cpp
)
target_compile_features(HoroEditorTerrainBrushesInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorTerrainBrushesInternal PUBLIC HoroEngine::TerrainAuthoring)

add_library(HoroEditorTerrainAssetFormatInternal STATIC editor/screens/workspace/terrain/assets/TerrainAssetFormat.cpp)
target_compile_features(HoroEditorTerrainAssetFormatInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorTerrainAssetFormatInternal PUBLIC HoroEngine::Assets HoroEngine::TerrainImport)

set(_horo_editor_terrain_asset_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-terrain-asset-format")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/assets/TerrainAssetFormat.h"
    "${_horo_editor_terrain_asset_headers}/editor/screens/workspace/terrain/assets/TerrainAssetFormat.h")
target_include_directories(HoroEditorTerrainAssetFormatInternal INTERFACE "$<BUILD_INTERFACE:${_horo_editor_terrain_asset_headers}>")

add_library(HoroEditorTerrainDocumentHostInternal STATIC
    editor/screens/workspace/terrain/document/TerrainDocumentHost.cpp
    editor/screens/workspace/terrain/document/TerrainDocumentResources.cpp
    editor/screens/workspace/terrain/document/TerrainDocumentPublication.cpp
    editor/screens/workspace/terrain/document/TerrainDocumentTools.cpp
)
target_compile_features(HoroEditorTerrainDocumentHostInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorTerrainDocumentHostInternal
    PUBLIC HoroEditorTerrainBrushesInternal HoroEditorTerrainAssetFormatInternal HoroEngine::AssetSourcePublication
        HoroEngine::Assets HoroEngine::WorkspaceCommandContracts
    PRIVATE HoroEngine::EditorSourceDocuments HoroEngine::ProjectMutationGuard HoroEngine::Foundation)
