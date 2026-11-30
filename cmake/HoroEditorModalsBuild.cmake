horo_add_isolated_sources(
    cmake/InputPresentationTargets.cmake
    cmake/InputTargets.cmake
    cmake/EditorWidgetContracts.cmake
    application/project/VersionTargets.cmake
    application/release/VerificationTargets.cmake
    editor/core/workspace/DataBusTargets.cmake
    editor/localization/Targets.cmake
    editor/ServiceErrorsTargets.cmake
    editor/modals/Targets.cmake)
horo_verify_isolated_links(HoroEditorModalHost HoroEditorDataBus HoroEditorLocalization HoroFoundation
    HoroInput HoroInputPresentation HoroEditorGuiLiveApi HoroEditorServiceErrorsInternal nlohmann_json)
horo_verify_isolated_links(HoroEditorBuildReleaseModalSessionInternal HoroReleaseVerification
    HoroProjectVersion HoroFoundation nlohmann_json)
horo_verify_isolated_links(HoroEditorGameplayBehaviorAuthoringInternal HoroFoundation)
add_custom_target(HoroEditorModals DEPENDS HoroEditorModalHost
    HoroEditorBuildReleaseModalSessionInternal HoroEditorGameplayBehaviorAuthoringInternal)
horo_add_isolated_tests(cmake/HoroEditorModalTests.cmake)
