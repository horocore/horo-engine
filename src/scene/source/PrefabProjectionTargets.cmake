add_library(HoroScenePrefabProjection STATIC
    scene/source/ScenePrefabProjection.cpp
    scene/source/ScenePrefabValueProjection.cpp)
add_library(HoroEngine::ScenePrefabProjection ALIAS HoroScenePrefabProjection)
set_target_properties(HoroScenePrefabProjection PROPERTIES EXPORT_NAME ScenePrefabProjection)
target_compile_features(HoroScenePrefabProjection PUBLIC cxx_std_20)
target_link_libraries(HoroScenePrefabProjection PUBLIC HoroEngine::SceneSource HoroEngine::PrefabAuthoring)

add_library(HoroScenePrefabProjectionInternal INTERFACE)
set(_horo_prefab_projection_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/scene-prefab-projection")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/ScenePrefabProjectionContext.h"
    "${_horo_prefab_projection_headers}/ScenePrefabProjectionContext.h")
target_include_directories(HoroScenePrefabProjectionInternal INTERFACE "${_horo_prefab_projection_headers}")
