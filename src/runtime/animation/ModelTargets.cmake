add_library(HoroAnimationApi STATIC
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationActionValidation.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationActionBinding.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationBlendTreeValidation.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationBlendTreeBinding.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationGraphStateValidation.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationGraphStateBinding.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationGraph.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationGraphAdmission.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationGraphBinding.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationGraphNodeValidation.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationCompression.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationClip.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationClipEventValidation.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationClipDiagnostics.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationComponents.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationErrors.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/AnimationIdentity.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/PoseStorage.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/SkeletonAsset.cpp
        ${CMAKE_CURRENT_LIST_DIR}/api/SkeletalMeshSkinning.cpp
)
add_library(HoroEngine::AnimationApi ALIAS HoroAnimationApi)
set_target_properties(HoroAnimationApi PROPERTIES EXPORT_NAME AnimationApi)
target_compile_features(HoroAnimationApi PUBLIC cxx_std_20)
target_link_libraries(HoroAnimationApi PUBLIC HoroEngine::Foundation HoroEngine::AssetIdentity)
