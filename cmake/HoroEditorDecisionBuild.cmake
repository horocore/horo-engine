include(HoroImGuiDependency)
include(DecisionNodeEditorDependency)

set(decision_test_sources)
if(BUILD_TESTING)
    list(APPEND decision_test_sources
        cmake/PlatformFileApiPathTarget.cmake
        platform/code_query/Targets.cmake
        platform/file_storage/Targets.cmake)
endif()

horo_add_isolated_sources(
    cmake/AuthoringCommonTargets.cmake
    cmake/InputPresentationTargets.cmake
    cmake/EditorWidgetContracts.cmake
    runtime/ai/SceneModelTargets.cmake
    runtime/ai/CoreTargets.cmake
    application/ai/DecisionErrorTargets.cmake
    editor/core/workspace/CommandContractTargets.cmake
    editor/core/workspace/GuiContextTargets.cmake
    editor/core/document/InfrastructureTargets.cmake
    editor/localization/Targets.cmake
    editor/widgets/DesignSystemTargets.cmake
    editor/screens/workspace/ai/AuthoringWidgetTargets.cmake
    editor/screens/workspace/ai/blackboard/PresentationTargets.cmake
    editor/screens/workspace/ai/blackboard/UsageReviewTargets.cmake
    editor/screens/workspace/ai/decisions/graph/Targets.cmake
    editor/screens/workspace/ai/decisions/graph/CanvasTargets.cmake
    editor/screens/workspace/ai/decisions/panels/AuthoringViewTargets.cmake
    editor/screens/workspace/ai/decisions/HistoryTargets.cmake
    editor/screens/workspace/ai/decisions/JournalTargets.cmake
    ${decision_test_sources})

set(decision_model_dependencies
    HoroAI HoroAISceneModel HoroFoundation HoroAssetIdentity HoroWorkspaceCommandContracts HoroDecisionCookErrors)
set(ai_authoring_view_dependencies
    HoroEditorAiAuthoringTypesInternal HoroEditorAiAuthoringWidgetsInternal HoroEditorBlackboardSnapshotTypes HoroEditorGuiContext
    HoroEditorNumberParsingInternal
    HoroEditorDesignSystem HoroEditorLocalization HoroEditorUiLayout HoroEditorTheme HoroEditorIcons
    HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroInputPresentation HoroUiAccessibilityTypes
    HoroFoundationJsonInternal HoroThirdPartyImGui nlohmann_json)
horo_verify_isolated_links(HoroEditorDecisionGraphModelInternal ${decision_model_dependencies})
horo_verify_isolated_links(HoroEditorDecisionGraphHistoryInternal
    HoroWorkspaceCommandContracts HoroEditorSemanticHistory HoroDecisionCookErrors
    HoroAssetSourcePublication HoroAssetSourceTypes HoroAssetIdentity HoroFoundation)
horo_verify_isolated_links(HoroEditorDecisionAuthoringViewInternal
    ${decision_model_dependencies} HoroEditorDecisionGraphModelInternal ${ai_authoring_view_dependencies})
horo_verify_isolated_links(HoroEditorBlackboardPresentationInternal
    HoroAI HoroAISceneModel HoroFoundation HoroAssetIdentity HoroWorkspaceCommandContracts ${ai_authoring_view_dependencies})
horo_verify_isolated_links(HoroEditorBlackboardUsageReviewInternal
    HoroEditorBlackboardSnapshotTypes HoroAI HoroAISceneModel HoroFoundation HoroAssetIdentity HoroWorkspaceCommandContracts)
horo_verify_isolated_links(HoroEditorDecisionCanvasInternal
    ${decision_model_dependencies} HoroEditorDecisionGraphModelInternal HoroAssetSourceTypes
    HoroEditorDesignSystem HoroEditorLocalization HoroEditorUiLayout HoroEditorTheme HoroEditorIcons
    HoroEditorControlMetadataInternal HoroEditorGuiLiveApi HoroInputPresentation HoroUiAccessibilityTypes
    HoroFoundationJsonInternal HoroThirdPartyImGui HoroThirdPartyImGuiNodeEditor nlohmann_json)
horo_verify_isolated_links(HoroEditorDecisionLayoutStorageInternal
    ${decision_model_dependencies} HoroAssetSourcePublication HoroAssetSourceTypes nlohmann_json)
horo_verify_isolated_links(HoroEditorDecisionSaveJournalInternal
    ${decision_model_dependencies} HoroEditorDecisionLayoutStorageInternal HoroAssetSourcePublication HoroAssetSourceTypes
    HoroEditorDocumentRecovery HoroEditorDocumentRecoveryRecord HoroProjectMutationGuard nlohmann_json)

add_custom_target(HoroEditorDecision
    DEPENDS HoroEditorDecisionAuthoringViewInternal HoroEditorBlackboardPresentationInternal HoroEditorDecisionGraphHistoryInternal
        HoroEditorDecisionCanvasInternal HoroEditorDecisionSaveJournalInternal HoroEditorBlackboardUsageReviewInternal)
horo_add_isolated_tests(cmake/HoroEditorDecisionTests.cmake)
