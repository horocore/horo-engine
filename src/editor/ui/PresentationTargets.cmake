include(editor/ui/NumberParsingTargets.cmake)

add_library(HoroEditorUiCanvasEditTypes INTERFACE)
add_library(HoroEngine::EditorUiCanvasEditTypes ALIAS HoroEditorUiCanvasEditTypes)
target_compile_features(HoroEditorUiCanvasEditTypes INTERFACE cxx_std_20)
target_link_libraries(HoroEditorUiCanvasEditTypes INTERFACE HoroEngine::WorkspaceCommandContracts HoroEngine::RuntimeUiCore)

add_library(HoroEditorUiCanvasPresentationModelInternal STATIC editor/ui/UiInspectorDraft.cpp)
target_compile_features(HoroEditorUiCanvasPresentationModelInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorUiCanvasPresentationModelInternal
    PUBLIC HoroEngine::EditorUiCanvasEditTypes HoroEngine::AssetCatalog HoroEditorNumberParsingInternal)

set(_horo_canvas_model_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-ui-canvas-model")
file(REMOVE "${_horo_canvas_model_headers}/EditorNumberParsing.h")
foreach(header IN ITEMS UiCanvasPreviewTypes.h UiInspectorDraft.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}" "${_horo_canvas_model_headers}/${header}")
endforeach()
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/UiCanvasPreviewTypes.h"
    "${_horo_canvas_model_headers}/editor/ui/UiCanvasPreviewTypes.h")
target_include_directories(HoroEditorUiCanvasPresentationModelInternal INTERFACE "${_horo_canvas_model_headers}")
