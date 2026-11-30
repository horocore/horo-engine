add_library(HoroEditorSourcePresentationInternal STATIC
    editor/source_editor/SourceSyntaxProjection.cpp
    editor/source_editor/SourceEditorTheme.cpp)
target_compile_features(HoroEditorSourcePresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSourcePresentationInternal
    PUBLIC HoroEditorScriptAuthoringInternal HoroEngine::EditorSourceDocuments
    PRIVATE HoroEngine::EditorDesignSystem)

set(_horo_source_presentation_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-source-presentation")
foreach(header SourceSyntaxProjection.h SourceSyntaxCache.h SourceEditorTheme.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}"
        "${_horo_source_presentation_headers}/editor/source_editor/${header}")
endforeach()
target_include_directories(HoroEditorSourcePresentationInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_source_presentation_headers}>")
