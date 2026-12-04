add_library(HoroAssetImportMetadata STATIC runtime/assets/importer/AssetImportMetadata.cpp)
add_library(HoroEngine::AssetImportMetadata ALIAS HoroAssetImportMetadata)
set_target_properties(HoroAssetImportMetadata PROPERTIES EXPORT_NAME AssetImportMetadata)
target_compile_features(HoroAssetImportMetadata PUBLIC cxx_std_20)
target_link_libraries(HoroAssetImportMetadata
    PUBLIC HoroEngine::AssetImporterCatalog
    PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroAssetPreviewService STATIC runtime/assets/preview/AssetPreviewService.cpp)
add_library(HoroEngine::AssetPreviewService ALIAS HoroAssetPreviewService)
set_target_properties(HoroAssetPreviewService PROPERTIES EXPORT_NAME AssetPreviewService)
target_compile_features(HoroAssetPreviewService PUBLIC cxx_std_20)
target_link_libraries(HoroAssetPreviewService
    PUBLIC HoroEngine::AssetPreviewContract HoroEngine::Foundation
    PRIVATE HoroEngine::AssetCatalog)

add_library(HoroAssetImportOperations STATIC
    runtime/assets/importer/AssetImportOperation.cpp
    runtime/assets/importer/AssetImportFileFacts.cpp
    runtime/assets/importer/AssetReimport.cpp
    runtime/assets/importer/AssetReimportAdmission.cpp
    runtime/assets/importer/AssetReimportPublication.cpp)
add_library(HoroEngine::AssetImportOperations ALIAS HoroAssetImportOperations)
set_target_properties(HoroAssetImportOperations PROPERTIES EXPORT_NAME AssetImportOperations)
target_compile_features(HoroAssetImportOperations PUBLIC cxx_std_20)
target_link_libraries(HoroAssetImportOperations
    PUBLIC HoroEngine::AssetImportMetadata
    PRIVATE HoroEngine::AssetSourcePublication)

foreach(target HoroAssetImportMetadata HoroAssetPreviewService HoroAssetImportOperations)
    target_include_directories(${target} PRIVATE
        "$<TARGET_PROPERTY:HoroAssetDiagnosticsInternal,INTERFACE_INCLUDE_DIRECTORIES>")
endforeach()
