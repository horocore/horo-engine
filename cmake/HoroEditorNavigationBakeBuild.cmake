include(HoroImGuiDependency)

set(navigation_bake_view_sources
    cmake/FoundationJsonTargets.cmake
    cmake/AssetIdentityTargets.cmake
    cmake/AssetCookResultTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    cmake/EditorWidgetContracts.cmake
    runtime/navigation/ApiTargets.cmake
    application/navigation/BakeContractsTargets.cmake
    editor/core/workspace/CommandContractTargets.cmake
    editor/core/workspace/DataBusTargets.cmake
    editor/core/workspace/PresentationTargets.cmake
    editor/localization/Targets.cmake
    editor/ServiceErrorsTargets.cmake
    editor/modals/HostTargets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/navigation/BakeTargets.cmake
    editor/navigation/PresentationTargets.cmake)
if(BUILD_TESTING)
    include(HoroEditorSettingsSources)
    list(APPEND navigation_bake_view_sources ${_horo_editor_settings_sources})
    list(REMOVE_DUPLICATES navigation_bake_view_sources)
endif()

horo_add_isolated_sources(${navigation_bake_view_sources})
horo_verify_isolated_links(HoroEditorNavigationBakePresentationInternal
    HoroEditorWorkspacePanelContract HoroEditorNavigationBakeWorkspace HoroEditorModalHost HoroEditorGuiContext
    HoroEditorPresentationContracts HoroEditorDesignSystem HoroEditorLocalization HoroWorkspaceCommandContracts
    HoroAssetIdentity HoroAssetCookResultTypes HoroNavigationBakeContracts HoroNavigationApi HoroNavigationAuthoringModel HoroNavigationSceneModel
    HoroEditorDataBus HoroEditorServiceErrorsInternal HoroInput HoroFoundation HoroEditorTheme HoroEditorIcons
    HoroEditorUiLayout HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroInputPresentation HoroUiAccessibilityTypes
    HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
horo_add_isolated_tests(cmake/HoroEditorNavigationBakeRenderTests.cmake)
