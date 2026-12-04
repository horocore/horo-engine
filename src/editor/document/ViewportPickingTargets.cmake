add_library(HoroEditorViewportPickingInternal STATIC editor/document/EditorViewportPicking.cpp)
target_compile_features(HoroEditorViewportPickingInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorViewportPickingInternal
    PUBLIC HoroEngine::EditorViewportScene PRIVATE HoroEditorViewportProjectionInternal)
set(_horo_viewport_picking_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-viewport-picking")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/EditorViewportPicking.h"
    "${_horo_viewport_picking_headers}/editor/document/EditorViewportPicking.h")
target_include_directories(HoroEditorViewportPickingInternal PUBLIC "$<BUILD_INTERFACE:${_horo_viewport_picking_headers}>")
