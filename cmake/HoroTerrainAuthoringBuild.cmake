horo_add_isolated_sources(
    cmake/AssetIdentityTargets.cmake
    runtime/terrain/SourceTargets.cmake
    runtime/terrain/AuthoringTargets.cmake)
horo_verify_isolated_links(HoroTerrainAuthoring HoroTerrainImport HoroTerrainApi HoroAssetIdentity HoroFoundation)
horo_add_isolated_tests(cmake/HoroTerrainAuthoringTests.cmake)
