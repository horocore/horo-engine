include(HoroImGuiDependency)
include(SourceEditorWidgetDependency)
include(HoroEditorSettingsSources)

horo_add_isolated_sources(
    ${_horo_editor_settings_sources}
    cmake/AssetIdentityTargets.cmake
    cmake/SequenceTargets.cmake
    cmake/EditorWidgetContracts.cmake
    editor/core/workspace/CommandContractTargets.cmake
    editor/core/workspace/PresentationTargets.cmake
    editor/core/workspace/LayoutTargets.cmake
    editor/core/source_document/Targets.cmake
    editor/core/proposals/Targets.cmake
    editor/language/ResultTargets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/source_editor/LexingTargets.cmake
    editor/source_editor/PresentationTargets.cmake
    editor/source_editor/WidgetTargets.cmake
    editor/screens/workspace/source/PresentationTargets.cmake)

set(source_widget_dependencies
    HoroEditorSourcePresentationInternal HoroEditorSourceLexingInternal HoroEditorLanguageResultInternal
    HoroEditorSourceDocuments HoroEditorSourceSnapshots HoroEditorChangeProposals HoroEditorSequenceTimelineModel HoroCinematicSequenceAsset
    HoroEditorSourceInteraction
    HoroWorkspaceCommandContracts HoroEditorWorkspaceLayout HoroEditorWorkspaceLayoutModel HoroEditorPresentationContracts
    HoroEditorWorkspacePanelContract HoroEditorGuiContext HoroAssetIdentity HoroEditorDataBus
    HoroEditorDesignSystem HoroEditorUiLayout HoroEditorTheme HoroEditorIcons
    HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroUiAccessibilityTypes
    HoroEditorSettings HoroEditorSettingsStore HoroEditorLocalization HoroEditorInputActionsInternal
    HoroEditorServiceErrorsInternal HoroInput HoroInputPresentation HoroNetworkPreviewPreferences
    HoroPlatformFileStorage HoroPlatformErrors HoroPlatformProjectReadFiles HoroProjectReadFilesApi
    HoroRootedFileNativeInternal HoroRootedStorageNativeInternal HoroRootedProjectOwnersInternal
    HoroFoundation HoroFoundationJsonInternal HoroThirdPartyImGui HoroThirdPartyZep Threads::Threads nlohmann_json)
horo_verify_isolated_links(HoroEditorSourceWidgetInternal ${source_widget_dependencies})
horo_verify_isolated_links(HoroEditorSourceDocumentViewInternal HoroEditorSourceWidgetInternal ${source_widget_dependencies})
horo_add_isolated_tests(cmake/HoroEditorSourceWidgetTests.cmake)
