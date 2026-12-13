add_library(HoroEditorLabelWrapInternal INTERFACE)
set(_horo_label_wrap_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-label-wrap")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/EditorUiLabelWrap.h"
    "${_horo_label_wrap_headers}/EditorUiLabelWrap.h")
target_include_directories(HoroEditorLabelWrapInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_label_wrap_headers}>")
target_link_libraries(HoroEditorLabelWrapInternal INTERFACE HoroEngine::EditorTheme)
