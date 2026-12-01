include(HoroUtf8procDependency)

horo_add_isolated_sources(
    cmake/AssetIdentityTargets.cmake
    cmake/AssetCatalogTargets.cmake
    runtime/animation/ModelTargets.cmake
    runtime/animation/RuntimeTargets.cmake
    runtime/animation/CodecTargets.cmake)
horo_verify_isolated_links(HoroAnimationRuntime HoroAnimationApi HoroFoundation HoroAssetIdentity
    HoroAnimationStateMachineInternal HoroAnimationBlendTreeMathInternal HoroAnimationGraphCommitInternal)
horo_verify_isolated_links(HoroAnimationGraphSourceCodec
    HoroAnimationApi HoroFoundation HoroAssetIdentity nlohmann_json)
horo_verify_isolated_links(HoroAnimationAssetSourceCodec HoroAnimationCookedFieldsInternal
    HoroAnimationCookedAssets HoroAnimationApi HoroAssetCatalog HoroAssetRegistrySnapshot HoroFoundation HoroAssetIdentity
    nlohmann_json utf8proc)
add_custom_target(HoroAnimationCore DEPENDS
    HoroAnimationRuntime HoroAnimationGraphSourceCodec HoroAnimationAssetSourceCodec)
horo_add_isolated_tests(cmake/HoroAnimationCoreTests.cmake)
