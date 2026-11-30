horo_add_isolated_sources(
    cmake/AssetIdentityTargets.cmake
    cmake/AssetCatalogTargets.cmake
    cmake/PlatformFileApiPathTarget.cmake
    cmake/AssetRuntimeTargets.cmake)
horo_verify_isolated_links(HoroAssetRuntime HoroAssetCatalog HoroAssetIdentity HoroFoundation nlohmann_json)
horo_add_isolated_tests(cmake/HoroAssetRuntimeTests.cmake)
