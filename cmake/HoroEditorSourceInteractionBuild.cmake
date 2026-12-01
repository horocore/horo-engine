horo_add_isolated_sources(
    editor/core/workspace/CommandContractTargets.cmake
    editor/core/source_document/SnapshotTargets.cmake
    editor/core/source_document/InteractionTargets.cmake
    editor/language/ResultTargets.cmake
    editor/source_editor/LexingTargets.cmake)

set(source_interaction_dependencies
    HoroEditorSourceInteraction HoroEditorSourceSnapshots HoroWorkspaceCommandContracts HoroFoundation)
horo_verify_isolated_links(HoroEditorSourceLexingInternal ${source_interaction_dependencies})
horo_verify_isolated_links(HoroEditorLanguageResultInternal ${source_interaction_dependencies})

add_custom_target(HoroEditorSourceInteractionTools
    DEPENDS HoroEditorSourceLexingInternal HoroEditorLanguageResultInternal)
horo_add_isolated_tests(cmake/HoroSourceInteractionTests.cmake)
