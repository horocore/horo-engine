add_library(HoroPCGSceneAdapter STATIC runtime/pcg/scene/SceneOutputAdapter.cpp)
add_library(HoroEngine::PCGSceneAdapter ALIAS HoroPCGSceneAdapter)
target_compile_features(HoroPCGSceneAdapter PUBLIC cxx_std_20)
target_link_libraries(HoroPCGSceneAdapter
        PUBLIC HoroEngine::PCG HoroEngine::SceneSource
        PRIVATE nlohmann_json::nlohmann_json
)
