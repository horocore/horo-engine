set(decision_test_sources)
if(BUILD_TESTING)
    list(APPEND decision_test_sources
        cmake/PlatformFileApiPathTarget.cmake
        platform/code_query/Targets.cmake
        platform/file_storage/Targets.cmake)
endif()

horo_add_isolated_sources(
    cmake/AuthoringCommonTargets.cmake
    runtime/ai/SceneModelTargets.cmake
    runtime/ai/CoreTargets.cmake
    application/ai/DecisionErrorTargets.cmake
    editor/core/workspace/CommandContractTargets.cmake
    editor/core/document/InfrastructureTargets.cmake
    editor/screens/workspace/ai/decisions/graph/Targets.cmake
    editor/screens/workspace/ai/decisions/JournalTargets.cmake
    ${decision_test_sources})

set(decision_model_dependencies
    HoroAI HoroAISceneModel HoroFoundation HoroAssetIdentity HoroWorkspaceCommandContracts HoroDecisionCookErrors)
horo_verify_isolated_links(HoroEditorDecisionGraphModelInternal ${decision_model_dependencies})
horo_verify_isolated_links(HoroEditorDecisionLayoutStorageInternal
    ${decision_model_dependencies} HoroAssetSourcePublication HoroAssetSourceTypes nlohmann_json)
horo_verify_isolated_links(HoroEditorDecisionSaveJournalInternal
    ${decision_model_dependencies} HoroEditorDecisionLayoutStorageInternal HoroAssetSourcePublication HoroAssetSourceTypes
    HoroEditorDocumentRecovery HoroEditorDocumentRecoveryRecord HoroProjectMutationGuard nlohmann_json)

add_custom_target(HoroEditorDecision
    DEPENDS HoroEditorDecisionGraphModelInternal HoroEditorDecisionSaveJournalInternal)
horo_add_isolated_tests(cmake/HoroEditorDecisionTests.cmake)
