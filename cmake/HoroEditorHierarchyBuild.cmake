include(HoroEditorSceneDocumentBoundary)

horo_add_isolated_sources(
    cmake/AuthoringCommonTargets.cmake
    cmake/SceneAuthoringTargets.cmake
    scene/source/PrefabProjectionTargets.cmake
    editor/core/document/RevisionTargets.cmake
    editor/core/prefab/hierarchy/Targets.cmake
    editor/hierarchy/Targets.cmake
    editor/screens/workspace/panels/hierarchy/ProjectionTargets.cmake)
horo_verify_editor_scene_document_boundary(HoroEditorHierarchyProjectionInternal
    HoroEditorSceneDocument HoroScenePrefabProjection HoroSceneSource)
horo_add_isolated_tests(cmake/HoroEditorHierarchyProjectionTests.cmake)
