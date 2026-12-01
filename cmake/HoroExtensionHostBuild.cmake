include(HoroEditorSvgDependency)

horo_add_isolated_sources(
    cmake/AssetIdentityTargets.cmake
    cmake/AssetCatalogTargets.cmake
    cmake/AssetPreviewContractTargets.cmake
    cmake/AssetContributionTargets.cmake
    security/SecureMemoryTargets.cmake
    security/CoreTargets.cmake
    platform/code_query/Targets.cmake
    platform/file_storage/Targets.cmake
    platform/NativeCapabilityTargets.cmake
    platform/ProcessTargets.cmake
    extensions/SchemaTargets.cmake
    extensions/manifest/EditorFormTargets.cmake
    extensions/manifest/EditorIconTargets.cmake
    extensions/HostTargets.cmake)

horo_verify_isolated_links(HoroExtensions
    HoroFoundation HoroAssetIdentity HoroAssetCatalog HoroAssetRegistrySnapshot HoroAssetPreviewContract HoroAssetImporterCatalog
    HoroAssetCookCache
    HoroSecureMemory HoroSecurityEnvelope HoroAgentPolicy HoroSecurityCore
    HoroPlatformErrors HoroPlatformDynamicLibrary HoroPlatformProcessContract HoroPlatformFileStorage
    HoroProjectReadFilesApi HoroPlatformProjectReadFiles HoroRootedFileNativeInternal
    HoroRootedProjectOwnersInternal HoroRootedStorageNativeInternal
    HoroExtensionSchema HoroExtensionEditorForms HoroExtensionEditorIcons
    nlohmann_json lunasvg plutovg Threads::Threads stdthreads)

horo_add_isolated_tests(cmake/HoroNativeExtensionServiceTests.cmake)
