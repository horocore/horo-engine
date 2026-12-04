include(HoroImGuiDependency)

set(pcg_test_sources)
if(BUILD_TESTING)
    list(APPEND pcg_test_sources
        cmake/SequenceTargets.cmake
        cmake/PlatformFileApiPathTarget.cmake
        platform/code_query/Targets.cmake
        platform/file_storage/Targets.cmake
        editor/core/source_document/Targets.cmake)
endif()

horo_add_isolated_sources(
    cmake/AuthoringCommonTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/EditorWidgetContracts.cmake
    runtime/pcg/CoreTargets.cmake
    editor/core/workspace/CommandContractTargets.cmake
    editor/core/document/InfrastructureTargets.cmake
    editor/core/pcg/DocumentTargets.cmake
    editor/localization/Targets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/screens/workspace/pcg/ModelTargets.cmake
    editor/screens/workspace/pcg/preview/Targets.cmake
    ${pcg_test_sources})

set(pcg_document_dependencies
    HoroEditorPCGDocument HoroPCG HoroFoundation HoroAssetSourcePublication HoroAssetSourceTypes HoroAssetIdentity
    HoroWorkspaceCommandContracts HoroEditorSemanticHistory HoroProjectMutationGuard)
horo_verify_isolated_links(HoroEditorPCGWorkspaceModelInternal ${pcg_document_dependencies})
horo_verify_isolated_links(HoroEditorDocumentRecoveryRecord
    HoroAssetIdentity HoroAssetSourceTypes HoroFoundationCore HoroWorkspaceCommandContracts)
horo_verify_isolated_links(HoroEditorPCGDocumentSessions ${pcg_document_dependencies} HoroEditorDocumentRecovery HoroEditorDocumentRecoveryRecord)
horo_verify_isolated_links(HoroEditorPCGPreviewSandboxInternal HoroPCG HoroFoundation)
horo_verify_isolated_links(HoroEditorPCGPreviewPresentationInternal
    ${pcg_document_dependencies} HoroEditorPCGDocumentSessions HoroEditorDocumentRecovery HoroEditorDocumentRecoveryRecord
    HoroEditorDesignSystem HoroEditorLocalization HoroEditorUiLayout HoroEditorIcons HoroEditorTheme
    HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroInputPresentation HoroUiAccessibilityTypes
    HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)

add_custom_target(HoroEditorPCG DEPENDS HoroEditorPCGWorkspaceModelInternal HoroEditorPCGDocumentSessions
    HoroEditorPCGPreviewSandboxInternal HoroEditorPCGPreviewPresentationInternal)
horo_add_isolated_tests(cmake/HoroPCGTests.cmake)
