set(horo_scene_source_fragments
    cmake/AuthoringCommonTargets.cmake
    cmake/SceneAuthoringTargets.cmake
    runtime/scene/DefinitionTargets.cmake
    scene/source/PrefabComponentProjectionTargets.cmake)
set(horo_scene_source_dependencies
    HoroSceneSourceModel HoroSceneIdentity HoroSceneAuthoring HoroSceneComponentValues HoroSceneCameraContract
    HoroSceneColliderShapeContract HoroScenePrimitiveCatalog
    HoroPrefab HoroPrefabAuthoring HoroPrefabOverrideModel HoroPrefabOverrides HoroPrefabOverrideInternal
    HoroProjectVersion HoroGameplayAuthoringModel HoroAnimationApi HoroAISceneModel
    HoroNavigationAuthoringModel HoroPhysicsModel HoroPhysicsAuthoring HoroAudioSceneModel HoroUiSceneContracts
    HoroAssetCatalog HoroAssetIdentity HoroFoundation HoroFoundationJsonInternal HoroJsonEncodingInternal nlohmann_json)
set(horo_prefab_component_projection_dependencies
    HoroSceneSource HoroSceneSourceCodecInternal HoroRuntimeSceneDefinition HoroRuntimeSceneErrorsInternal
    HoroSceneTriggerBinding ${horo_scene_source_dependencies})
