horo_add_isolated_sources(
    cmake/AssetIdentityTargets.cmake
    runtime/terrain/SourceTargets.cmake
    runtime/terrain/CookTargets.cmake)
horo_verify_isolated_links(HoroTerrainCook HoroTerrainFoliageCook HoroTerrainImport HoroTerrainApi HoroAssetIdentity HoroFoundation)
horo_add_isolated_tests(cmake/HoroTerrainCookTests.cmake)
