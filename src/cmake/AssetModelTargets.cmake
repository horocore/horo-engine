# Scene identity, asset catalog, and codec includes used by authoring.

include(cmake/SceneIdentityTargets.cmake)
include(cmake/AssetCatalogTargets.cmake)

# Narrow non-installed wire helper: neither a repository-wide include root nor a public API.
add_library(HoroJsonEncodingInternal INTERFACE)
target_include_directories(HoroJsonEncodingInternal INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/foundation/json>)
target_link_libraries(HoroJsonEncodingInternal INTERFACE nlohmann_json::nlohmann_json)
