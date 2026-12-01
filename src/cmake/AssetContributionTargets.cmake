add_library(HoroAssetImporterCatalog STATIC runtime/assets/importer/AssetImporterCatalog.cpp)
add_library(HoroEngine::AssetImporterCatalog ALIAS HoroAssetImporterCatalog)
set_target_properties(HoroAssetImporterCatalog PROPERTIES EXPORT_NAME AssetImporterCatalog)
target_compile_features(HoroAssetImporterCatalog PUBLIC cxx_std_20)
target_link_libraries(HoroAssetImporterCatalog PUBLIC HoroEngine::AssetCatalog HoroEngine::AssetPreviewContract)

add_library(HoroAssetCookCache STATIC runtime/assets/cache/AssetCookCache.cpp)
add_library(HoroEngine::AssetCookCache ALIAS HoroAssetCookCache)
set_target_properties(HoroAssetCookCache PROPERTIES EXPORT_NAME AssetCookCache)
target_compile_features(HoroAssetCookCache PUBLIC cxx_std_20)
target_link_libraries(HoroAssetCookCache PUBLIC HoroEngine::AssetCatalog)

foreach(target HoroAssetImporterCatalog HoroAssetCookCache)
    target_include_directories(${target} PRIVATE
        "$<TARGET_PROPERTY:HoroAssetDiagnosticsInternal,INTERFACE_INCLUDE_DIRECTORIES>")
endforeach()
