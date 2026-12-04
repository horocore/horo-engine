horo_add_isolated_sources(
    cmake/AuthoringCommonTargets.cmake
    cmake/AssetCatalogTargets.cmake
    cmake/AssetPreviewContractTargets.cmake
    cmake/AssetContributionTargets.cmake
    cmake/AssetSourceToolingTargets.cmake)
horo_verify_isolated_links(HoroAssetImportMetadata
    HoroAssetImporterCatalog HoroAssetPreviewContract HoroAssetCatalog
    HoroAssetRegistrySnapshot HoroAssetIdentity HoroFoundation nlohmann_json)
horo_verify_isolated_links(HoroAssetPreviewService
    HoroAssetPreviewContract HoroAssetCatalog
    HoroAssetRegistrySnapshot HoroAssetIdentity HoroFoundation nlohmann_json)
horo_verify_isolated_links(HoroAssetImportOperations
    HoroAssetImportMetadata HoroAssetImporterCatalog HoroAssetPreviewContract
    HoroAssetSourcePublication HoroAssetSourceTypes HoroAssetCatalog
    HoroAssetRegistrySnapshot HoroAssetIdentity HoroFoundation nlohmann_json)
add_custom_target(HoroAssetSourceTooling DEPENDS HoroAssetImportOperations HoroAssetPreviewService)
horo_add_isolated_tests(cmake/HoroAssetPreviewServiceTests.cmake)
