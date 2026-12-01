add_library(HoroAssetDiagnosticsInternal INTERFACE)
set(_horo_asset_diagnostic_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/asset-diagnostics")
horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/runtime/assets/AssetErrors.h"
    "${_horo_asset_diagnostic_headers}/AssetErrors.h")
target_include_directories(HoroAssetDiagnosticsInternal INTERFACE "${_horo_asset_diagnostic_headers}")

add_library(HoroAssetRegistrySnapshot STATIC runtime/assets/registry/AssetRegistrySnapshot.cpp)
add_library(HoroEngine::AssetRegistrySnapshot ALIAS HoroAssetRegistrySnapshot)
set_target_properties(HoroAssetRegistrySnapshot PROPERTIES EXPORT_NAME AssetRegistrySnapshot)
target_compile_features(HoroAssetRegistrySnapshot PUBLIC cxx_std_20)
target_link_libraries(HoroAssetRegistrySnapshot PUBLIC HoroEngine::AssetIdentity HoroEngine::Foundation)

add_library(HoroAssetCatalog STATIC
    runtime/assets/AssetErrors.cpp
    runtime/assets/registry/AssetRegistry.cpp
    runtime/assets/registry/AssetRegistryPaths.cpp
    runtime/assets/cooker/AssetCookTypes.cpp
    runtime/assets/cooker/CookCatalog.cpp)
add_library(HoroEngine::AssetCatalog ALIAS HoroAssetCatalog)
set_target_properties(HoroAssetCatalog PROPERTIES EXPORT_NAME AssetCatalog)
target_compile_features(HoroAssetCatalog PUBLIC cxx_std_20)
target_link_libraries(HoroAssetCatalog
    PUBLIC HoroEngine::Foundation HoroEngine::AssetIdentity HoroEngine::AssetRegistrySnapshot
    PRIVATE nlohmann_json::nlohmann_json)
target_include_directories(HoroAssetCatalog PRIVATE
    "$<TARGET_PROPERTY:HoroAssetDiagnosticsInternal,INTERFACE_INCLUDE_DIRECTORIES>")
