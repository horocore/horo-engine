include(HoroSceneSourceProfile)
include(HoroImGuiDependency)

if(BUILD_TESTING)
    include(HoroEditorSettingsSources)
    list(REMOVE_ITEM _horo_editor_settings_sources
        cmake/FoundationJsonTargets.cmake cmake/InputPresentationTargets.cmake editor/localization/Targets.cmake)
endif()

horo_add_isolated_sources(
    ${horo_scene_source_fragments}
    cmake/InputPresentationTargets.cmake
    cmake/EditorWidgetContracts.cmake
    scene/source/PrefabProjectionTargets.cmake
    editor/core/document/RevisionTargets.cmake
    editor/core/document/NavigationEditTargets.cmake
    editor/core/document/ValidationTargets.cmake
    editor/core/prefab/hierarchy/Targets.cmake
    editor/core/workspace/GuiContextTargets.cmake
    editor/localization/Targets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/ui/NumberParsingTargets.cmake
    extensions/SchemaTargets.cmake
    extensions/manifest/EditorFormTargets.cmake
    editor/screens/workspace/panels/inspector/navigation/SessionTargets.cmake
    editor/screens/workspace/panels/inspector/Targets.cmake
    editor/screens/workspace/panels/inspector/contributions/PresentationTargets.cmake
    ${_horo_editor_settings_sources})
horo_verify_isolated_links(HoroEditorInspectorRegistryInternal HoroGameplayAuthoringModel HoroFoundation)
horo_verify_isolated_links(HoroEditorSceneDocumentValidationInternal
    HoroSceneComponentValues HoroSceneColliderShapeContract HoroSceneCameraContract HoroUiSceneContracts
    HoroAudioSceneModel HoroAssetIdentity HoroFoundationCore)
# SceneSourceModel reaches HoroPrefab and its JSON-backed asset catalog.
horo_verify_isolated_links(HoroEditorInspectorEditSessionInternal
    HoroEditorInspectorComponentEditTypesInternal HoroEditorDocumentRevisionInternal HoroEditorSceneDocumentValidationInternal
    HoroSceneSourceModel HoroSceneIdentity HoroSceneAuthoring HoroScenePrimitiveCatalog HoroSceneComponentValues
    HoroSceneColliderShapeContract HoroSceneCameraContract HoroUiSceneContracts HoroAudioSceneModel
    HoroPhysicsModel HoroPhysicsAuthoring HoroNavigationAuthoringModel HoroGameplayAuthoringModel HoroAISceneModel HoroAnimationApi
    HoroPrefab HoroPrefabOverrideModel HoroProjectVersion HoroAssetCatalog HoroAssetIdentity HoroFoundation nlohmann_json)
set(_horo_navigation_inspector_dependencies
    HoroEditorNavigationDocument HoroEditorSceneEditPreparation HoroEditorNavigationEditPreparation
    HoroEditorPrefabHierarchy HoroScenePrefabProjectionModel HoroPrefabComponentProjection
    ${horo_prefab_component_projection_dependencies})
horo_verify_isolated_links(HoroEditorNavigationInspectorSessionInternal ${_horo_navigation_inspector_dependencies})

set(_horo_inspector_widget_dependencies
    HoroEditorGuiContext HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme HoroEditorIcons HoroEditorLocalization
    HoroEditorGuiLiveApi HoroEditorControlMetadataInternal HoroUiAccessibilityTypes HoroInputPresentation HoroThirdPartyImGui
    HoroAssetIdentity HoroFoundation HoroFoundationJsonInternal nlohmann_json)
horo_verify_isolated_links(HoroEditorInspectorComponentViewInternal
    HoroEditorInspectorComponentEditTypesInternal HoroEditorInspectorFieldsInternal HoroEditorInspectorPhysicsFieldsInternal
    HoroSceneComponentValues HoroSceneColliderShapeContract HoroSceneCameraContract HoroUiSceneContracts HoroAudioSceneModel
    HoroPhysicsModel HoroPhysicsAuthoring HoroSceneIdentity ${_horo_inspector_widget_dependencies})
horo_verify_isolated_links(HoroEditorNavigationInspectorPresentationInternal HoroEditorNavigationInspectorSessionInternal
    ${_horo_navigation_inspector_dependencies} ${_horo_inspector_widget_dependencies})
horo_verify_isolated_links(HoroEditorInspectorContributionViewInternal
    HoroEditorExtensionFormResourcesInternal HoroExtensionEditorForms HoroExtensionSchema
    HoroEditorNumberParsingInternal ${_horo_inspector_widget_dependencies})
horo_add_isolated_tests(cmake/HoroEditorInspectorTests.cmake)
