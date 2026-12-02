add_library(HoroEditorDecisionGraphModelInternal STATIC
    editor/screens/workspace/ai/decisions/graph/DecisionGraphCanvasModel.cpp
    editor/screens/workspace/ai/decisions/graph/DecisionGraphLayout.cpp)
target_compile_features(HoroEditorDecisionGraphModelInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorDecisionGraphModelInternal
    PUBLIC HoroEngine::AI HoroEngine::AssetIdentity HoroEngine::WorkspaceCommandContracts
    PRIVATE HoroDecisionCookErrors)

set(_horo_decision_graph_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-decision-graph")
foreach(header DecisionGraphDocumentFence.h graph/DecisionGraphCanvasModel.h graph/DecisionGraphLayout.h
        graph/DecisionGraphLayoutFwd.h graph/DecisionGraphLayoutTypes.h
        panels/BehaviorTreeQueryReview.h panels/DecisionStateMachineAuthoring.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/../${header}"
        "${_horo_decision_graph_headers}/editor/screens/workspace/ai/decisions/${header}")
endforeach()
target_include_directories(HoroEditorDecisionGraphModelInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_decision_graph_headers}>")

add_library(HoroEditorDecisionLayoutStorageInternal STATIC
    editor/screens/workspace/ai/decisions/graph/DecisionGraphLayoutStorage.cpp)
target_compile_features(HoroEditorDecisionLayoutStorageInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorDecisionLayoutStorageInternal
    PUBLIC HoroEngine::AI HoroEngine::AssetSourcePublication HoroEngine::WorkspaceCommandContracts
    PRIVATE HoroDecisionCookErrors nlohmann_json::nlohmann_json)

set(_horo_decision_layout_storage_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-decision-layout-storage")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/DecisionGraphLayoutStorage.h"
    "${_horo_decision_layout_storage_headers}/editor/screens/workspace/ai/decisions/graph/DecisionGraphLayoutStorage.h")
target_include_directories(HoroEditorDecisionLayoutStorageInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_decision_layout_storage_headers}>")
