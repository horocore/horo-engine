include(runtime/ui/SceneContractTargets.cmake)
include(runtime/scene/CameraContractTargets.cmake)
include(runtime/scene/ColliderShapeContractTargets.cmake)

add_library(HoroSceneComponentValues INTERFACE)
add_library(HoroEngine::SceneComponentValues ALIAS HoroSceneComponentValues)
set_target_properties(HoroSceneComponentValues PROPERTIES EXPORT_NAME SceneComponentValues)
target_compile_features(HoroSceneComponentValues INTERFACE cxx_std_20)
target_link_libraries(HoroSceneComponentValues INTERFACE
    HoroEngine::FoundationCore HoroEngine::SceneColliderShapeContract HoroEngine::SceneCameraContract
    HoroEngine::AudioSceneModel HoroEngine::UiSceneContracts)
