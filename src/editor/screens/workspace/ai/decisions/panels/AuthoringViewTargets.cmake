add_library(HoroEditorDecisionAuthoringViewInternal STATIC
    editor/screens/workspace/ai/decisions/panels/BehaviorTreeAuthoringView.cpp
    editor/screens/workspace/ai/decisions/panels/DecisionTaskPropertyEditor.cpp)
target_compile_features(HoroEditorDecisionAuthoringViewInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorDecisionAuthoringViewInternal
    PUBLIC HoroEditorDecisionGraphModelInternal HoroEditorAiAuthoringTypesInternal
    PRIVATE HoroEditorAiAuthoringWidgetsInternal HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization)

set(_horo_decision_authoring_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-decision-authoring")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/DecisionGraphAuthoringView.h"
    "${_horo_decision_authoring_headers}/editor/screens/workspace/ai/decisions/panels/DecisionGraphAuthoringView.h")
target_include_directories(HoroEditorDecisionAuthoringViewInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_decision_authoring_headers}>")
