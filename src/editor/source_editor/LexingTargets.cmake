add_library(HoroEditorSourceLexingInternal STATIC editor/source_editor/SourceSyntax.cpp)
target_compile_features(HoroEditorSourceLexingInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSourceLexingInternal PUBLIC HoroEngine::EditorSourceInteraction)

set(_horo_source_lexing_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-source-lexing")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/SourceSyntax.h"
    "${_horo_source_lexing_headers}/editor/source_editor/SourceSyntax.h")
target_include_directories(HoroEditorSourceLexingInternal PUBLIC "$<BUILD_INTERFACE:${_horo_source_lexing_headers}>")
