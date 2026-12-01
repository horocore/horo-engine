add_library(HoroScenePrimitiveCatalog STATIC
    runtime/scene/primitive/PrimitiveCatalog.cpp
    runtime/scene/primitive/PrimitiveMeshDescriptor.cpp
    runtime/scene/primitive/PrimitiveMeshErrors.cpp)
add_library(HoroEngine::ScenePrimitiveCatalog ALIAS HoroScenePrimitiveCatalog)
target_compile_features(HoroScenePrimitiveCatalog PUBLIC cxx_std_20)
target_link_libraries(HoroScenePrimitiveCatalog PUBLIC HoroEngine::Foundation HoroEngine::SceneColliderShapeContract)
