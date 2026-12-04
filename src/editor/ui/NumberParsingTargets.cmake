include_guard(DIRECTORY)

add_library(HoroEditorNumberParsingInternal INTERFACE)
target_compile_features(HoroEditorNumberParsingInternal INTERFACE cxx_std_20)

set(_horo_editor_number_parsing "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-number-parsing")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/EditorNumberParsing.h"
    "${_horo_editor_number_parsing}/editor/ui/EditorNumberParsing.h")
target_include_directories(HoroEditorNumberParsingInternal INTERFACE "$<BUILD_INTERFACE:${_horo_editor_number_parsing}>")
