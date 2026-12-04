include("${CMAKE_CURRENT_LIST_DIR}/NetworkSettingsTargets.cmake")

add_library(HoroProjectAiSettings STATIC application/project/ProjectAiSettings.cpp)
add_library(HoroEngine::ProjectAiSettings ALIAS HoroProjectAiSettings)
target_compile_features(HoroProjectAiSettings PUBLIC cxx_std_20)
target_link_libraries(HoroProjectAiSettings
    PUBLIC HoroEngine::ProjectCompatibility HoroEngine::AssetIdentity HoroEngine::AI
    PRIVATE nlohmann_json::nlohmann_json)

# Compatibility entry point for consumers that need more than one project policy.
add_library(HoroProjectSettings INTERFACE)
add_library(HoroEngine::ProjectSettings ALIAS HoroProjectSettings)
target_link_libraries(HoroProjectSettings INTERFACE
    HoroEngine::ProjectNetworkSettings HoroEngine::ProjectAiSettings HoroEngine::NavigationProjectSettings)
