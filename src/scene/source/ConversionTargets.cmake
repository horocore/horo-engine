add_library(HoroPrefabSceneExpansion STATIC runtime/prefab/PrefabSceneExpansion.cpp)
add_library(HoroEngine::PrefabSceneExpansion ALIAS HoroPrefabSceneExpansion)
target_compile_features(HoroPrefabSceneExpansion PUBLIC cxx_std_20)
target_link_libraries(HoroPrefabSceneExpansion PUBLIC HoroEngine::PrefabAuthoring HoroEngine::RuntimeSceneDefinition)

# Shared headless conversion owner. Editor is a downstream snapshot adapter, not a cook dependency.
add_library(HoroSceneRuntimeConversion STATIC
        scene/source/ScenePrefabCachedConversion.cpp
        scene/source/SceneRuntimeConversion.cpp
        scene/source/ScenePrefabExpansionOwner.cpp)
add_library(HoroEngine::SceneRuntimeConversion ALIAS HoroSceneRuntimeConversion)
target_compile_features(HoroSceneRuntimeConversion PUBLIC cxx_std_20)
target_link_libraries(HoroSceneRuntimeConversion
        PUBLIC HoroEngine::ScenePrefabProjection HoroEngine::PrefabComponentProjection HoroEngine::PrefabSceneExpansion
                HoroEngine::RuntimeSceneDefinition HoroEngine::SceneTriggerBinding
        PRIVATE HoroScenePrefabProjectionInternal HoroSceneSourceCodecInternal nlohmann_json::nlohmann_json
)

add_library(HoroSceneCook STATIC scene/cook/CookedSceneDefinition.cpp)
add_library(HoroEngine::SceneCook ALIAS HoroSceneCook)
target_compile_features(HoroSceneCook PUBLIC cxx_std_20)
target_include_directories(HoroSceneCook PRIVATE ${PROJECT_SOURCE_DIR}/src/foundation/json)
target_link_libraries(HoroSceneCook PUBLIC HoroEngine::RuntimeSceneDefinition
        PRIVATE HoroSceneSourceCodecInternal nlohmann_json::nlohmann_json)
