add_library(HoroPrimitiveMesh STATIC runtime/scene/primitive/PrimitiveMesh.cpp)
add_library(HoroEngine::PrimitiveMesh ALIAS HoroPrimitiveMesh)
target_compile_features(HoroPrimitiveMesh PUBLIC cxx_std_20)
target_link_libraries(HoroPrimitiveMesh PUBLIC HoroEngine::MeshData HoroEngine::ScenePrimitiveCatalog)
