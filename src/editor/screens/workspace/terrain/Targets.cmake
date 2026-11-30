add_library(HoroEditorTerrainBrushesInternal STATIC
    editor/screens/workspace/terrain/TerrainBrushGeometry.cpp
    editor/screens/workspace/terrain/brushes/TerrainPaintProducer.cpp
    editor/screens/workspace/terrain/brushes/TerrainSculptProducer.cpp
)
target_compile_features(HoroEditorTerrainBrushesInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorTerrainBrushesInternal PUBLIC HoroEngine::TerrainAuthoring)

add_library(HoroEditorTerrainDocumentHostInternal STATIC
    editor/screens/workspace/terrain/assets/TerrainAssetFormat.cpp
    editor/screens/workspace/terrain/document/TerrainDocumentHost.cpp
    editor/screens/workspace/terrain/document/TerrainDocumentResources.cpp
    editor/screens/workspace/terrain/document/TerrainDocumentPublication.cpp
    editor/screens/workspace/terrain/document/TerrainDocumentTools.cpp
)
target_compile_features(HoroEditorTerrainDocumentHostInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorTerrainDocumentHostInternal
    PUBLIC HoroEditorTerrainBrushesInternal HoroEngine::AssetSourcePublication
        HoroEngine::Assets HoroEngine::WorkspaceCommandContracts
    PRIVATE HoroEngine::EditorSourceDocuments HoroEngine::ProjectMutationGuard HoroEngine::Foundation)
