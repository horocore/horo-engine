add_library(HoroAssetCookInputs STATIC
    runtime/assets/cooker/AssetCookInputSnapshot.cpp
    runtime/assets/cooker/AssetCookKeyProjection.cpp)
add_library(HoroEngine::AssetCookInputs ALIAS HoroAssetCookInputs)
set_target_properties(HoroAssetCookInputs PROPERTIES EXPORT_NAME AssetCookInputs)
target_compile_features(HoroAssetCookInputs PUBLIC cxx_std_20)
target_link_libraries(HoroAssetCookInputs PUBLIC HoroEngine::AssetCatalog)
target_include_directories(HoroAssetCookInputs PRIVATE
    "$<TARGET_PROPERTY:HoroAssetDiagnosticsInternal,INTERFACE_INCLUDE_DIRECTORIES>")
