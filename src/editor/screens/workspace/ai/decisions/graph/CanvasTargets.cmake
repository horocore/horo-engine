add_library(HoroEditorDecisionCanvasInternal STATIC
    editor/screens/workspace/ai/decisions/graph/DecisionGraphCanvas.cpp)
target_compile_features(HoroEditorDecisionCanvasInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorDecisionCanvasInternal
    PUBLIC HoroEditorDecisionGraphModelInternal HoroEngine::AssetSourceTypes
    PRIVATE HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization HoroThirdParty::ImGuiNodeEditor)

set(_horo_decision_canvas_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-decision-canvas")
foreach(header IN ITEMS DecisionGraphDocument.h graph/DecisionGraphCanvas.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/../${header}"
        "${_horo_decision_canvas_headers}/editor/screens/workspace/ai/decisions/${header}")
endforeach()
target_include_directories(HoroEditorDecisionCanvasInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_decision_canvas_headers}>")
