add_executable(HoroAssetPreviewServiceTests
    unit/runtime/assets/AssetPreviewServiceTests.cpp
    unit/runtime/assets/AssetPreviewRevisionTests.cpp)
target_compile_features(HoroAssetPreviewServiceTests PRIVATE cxx_std_20)
target_link_libraries(HoroAssetPreviewServiceTests PRIVATE HoroEngine::AssetPreviewService)
horo_register_catch_test(HoroAssetPreviewServiceTests LABELS "assets;preview;headless")
