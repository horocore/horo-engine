include(HoroImGuiDependency)
include(HoroMinizDependency)
include(HoroUtf8procDependency)
horo_add_miniz_dependency()

set(package_view_sources
    cmake/FoundationJsonTargets.cmake
    cmake/AssetIdentityTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    cmake/EditorWidgetContracts.cmake
    security/EnvelopeTargets.cmake
    extensions/SchemaTargets.cmake
    packages/MetadataTargets.cmake
    packages/verification/PublisherEvidenceTargets.cmake
    packages/lifecycle/ActivationTypesTargets.cmake
    application/packages/OperationContractsTargets.cmake
    editor/core/workspace/DataBusTargets.cmake
    editor/core/workspace/GuiContextTargets.cmake
    editor/localization/Targets.cmake
    editor/ServiceErrorsTargets.cmake
    editor/modals/HostTargets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/modals/packages/Targets.cmake
    editor/modals/packages/PresentationTargets.cmake)
if(BUILD_TESTING)
    include(HoroEditorSettingsSources)
    list(APPEND package_view_sources ${_horo_editor_settings_sources})
    list(REMOVE_DUPLICATES package_view_sources)
endif()

horo_add_isolated_sources(${package_view_sources})
horo_verify_isolated_links(HoroEditorPackageModalInternal
    HoroEditorGuiContext HoroEditorModalHost HoroEditorPackageAdapters HoroEditorDesignSystem HoroEditorLocalization
    HoroPackageOperationContracts HoroPackageActivationTypes HoroPackagePublisherEvidence HoroPackages HoroPackageResolution HoroSecurityEnvelope
    HoroExtensionSchema HoroEditorDataBus HoroEditorServiceErrorsInternal HoroInput HoroInputPresentation HoroFoundation
    HoroEditorTheme HoroEditorIcons HoroEditorUiLayout HoroEditorControlMetadataInternal HoroEditorGuiLiveApi
    HoroUiAccessibilityTypes HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json utf8proc miniz)
horo_add_isolated_tests(cmake/HoroEditorPackageModalTests.cmake)
