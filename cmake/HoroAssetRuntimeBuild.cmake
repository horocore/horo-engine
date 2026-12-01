horo_add_isolated_sources(
    cmake/AssetIdentityTargets.cmake
    cmake/AssetCatalogTargets.cmake
    cmake/AssetCookInputTargets.cmake
    cmake/PlatformFileApiPathTarget.cmake
    cmake/AssetRuntimeTargets.cmake)
horo_verify_isolated_links(HoroAssetRegistrySnapshot HoroAssetIdentity HoroFoundation)
horo_verify_isolated_links(HoroAssetRuntime HoroAssetCatalog HoroAssetRegistrySnapshot HoroAssetIdentity HoroFoundation nlohmann_json)
horo_verify_isolated_links(HoroAssetCookInputs HoroAssetCatalog HoroAssetRegistrySnapshot HoroAssetIdentity HoroFoundation nlohmann_json)
horo_add_isolated_tests(cmake/HoroAssetRuntimeTests.cmake)
