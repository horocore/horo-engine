add_library(HoroTerrainFoliageCook STATIC
        runtime/terrain/cook/FoliageClusterCook.cpp
        runtime/terrain/cook/FoliageClusterCookOwner.cpp
        runtime/terrain/cook/FoliagePlacementCook.cpp
)
target_compile_features(HoroTerrainFoliageCook PUBLIC cxx_std_20)
target_link_libraries(HoroTerrainFoliageCook PUBLIC HoroEngine::TerrainImport)

add_library(HoroTerrainCook STATIC
        runtime/terrain/cook/TerrainPayloadManifest.cpp
        runtime/terrain/cook/TerrainPayloadManifestCodec.cpp
        runtime/terrain/cook/TerrainPayloadManifestValidation.cpp
        runtime/terrain/cook/TerrainSourceArtifacts.cpp
        runtime/terrain/cook/TerrainSourceArtifactValidation.cpp
        runtime/terrain/cook/TerrainTileCook.cpp
        runtime/terrain/cook/TerrainTileCookCodec.cpp
        runtime/terrain/cook/TerrainTileCookErrors.cpp
)
add_library(HoroEngine::TerrainCook ALIAS HoroTerrainCook)
target_compile_features(HoroTerrainCook PUBLIC cxx_std_20)
target_link_libraries(HoroTerrainCook PUBLIC HoroEngine::TerrainImport HoroTerrainFoliageCook)
