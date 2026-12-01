include(HoroSceneSourceProfile)
horo_add_isolated_sources(
    ${horo_scene_source_fragments}
    scene/source/PrefabProjectionTargets.cmake
    editor/core/document/NavigationEditTargets.cmake
    editor/core/document/ValidationTargets.cmake
    editor/core/prefab/hierarchy/Targets.cmake
    editor/screens/workspace/panels/inspector/navigation/SessionTargets.cmake
    editor/screens/workspace/panels/inspector/Targets.cmake)
horo_verify_isolated_links(HoroEditorInspectorRegistryInternal HoroGameplayAuthoringModel HoroFoundation)
horo_verify_isolated_links(HoroEditorSceneDocumentValidationInternal
    HoroSceneComponentValues HoroSceneColliderShapeContract HoroSceneCameraContract HoroUiSceneContracts
    HoroAudioSceneModel HoroAssetIdentity HoroFoundationCore)
horo_verify_isolated_links(HoroEditorNavigationInspectorSessionInternal
    HoroEditorNavigationDocument HoroEditorSceneEditPreparation HoroEditorNavigationEditPreparation
    HoroEditorPrefabHierarchy HoroScenePrefabProjectionModel HoroPrefabComponentProjection
    ${horo_prefab_component_projection_dependencies})
horo_add_isolated_tests(cmake/HoroEditorInspectorTests.cmake)
