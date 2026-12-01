add_library(HoroEditorChangeProposals STATIC
    editor/core/proposals/ProposedChangeSet.cpp
    editor/core/proposals/ProposedChangeSetCodec.cpp
    editor/core/proposals/ProposedUnifiedPatch.cpp
    editor/core/proposals/WorkspaceEditPlan.cpp
    editor/core/proposals/ReviewDecisions.cpp)
add_library(HoroEngine::EditorChangeProposals ALIAS HoroEditorChangeProposals)
target_compile_features(HoroEditorChangeProposals PUBLIC cxx_std_20)
target_link_libraries(HoroEditorChangeProposals PUBLIC HoroEngine::EditorSourceDocuments
    PRIVATE nlohmann_json::nlohmann_json)
