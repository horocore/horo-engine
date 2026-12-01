include(HoroEditorSceneDocumentBoundary)

set(prefab_hierarchy_test_sources)
if(BUILD_TESTING)
    list(APPEND prefab_hierarchy_test_sources
        editor/core/workspace/ContractTargets.cmake
        editor/core/document/Targets.cmake)
endif()

horo_add_isolated_sources(
    cmake/AuthoringCommonTargets.cmake
    cmake/SceneAuthoringTargets.cmake
    scene/source/PrefabProjectionTargets.cmake
    editor/core/prefab/hierarchy/Targets.cmake
    ${prefab_hierarchy_test_sources})
horo_verify_editor_scene_document_boundary(HoroEditorPrefabHierarchy HoroScenePrefabProjection HoroSceneSource)
if(BUILD_TESTING)
    horo_verify_editor_scene_document_boundary(HoroEditorSceneDocument)
endif()
horo_add_isolated_tests(cmake/HoroEditorPrefabHierarchyTests.cmake)
