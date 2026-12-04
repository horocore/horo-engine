include_guard(DIRECTORY)

add_library(HoroAnimationSceneModel STATIC
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationComponents.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationIdentity.cpp)
add_library(HoroEngine::AnimationSceneModel ALIAS HoroAnimationSceneModel)
set_target_properties(HoroAnimationSceneModel PROPERTIES EXPORT_NAME AnimationSceneModel)
target_compile_features(HoroAnimationSceneModel PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationSceneModel PUBLIC HoroEngine::Foundation HoroEngine::AssetIdentity)
horo_verify_isolated_links(HoroAnimationSceneModel HoroFoundation HoroAssetIdentity)
