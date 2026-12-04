horo_add_isolated_sources(
    cmake/AssetIdentityTargets.cmake
    cmake/AssetCatalogTargets.cmake
    cmake/SceneIdentityTargets.cmake
    physics/ModelTargets.cmake
    physics/CollisionTargets.cmake)
horo_verify_isolated_links(HoroPhysicsCollision HoroPhysicsModel HoroPhysicsAuthoring HoroPhysicsDiagnostics
    HoroAssetCatalog HoroAssetRegistrySnapshot HoroAssetIdentity HoroSceneIdentity HoroFoundation nlohmann_json)
horo_add_isolated_tests(cmake/HoroPhysicsCollisionTests.cmake)
