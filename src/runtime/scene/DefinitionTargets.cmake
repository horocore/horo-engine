include("${CMAKE_CURRENT_LIST_DIR}/TriggerBindingTargets.cmake")

add_library(HoroRuntimeSceneErrorsInternal INTERFACE)
set(scene_error_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/runtime-scene-errors")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/RuntimeSceneErrors.h" "${scene_error_headers}/RuntimeSceneErrors.h")
target_include_directories(HoroRuntimeSceneErrorsInternal INTERFACE "${scene_error_headers}")

add_library(HoroRuntimeSceneDefinition STATIC
        runtime/scene/BuiltinSceneComponents.cpp
        runtime/scene/RuntimeSceneDefinition.cpp
        runtime/scene/RuntimeSceneErrors.cpp)
add_library(HoroEngine::RuntimeSceneDefinition ALIAS HoroRuntimeSceneDefinition)
target_compile_features(HoroRuntimeSceneDefinition PUBLIC cxx_std_20)
target_link_libraries(HoroRuntimeSceneDefinition
        PUBLIC HoroEngine::Foundation HoroEngine::AnimationSceneModel HoroEngine::AssetCatalog
                HoroEngine::AISceneModel HoroEngine::GameplayAuthoringModel HoroEngine::PhysicsModel
                HoroEngine::SceneAuthoring HoroEngine::SceneIdentity HoroEngine::SceneTriggerBinding HoroEngine::ScenePrimitiveValues
        PRIVATE HoroEngine::AudioSceneModel HoroRuntimeSceneErrorsInternal)
