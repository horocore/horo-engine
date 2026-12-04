add_library(HoroEditorSequenceDocumentViewInternal STATIC
    editor/screens/workspace/sequence/SequenceDocumentView.cpp)
target_compile_features(HoroEditorSequenceDocumentViewInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSequenceDocumentViewInternal
    PUBLIC HoroEngine::WorkspaceCommandContracts HoroEngine::EditorSequenceTimelineModel
    PRIVATE HoroEngine::EditorSequenceTimeline HoroEngine::EditorLocalization HoroThirdParty::ImGui)

set(_horo_sequence_view_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-sequence-document-view")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/SequenceDocumentView.h"
    "${_horo_sequence_view_headers}/editor/screens/workspace/sequence/SequenceDocumentView.h")
target_include_directories(HoroEditorSequenceDocumentViewInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_sequence_view_headers}>")
