find_package(Threads REQUIRED)

add_executable(HoroTerrainApiTests
        unit/runtime/terrain/FoliageDefinitionTests.cpp
        unit/runtime/terrain/TerrainCompositionTests.cpp
        unit/runtime/terrain/TerrainDescriptorTests.cpp
        unit/runtime/terrain/TerrainFoliageRegistryTests.cpp
        unit/runtime/terrain/TerrainIdentityTests.cpp
)
target_compile_features(HoroTerrainApiTests PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainApiTests PRIVATE HoroEngine::TerrainApi Threads::Threads)
horo_register_catch_test(HoroTerrainApiTests LABELS "unit;terrain;headless")

add_executable(HoroTerrainImportTests
        unit/runtime/terrain/TerrainSourceImportTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroTerrainImportTests PRIVATE cxx_std_20)
target_include_directories(HoroTerrainImportTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/support)
target_link_libraries(HoroTerrainImportTests PRIVATE HoroEngine::TerrainImport)
horo_register_catch_test(HoroTerrainImportTests LABELS "unit;terrain;assets;headless")

add_executable(HoroTerrainAuthoringTests unit/editor/TerrainAuthoringDocumentTests.cpp)
target_compile_features(HoroTerrainAuthoringTests PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainAuthoringTests PRIVATE HoroEngine::TerrainAuthoring)
horo_register_catch_test(HoroTerrainAuthoringTests
    LABELS "unit;editor;terrain;headless;lifecycle"
    WINDOWS_FOCUSED_OWNER HoroTerrainAuthoring)

add_executable(HoroTerrainAuthoringSourceCodecTests
        unit/runtime/terrain/TerrainAuthoringSourceCodecTests.cpp)
target_compile_features(HoroTerrainAuthoringSourceCodecTests PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainAuthoringSourceCodecTests PRIVATE HoroEngine::TerrainImport)
horo_register_catch_test(HoroTerrainAuthoringSourceCodecTests LABELS "unit;terrain;headless")

add_executable(HoroTerrainAuthoringSourceCodecPublicConsumer support/TerrainAuthoringSourceCodecPublicConsumer.cpp)
target_compile_features(HoroTerrainAuthoringSourceCodecPublicConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroTerrainAuthoringSourceCodecPublicConsumer PRIVATE HoroEngine::TerrainImport)
add_test(NAME HoroTerrainAuthoringSourceCodecPublicConsumer COMMAND HoroTerrainAuthoringSourceCodecPublicConsumer)
set_tests_properties(HoroTerrainAuthoringSourceCodecPublicConsumer PROPERTIES LABELS "unit;terrain;public_headers;headless")
