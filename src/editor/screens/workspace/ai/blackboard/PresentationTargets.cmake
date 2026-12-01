add_library(HoroEditorBlackboardPresentationInternal STATIC
    editor/screens/workspace/ai/blackboard/BlackboardDocumentView.cpp)
target_compile_features(HoroEditorBlackboardPresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorBlackboardPresentationInternal
    PUBLIC HoroEditorAiAuthoringTypesInternal
    PRIVATE HoroEditorAiAuthoringWidgetsInternal HoroEngine::EditorDesignSystem)

set(_horo_blackboard_view_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-blackboard-presentation")
foreach(header IN ITEMS BlackboardDocumentIntent.h BlackboardDocumentView.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_blackboard_view_headers}/editor/screens/workspace/ai/blackboard/${header}")
endforeach()
target_include_directories(HoroEditorBlackboardPresentationInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_blackboard_view_headers}>")
