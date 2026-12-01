add_library(HoroEditorDocumentRevisionInternal INTERFACE)
set(_horo_document_revision_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-document-revision")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/EditorDocumentRevision.h"
    "${_horo_document_revision_headers}/editor/core/document/EditorDocumentRevision.h")
target_include_directories(HoroEditorDocumentRevisionInternal INTERFACE "$<BUILD_INTERFACE:${_horo_document_revision_headers}>")
