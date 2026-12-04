include(editor/ai/BlackboardSnapshotTargets.cmake)
include(editor/ui/NumberParsingTargets.cmake)

set(_horo_authoring_path editor/screens/workspace/ai)

add_library(HoroEditorAiAuthoringTypesInternal INTERFACE)
target_link_libraries(HoroEditorAiAuthoringTypesInternal INTERFACE HoroEditorBlackboardSnapshotTypes)
set(_horo_ai_type_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-ai-authoring-types")
foreach(header IN ITEMS blackboard/BlackboardWorkspaceDocument.h decisions/panels/DecisionTaskPaletteTypes.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}" "${_horo_ai_type_headers}/${_horo_authoring_path}/${header}")
endforeach()
target_include_directories(HoroEditorAiAuthoringTypesInternal INTERFACE "$<BUILD_INTERFACE:${_horo_ai_type_headers}>")

add_library(HoroEditorAiAuthoringWidgetsInternal STATIC
    ${_horo_authoring_path}/blackboard/BlackboardKeyWidgets.cpp
    ${_horo_authoring_path}/decisions/panels/DecisionTaskPalette.cpp
    ${_horo_authoring_path}/decisions/panels/DecisionTaskPropertiesView.cpp)
target_compile_features(HoroEditorAiAuthoringWidgetsInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorAiAuthoringWidgetsInternal
    PUBLIC HoroEditorAiAuthoringTypesInternal HoroEditorNumberParsingInternal
    PRIVATE HoroEditorGuiContext HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization)

set(_horo_ai_authoring_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-ai-authoring-widgets")
foreach(header IN ITEMS blackboard/BlackboardKeyWidgets.h blackboard/BlackboardScalarInput.h
        decisions/panels/DecisionTaskPalette.h decisions/panels/DecisionTaskPropertiesView.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}" "${_horo_ai_authoring_headers}/${_horo_authoring_path}/${header}")
endforeach()
target_include_directories(HoroEditorAiAuthoringWidgetsInternal INTERFACE "$<BUILD_INTERFACE:${_horo_ai_authoring_headers}>")
