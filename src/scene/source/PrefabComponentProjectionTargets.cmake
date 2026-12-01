add_library(HoroPrefabComponentProjection STATIC scene/source/PrefabComponentProjection.cpp)
add_library(HoroEngine::PrefabComponentProjection ALIAS HoroPrefabComponentProjection)
target_compile_features(HoroPrefabComponentProjection PUBLIC cxx_std_20)
target_link_libraries(HoroPrefabComponentProjection
        PUBLIC HoroEngine::Foundation HoroEngine::PrefabAuthoring HoroEngine::RuntimeSceneDefinition HoroEngine::SceneSourceModel
        PRIVATE HoroFoundationJsonInternal HoroSceneSourceCodecInternal nlohmann_json::nlohmann_json)
