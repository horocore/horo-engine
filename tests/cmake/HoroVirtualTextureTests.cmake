add_executable(HoroVirtualTextureImportTests unit/runtime/virtual_texture/SourceImportTests.cpp)
target_compile_features(HoroVirtualTextureImportTests PRIVATE cxx_std_20)
target_link_libraries(HoroVirtualTextureImportTests PRIVATE HoroEngine::VirtualTextureImport)
horo_register_catch_test(HoroVirtualTextureImportTests LABELS "unit;assets;headless")

add_executable(HoroVirtualTextureCookTests
        unit/runtime/virtual_texture/PageExtractionTests.cpp
        unit/runtime/virtual_texture/PageEncodingTests.cpp
)
target_compile_features(HoroVirtualTextureCookTests PRIVATE cxx_std_20)
target_link_libraries(HoroVirtualTextureCookTests PRIVATE HoroEngine::VirtualTextureCook)
horo_register_catch_test(HoroVirtualTextureCookTests LABELS "unit;assets;headless")

add_executable(HoroVirtualTextureArtifactTests unit/runtime/virtual_texture/PageStoreTests.cpp)
target_compile_features(HoroVirtualTextureArtifactTests PRIVATE cxx_std_20)
target_link_libraries(HoroVirtualTextureArtifactTests PRIVATE HoroEngine::VirtualTextureArtifacts)
horo_register_catch_test(HoroVirtualTextureArtifactTests LABELS "unit;assets;headless")

add_executable(HoroTerrainVirtualTextureTests unit/runtime/virtual_texture/LayerCookInputTests.cpp)
target_compile_features(HoroTerrainVirtualTextureTests PRIVATE cxx_std_20)
target_include_directories(HoroTerrainVirtualTextureTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroTerrainVirtualTextureTests PRIVATE HoroEngine::TerrainVirtualTexture HoroEngine::VirtualTextureProvider)
horo_register_catch_test(HoroTerrainVirtualTextureTests LABELS "unit;terrain;assets;headless")

add_executable(HoroVirtualTexturePublicationTests unit/runtime/virtual_texture/PagePublicationTests.cpp)
target_compile_features(HoroVirtualTexturePublicationTests PRIVATE cxx_std_20)
target_include_directories(HoroVirtualTexturePublicationTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroVirtualTexturePublicationTests PRIVATE
        HoroEngine::VirtualTexturePublication HoroEngine::VirtualTextureProvider HoroEngine::Platform)
horo_register_catch_test(HoroVirtualTexturePublicationTests LABELS "unit;assets;headless")

add_executable(HoroVirtualTextureDemandTests
        unit/runtime/virtual_texture/PageEvictionTests.cpp
        support/AllocationProbe.cpp
        unit/runtime/virtual_texture/PageDemandBudgetTests.cpp
        unit/runtime/virtual_texture/PageDemandTests.cpp
        unit/runtime/virtual_texture/PageHintTests.cpp
        unit/runtime/virtual_texture/PagePriorityTests.cpp
        unit/runtime/virtual_texture/PageFeedbackQualificationTests.cpp
        unit/runtime/virtual_texture/PageFeedbackTests.cpp
        unit/runtime/virtual_texture/PageReadAdmissionTests.cpp
        unit/runtime/virtual_texture/PageReadGroupTests.cpp
)
target_compile_features(HoroVirtualTextureDemandTests PRIVATE cxx_std_20)
target_include_directories(HoroVirtualTextureDemandTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroVirtualTextureDemandTests PRIVATE HoroEngine::VirtualTextureDemand Threads::Threads)
horo_register_catch_test(HoroVirtualTextureDemandTests LABELS "unit;assets;headless")

add_executable(HoroVirtualTextureProviderTests
        support/AllocationProbe.cpp
        unit/runtime/virtual_texture/PageProviderTests.cpp
        unit/runtime/virtual_texture/PageReadJobTests.cpp
        unit/runtime/virtual_texture/PageReplayTests.cpp
)
target_compile_features(HoroVirtualTextureProviderTests PRIVATE cxx_std_20)
target_include_directories(HoroVirtualTextureProviderTests PRIVATE ${PROJECT_SOURCE_DIR}/tests/support)
target_link_libraries(HoroVirtualTextureProviderTests PRIVATE HoroEngine::VirtualTextureProvider Threads::Threads)
horo_register_catch_test(HoroVirtualTextureProviderTests LABELS "unit;assets;headless")
