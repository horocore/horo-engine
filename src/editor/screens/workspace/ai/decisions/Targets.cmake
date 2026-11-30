include(editor/screens/workspace/ai/decisions/graph/Targets.cmake)

add_library(HoroEditorDecisionSaveJournalInternal STATIC
    editor/screens/workspace/ai/decisions/DecisionSaveJournal.cpp)
target_compile_features(HoroEditorDecisionSaveJournalInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorDecisionSaveJournalInternal
    PUBLIC HoroEngine::AssetSourcePublication
    PRIVATE HoroEngine::AI HoroEngine::EditorDocumentRecovery HoroEngine::Foundation
        HoroEditorDecisionGraphModelInternal)

add_library(HoroEditorDecisionSubtreeInternal STATIC
    editor/screens/workspace/ai/decisions/panels/DecisionTreeSubtreeCatalog.cpp)
target_compile_features(HoroEditorDecisionSubtreeInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorDecisionSubtreeInternal
    PUBLIC HoroEngine::AI HoroEngine::AssetCore HoroEngine::WorkspaceCommandContracts
    PRIVATE HoroDecisionGraphSourceReader HoroDecisionCookErrors HoroEngine::AssetSourcePublication)

set(_horo_decision_journal_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-decision-save-journal")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/DecisionSaveJournal.h"
    "${_horo_decision_journal_headers}/editor/screens/workspace/ai/decisions/DecisionSaveJournal.h")
target_include_directories(HoroEditorDecisionSaveJournalInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_decision_journal_headers}>")

set(_horo_decision_subtree_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-decision-subtree")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/panels/DecisionTreeSubtreeCatalog.h"
    "${_horo_decision_subtree_headers}/editor/screens/workspace/ai/decisions/panels/DecisionTreeSubtreeCatalog.h")
target_include_directories(HoroEditorDecisionSubtreeInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_decision_subtree_headers}>")
