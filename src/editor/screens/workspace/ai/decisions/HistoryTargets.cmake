add_library(HoroEditorDecisionGraphHistoryInternal STATIC
    editor/screens/workspace/ai/decisions/DecisionGraphDocumentHistory.cpp)
target_compile_features(HoroEditorDecisionGraphHistoryInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorDecisionGraphHistoryInternal
    PUBLIC HoroEngine::WorkspaceCommandContracts HoroEngine::EditorSemanticHistory
    PRIVATE HoroDecisionCookErrors HoroEngine::AssetSourcePublication)

set(_horo_decision_history_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-decision-history")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/DecisionGraphDocumentHistory.h"
    "${_horo_decision_history_headers}/editor/screens/workspace/ai/decisions/DecisionGraphDocumentHistory.h")
target_include_directories(HoroEditorDecisionGraphHistoryInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_decision_history_headers}>")
