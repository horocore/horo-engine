include(HoroUtf8procDependency)

horo_add_isolated_sources(
    cmake/AssetIdentityTargets.cmake
    cmake/AssetCatalogTargets.cmake
    cmake/PlatformFileApiPathTarget.cmake
    cmake/AssetRuntimeTargets.cmake
    cmake/SceneIdentityTargets.cmake
    foundation/time/DurationTargets.cmake
    runtime/ui/AccessibilityTargets.cmake
    runtime/ui/CaptionTargets.cmake
    runtime/ui/SceneContractTargets.cmake
    runtime/ui/CoreTargets.cmake)
horo_verify_isolated_links(HoroRuntimeUiCore HoroSceneIdentity HoroFoundation HoroAssetRuntime HoroAssetCatalog HoroAssetRegistrySnapshot
    HoroAssetIdentity HoroCaptionTransport HoroUiSceneContracts HoroUiAccessibilityTypes nlohmann_json utf8proc)
horo_add_isolated_tests(cmake/HoroRuntimeUiCoreTests.cmake)
