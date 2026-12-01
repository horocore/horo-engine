add_library(HoroEditorDecisionSaveJournalInternal STATIC
    editor/screens/workspace/ai/decisions/DecisionSaveJournal.cpp)
target_compile_features(HoroEditorDecisionSaveJournalInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorDecisionSaveJournalInternal
    PUBLIC HoroEngine::AssetSourcePublication
    PRIVATE HoroEngine::AI HoroEngine::EditorDocumentRecovery HoroEngine::Foundation
        HoroEditorDecisionLayoutStorageInternal)

set(_horo_decision_journal_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-decision-save-journal")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/DecisionSaveJournal.h"
    "${_horo_decision_journal_headers}/editor/screens/workspace/ai/decisions/DecisionSaveJournal.h")
target_include_directories(HoroEditorDecisionSaveJournalInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_decision_journal_headers}>")
