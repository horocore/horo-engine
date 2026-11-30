# Non-installed narrow source codec contract; no repository-wide src/include usage requirement is exposed.
add_library(HoroFoundationJsonInternal INTERFACE)
target_include_directories(HoroFoundationJsonInternal INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/foundation/json>)
target_link_libraries(HoroFoundationJsonInternal INTERFACE nlohmann_json::nlohmann_json)

include(cmake/AssetIdentityTargets.cmake)

add_library(HoroAssetSourcePublication STATIC runtime/assets/AssetSourcePublication.cpp)
add_library(HoroEngine::AssetSourcePublication ALIAS HoroAssetSourcePublication)
set_target_properties(HoroAssetSourcePublication PROPERTIES EXPORT_NAME AssetSourcePublication)
target_compile_features(HoroAssetSourcePublication PUBLIC cxx_std_20)
target_link_libraries(HoroAssetSourcePublication PUBLIC HoroEngine::Foundation HoroEngine::AssetIdentity)
