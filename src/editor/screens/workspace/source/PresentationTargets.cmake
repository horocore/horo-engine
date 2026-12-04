add_library(HoroEditorSourceDocumentViewInternal STATIC
    editor/screens/workspace/source/SourceDocumentView.cpp)
target_compile_features(HoroEditorSourceDocumentViewInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSourceDocumentViewInternal
    PUBLIC HoroEditorSourceLexingInternal HoroEditorLanguageResultInternal
    PRIVATE HoroEditorSourceWidgetInternal HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization
        HoroEngine::EditorSettings HoroEngine::Input HoroThirdParty::ImGui)

set(_horo_source_document_view_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-source-document-view")
foreach(header SourceCodeActionIntent.h SourceDocumentView.h SourceLanguageAction.h SourceLanguageIntents.h
        SourceLanguageProjection.h SourceLanguageStatus.h SourceWorkspacePresentation.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_source_document_view_headers}/editor/screens/workspace/source/${header}")
endforeach()
target_include_directories(HoroEditorSourceDocumentViewInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_source_document_view_headers}>")
