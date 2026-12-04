include(HoroImGuiDependency)

set(_horo_world_composition_sources
    cmake/FoundationJsonTargets.cmake
    cmake/AssetIdentityTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    cmake/EditorWidgetContracts.cmake
    runtime/scene/CameraContractTargets.cmake
    runtime/world_streaming/PartitionModelTargets.cmake
    editor/document/WorldDocumentTypesTargets.cmake
    editor/document/WorldCompositionBrowserTargets.cmake
    editor/document/WorldSourceGeometryTargets.cmake
    editor/core/project_model/ViewportCameraTargets.cmake
    editor/renderer/ViewportProjectionTargets.cmake
    editor/core/workspace/DataBusTargets.cmake
    editor/core/workspace/GuiContextTargets.cmake
    editor/localization/Targets.cmake
    editor/ServiceErrorsTargets.cmake
    editor/modals/HostTargets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/widgets/TableTargets.cmake
    editor/screens/workspace/world/PresentationTargets.cmake
    editor/screens/workspace/panels/viewport/sources/Targets.cmake
    editor/screens/workspace/panels/world_composition/Targets.cmake)

if(BUILD_TESTING)
    include(HoroEditorSettingsSources)
    list(APPEND _horo_world_composition_sources ${_horo_editor_settings_sources})
    list(REMOVE_DUPLICATES _horo_world_composition_sources)
endif()

horo_add_isolated_sources(${_horo_world_composition_sources})
horo_verify_isolated_links(HoroEditorWorldSourceGeometry HoroEditorWorldDocumentTypes HoroWorldPartitionModel
    HoroFoundationCore HoroAssetIdentity)
horo_verify_isolated_links(HoroEditorWorldSourceViewportInternal
    HoroEditorWorldSourceGeometry HoroEditorWorldDocumentTypes HoroWorldPartitionModel HoroAssetIdentity
    HoroEditorViewportCameraInternal HoroSceneCameraContract HoroEditorViewportProjectionInternal
    HoroEditorGuiContext HoroEditorDesignSystem HoroEditorLocalization HoroEditorTheme HoroEditorGuiLiveApi
    HoroEditorUiLayout HoroEditorIcons HoroEditorControlMetadataInternal HoroFoundation HoroInputPresentation
    HoroFoundationJsonInternal HoroUiAccessibilityTypes HoroThirdPartyImGui nlohmann_json)
horo_add_isolated_tests(cmake/HoroEditorWorldCompositionTests.cmake)
