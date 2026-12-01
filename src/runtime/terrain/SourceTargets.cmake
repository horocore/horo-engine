add_library(HoroTerrainApi STATIC
        runtime/terrain/api/FoliageDefinition.cpp
        runtime/terrain/api/TerrainComposition.cpp
        runtime/terrain/api/TerrainDescriptor.cpp
        runtime/terrain/api/TerrainErrors.cpp
        runtime/terrain/api/TerrainFoliageRegistry.cpp
        runtime/terrain/api/TerrainIdentity.cpp
        runtime/terrain/api/TerrainMaterial.cpp
)
add_library(HoroEngine::TerrainApi ALIAS HoroTerrainApi)
target_compile_features(HoroTerrainApi PUBLIC cxx_std_20)
target_link_libraries(HoroTerrainApi PUBLIC HoroEngine::Foundation)

add_library(HoroTerrainImport STATIC
        runtime/terrain/import/FoliageAuthoringSource.cpp
        runtime/terrain/import/FoliageTypeSource.cpp
        runtime/terrain/import/TerrainAuthoringSourceCodec.cpp
        runtime/terrain/import/TerrainPngDecoder.cpp
        runtime/terrain/import/TerrainSourceErrors.cpp
        runtime/terrain/import/TerrainSourceImport.cpp
)
add_library(HoroEngine::TerrainImport ALIAS HoroTerrainImport)
target_compile_features(HoroTerrainImport PUBLIC cxx_std_20)
target_include_directories(HoroTerrainImport PRIVATE ${PROJECT_SOURCE_DIR}/vendor/stb)
target_link_libraries(HoroTerrainImport PUBLIC HoroEngine::TerrainApi HoroEngine::AssetIdentity)
