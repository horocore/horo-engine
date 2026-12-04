add_library(HoroAssetRuntime STATIC
    runtime/assets/package/AssetArchive.cpp
    runtime/assets/package/AssetChunkPlan.cpp
    runtime/assets/runtime_provider/AssetProviderRead.h
    runtime/assets/runtime_provider/AssetProvider.cpp
    runtime/assets/cache/AssetPayloadCache.cpp)
add_library(HoroEngine::AssetRuntime ALIAS HoroAssetRuntime)
target_compile_features(HoroAssetRuntime PUBLIC cxx_std_20)
target_include_directories(HoroAssetRuntime PRIVATE
    "$<TARGET_PROPERTY:HoroPlatformFileApiPathInternal,INTERFACE_INCLUDE_DIRECTORIES>"
    "$<TARGET_PROPERTY:HoroAssetDiagnosticsInternal,INTERFACE_INCLUDE_DIRECTORIES>")
target_link_libraries(HoroAssetRuntime PUBLIC HoroEngine::Foundation HoroEngine::AssetCatalog)
