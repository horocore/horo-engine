include(HoroImGuiDependency)

set(_horo_modal_test_sources)
if(BUILD_TESTING)
    list(APPEND _horo_modal_test_sources
        cmake/PlatformFileApiPathTarget.cmake
        platform/code_query/Targets.cmake
        platform/file_storage/Targets.cmake
        runtime/networking/CoreTargets.cmake
        editor/input/Targets.cmake
        editor/settings/Targets.cmake)
endif()

horo_add_isolated_sources(
    cmake/FoundationJsonTargets.cmake
    cmake/AssetIdentityTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    cmake/EditorWidgetContracts.cmake
    application/project/VersionTargets.cmake
    application/release/VerificationTargets.cmake
    editor/core/workspace/CommandContractTargets.cmake
    editor/core/workspace/DataBusTargets.cmake
    editor/core/workspace/PresentationTargets.cmake
    editor/localization/Targets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/ServiceErrorsTargets.cmake
    editor/modals/Targets.cmake
    editor/modals/gameplay_behavior/PresentationTargets.cmake
    editor/screens/workspace/prefab/ReviewContractTargets.cmake
    editor/modals/prefab_review/Targets.cmake
    ${_horo_modal_test_sources})
horo_verify_isolated_links(HoroEditorModalHost HoroEditorDataBus HoroEditorLocalization HoroFoundation
    HoroInput HoroInputPresentation HoroEditorGuiLiveApi HoroEditorServiceErrorsInternal nlohmann_json)
horo_verify_isolated_links(HoroEditorBuildReleaseModalSessionInternal HoroReleaseVerification
    HoroProjectVersion HoroFoundation nlohmann_json)
horo_verify_isolated_links(HoroEditorGameplayBehaviorAuthoringInternal HoroFoundation)
foreach(modal HoroEditorGameplayBehaviorModalInternal HoroEditorPrefabReviewModalInternal)
    horo_verify_isolated_links("${modal}"
        HoroEditorGameplayBehaviorAuthoringInternal HoroEditorPrefabReviewContractsInternal
        HoroEditorModalHost HoroEditorPresentationContracts HoroEditorWorkspacePanelContract
        HoroWorkspaceCommandContracts HoroEditorDesignSystem HoroEditorControlMetadataInternal HoroEditorGuiLiveApi
        HoroEditorServiceErrorsInternal HoroEditorDataBus HoroEditorLocalization HoroAssetIdentity HoroFoundation
        HoroInput HoroInputPresentation HoroUiAccessibilityTypes HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
endforeach()
add_custom_target(HoroEditorModals DEPENDS HoroEditorModalHost
    HoroEditorBuildReleaseModalSessionInternal HoroEditorGameplayBehaviorModalInternal HoroEditorPrefabReviewModalInternal)
horo_add_isolated_tests(cmake/HoroEditorModalTests.cmake)
