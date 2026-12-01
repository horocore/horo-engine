add_library(HoroSceneTriggerBinding INTERFACE)
add_library(HoroEngine::SceneTriggerBinding ALIAS HoroSceneTriggerBinding)
target_compile_features(HoroSceneTriggerBinding INTERFACE cxx_std_20)
target_link_libraries(HoroSceneTriggerBinding INTERFACE HoroEngine::AssetCatalog HoroEngine::Foundation HoroEngine::PhysicsModel)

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
        PUBLIC HoroEngine::Foundation HoroEngine::AnimationApi HoroEngine::AssetCatalog
                HoroEngine::AISceneModel HoroEngine::GameplayAuthoringModel HoroEngine::PhysicsModel
                HoroEngine::SceneAuthoring HoroEngine::SceneIdentity HoroEngine::SceneTriggerBinding HoroEngine::ScenePrimitiveCatalog
        PRIVATE HoroEngine::AudioSceneModel HoroRuntimeSceneErrorsInternal)
