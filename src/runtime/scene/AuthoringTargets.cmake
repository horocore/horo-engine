include(runtime/ui/SceneContractTargets.cmake)

add_library(HoroScenePrimitiveCatalog STATIC
    runtime/scene/primitive/PrimitiveCatalog.cpp
    runtime/scene/primitive/PrimitiveMeshDescriptor.cpp
    runtime/scene/primitive/PrimitiveMeshErrors.cpp)
add_library(HoroEngine::ScenePrimitiveCatalog ALIAS HoroScenePrimitiveCatalog)
target_compile_features(HoroScenePrimitiveCatalog PUBLIC cxx_std_20)
target_link_libraries(HoroScenePrimitiveCatalog PUBLIC HoroEngine::Foundation)

add_library(HoroSceneAuthoring STATIC
        runtime/scene/NavigationSceneComponents.cpp
        runtime/scene/NavigationSceneSources.cpp)
add_library(HoroEngine::SceneAuthoring ALIAS HoroSceneAuthoring)
target_compile_features(HoroSceneAuthoring PUBLIC cxx_std_20)
target_link_libraries(HoroSceneAuthoring PUBLIC HoroEngine::ScenePrimitiveCatalog HoroEngine::Foundation HoroEngine::AssetIdentity HoroEngine::AudioSceneModel
        HoroEngine::NavigationAuthoringModel HoroEngine::PhysicsModel HoroEngine::UiSceneContracts)
