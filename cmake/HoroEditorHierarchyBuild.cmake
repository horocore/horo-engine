include(HoroEditorSceneDocumentBoundary)
include(HoroImGuiDependency)

if(BUILD_TESTING)
    include(HoroEditorSettingsSources)
    list(REMOVE_ITEM _horo_editor_settings_sources
        cmake/FoundationJsonTargets.cmake cmake/InputPresentationTargets.cmake cmake/InputTargets.cmake editor/localization/Targets.cmake)
endif()

horo_add_isolated_sources(
    cmake/AuthoringCommonTargets.cmake
    cmake/SceneAuthoringTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    cmake/EditorWidgetContracts.cmake
    scene/source/PrefabProjectionTargets.cmake
    editor/core/document/RevisionTargets.cmake
    editor/core/document/ValidationTargets.cmake
    editor/core/prefab/hierarchy/Targets.cmake
    editor/core/project_model/SceneObjectPresentationTargets.cmake
    editor/hierarchy/Targets.cmake
    editor/screens/workspace/panels/hierarchy/ProjectionTargets.cmake
    editor/core/workspace/GuiContextTargets.cmake
    editor/localization/Targets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/menu/ModelTargets.cmake
    editor/screens/workspace/assets/DropPolicyTargets.cmake
    editor/screens/workspace/panels/hierarchy/PresentationTargets.cmake
    ${_horo_editor_settings_sources})
horo_verify_editor_scene_document_boundary(HoroEditorHierarchyProjectionInternal
    HoroEditorSceneDocument HoroScenePrefabProjection HoroSceneSource)
horo_add_isolated_tests(cmake/HoroEditorHierarchyProjectionTests.cmake)
