add_library(HoroEditorSourceDocumentCloseModalInternal STATIC
    editor/modals/source_document/SourceDocumentCloseModal.cpp)
target_compile_features(HoroEditorSourceDocumentCloseModalInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSourceDocumentCloseModalInternal
    PUBLIC HoroEditorGuiContext HoroEngine::EditorModalHost HoroEngine::EditorSourceSnapshots
    PRIVATE HoroEditorGuiLiveApi HoroEngine::EditorDesignSystem)

set(_horo_source_close_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-source-document-close")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/SourceDocumentCloseModal.h"
    "${_horo_source_close_headers}/editor/modals/source_document/SourceDocumentCloseModal.h")
target_include_directories(HoroEditorSourceDocumentCloseModalInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_source_close_headers}>")
