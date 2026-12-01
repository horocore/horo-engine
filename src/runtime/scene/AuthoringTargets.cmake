include(runtime/scene/ComponentValueTargets.cmake)

add_library(HoroSceneAuthoring STATIC
        runtime/scene/NavigationSceneComponents.cpp
        runtime/scene/NavigationSceneSources.cpp)
add_library(HoroEngine::SceneAuthoring ALIAS HoroSceneAuthoring)
target_compile_features(HoroSceneAuthoring PUBLIC cxx_std_20)
target_link_libraries(HoroSceneAuthoring PUBLIC HoroEngine::SceneComponentValues
        HoroEngine::Foundation HoroEngine::AssetIdentity HoroEngine::NavigationAuthoringModel HoroEngine::PhysicsModel)
