add_library(HoroEditorDecisionGraphModelInternal STATIC
    editor/screens/workspace/ai/decisions/graph/DecisionGraphCanvasModel.cpp
    editor/screens/workspace/ai/decisions/graph/DecisionGraphLayout.cpp)
target_compile_features(HoroEditorDecisionGraphModelInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorDecisionGraphModelInternal
    PUBLIC HoroEngine::AI HoroEngine::AssetSourcePublication HoroEngine::WorkspaceCommandContracts
    PRIVATE HoroDecisionCookErrors nlohmann_json::nlohmann_json)

set(_horo_decision_graph_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-decision-graph")
foreach(header graph/DecisionGraphCanvasModel.h graph/DecisionGraphLayout.h panels/DecisionStateMachineAuthoring.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/../${header}"
        "${_horo_decision_graph_headers}/editor/screens/workspace/ai/decisions/${header}")
endforeach()
target_include_directories(HoroEditorDecisionGraphModelInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_decision_graph_headers}>")
