horo_add_isolated_sources(
    cmake/AssetIdentityTargets.cmake
    cmake/AssetCatalogTargets.cmake
    cmake/SceneIdentityTargets.cmake
    physics/ModelTargets.cmake
    runtime/scene/TriggerBindingTargets.cmake
    application/assets/ProjectPhysicsCaptureTargets.cmake)
horo_verify_isolated_links(HoroProjectPhysicsCapture
    HoroAssetCatalog HoroAssetRegistrySnapshot HoroAssetIdentity HoroFoundation nlohmann_json
    HoroPhysicsModel HoroPhysicsAuthoring HoroPhysicsDiagnostics HoroSceneIdentity HoroSceneTriggerBinding)
horo_add_isolated_tests(cmake/HoroProjectPhysicsCaptureTests.cmake)
