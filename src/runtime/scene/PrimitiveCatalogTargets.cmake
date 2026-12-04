include("${CMAKE_CURRENT_LIST_DIR}/PrimitiveValuesTargets.cmake")

add_library(HoroScenePrimitiveCatalog STATIC runtime/scene/primitive/PrimitiveCatalog.cpp)
add_library(HoroEngine::ScenePrimitiveCatalog ALIAS HoroScenePrimitiveCatalog)
target_compile_features(HoroScenePrimitiveCatalog PUBLIC cxx_std_20)
target_link_libraries(HoroScenePrimitiveCatalog PUBLIC
    HoroEngine::Foundation HoroEngine::SceneColliderShapeContract HoroEngine::ScenePrimitiveValues)
