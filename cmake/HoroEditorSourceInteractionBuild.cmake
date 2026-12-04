set(source_review_test_sources)
if(BUILD_TESTING)
    list(APPEND source_review_test_sources
        cmake/PlatformFileApiPathTarget.cmake
        platform/code_query/Targets.cmake
        platform/file_storage/Targets.cmake)
endif()

horo_add_isolated_sources(
    cmake/AuthoringCommonTargets.cmake
    cmake/SequenceTargets.cmake
    editor/core/workspace/CommandContractTargets.cmake
    editor/core/workspace/LayoutTargets.cmake
    editor/core/document/InfrastructureTargets.cmake
    editor/core/source_document/Targets.cmake
    editor/core/proposals/Targets.cmake
    editor/language/ResultTargets.cmake
    editor/source_editor/LexingTargets.cmake
    editor/source_editor/ReviewTargets.cmake
    editor/screens/workspace/source/SourceTabProjectionTargets.cmake
    ${source_review_test_sources})

set(source_interaction_dependencies
    HoroEditorSourceInteraction HoroEditorSourceSnapshots HoroWorkspaceCommandContracts HoroFoundation)
horo_verify_isolated_links(HoroEditorSourceLexingInternal ${source_interaction_dependencies})
horo_verify_isolated_links(HoroEditorLanguageResultInternal ${source_interaction_dependencies})
horo_verify_isolated_links(HoroEditorSourceReviewInternal ${source_interaction_dependencies}
    HoroEditorChangeProposals HoroEditorSourceDocuments HoroEditorWorkspaceLayout HoroEditorWorkspaceLayoutModel HoroProjectMutationGuard
    HoroEditorSequenceTimelineModel HoroCinematicSequenceAsset HoroAssetSourcePublication HoroAssetSourceTypes
    HoroAssetIdentity nlohmann_json)
horo_verify_isolated_links(HoroEditorSourceWorkspaceProjectionInternal ${source_interaction_dependencies}
    HoroEditorSourceDocuments HoroEditorWorkspaceLayout HoroEditorWorkspaceLayoutModel
    HoroEditorSequenceTimelineModel HoroCinematicSequenceAsset HoroAssetIdentity nlohmann_json)

add_custom_target(HoroEditorSourceInteractionTools
    DEPENDS HoroEditorSourceLexingInternal HoroEditorLanguageResultInternal HoroEditorSourceReviewInternal
        HoroEditorSourceWorkspaceProjectionInternal)
horo_add_isolated_tests(cmake/HoroSourceInteractionTests.cmake)
