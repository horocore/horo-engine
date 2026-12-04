include(editor/ui/PresentationTargets.cmake)

set(_horo_canvas_source_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/ui-canvas-source")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/canvas/UiCanvasDocumentSerialization.h"
    "${_horo_canvas_source_headers}/UiCanvasDocumentSerialization.h")
add_library(HoroUiCanvasSourceHostInternal STATIC
    editor/ui/canvas/UiCanvasDocumentSerialization.cpp
    editor/ui/canvas/UiCanvasSourceErrors.cpp)
target_compile_features(HoroUiCanvasSourceHostInternal PUBLIC cxx_std_20)
target_include_directories(HoroUiCanvasSourceHostInternal INTERFACE "${_horo_canvas_source_headers}")
target_link_libraries(HoroUiCanvasSourceHostInternal PUBLIC HoroEngine::RuntimeUiCore
    PRIVATE HoroFoundationJsonInternal nlohmann_json::nlohmann_json)

add_library(HoroEditorUiCanvasDocument STATIC
    editor/ui/canvas/UiCanvasDocumentCommands.cpp
    editor/ui/canvas/UiCanvasDocument.cpp)
add_library(HoroEngine::EditorUiCanvasDocument ALIAS HoroEditorUiCanvasDocument)
target_compile_features(HoroEditorUiCanvasDocument PUBLIC cxx_std_20)
target_link_libraries(HoroEditorUiCanvasDocument
    PUBLIC HoroEngine::EditorDocumentRecovery HoroEngine::EditorUiCanvasEditTypes HoroUiCanvasSourceHostInternal
    PRIVATE HoroEngine::ProjectMutationGuard)

add_library(HoroEditorUiInspectorResources STATIC editor/ui/UiInspectorResources.cpp)
add_library(HoroEngine::EditorUiInspectorResources ALIAS HoroEditorUiInspectorResources)
target_compile_features(HoroEditorUiInspectorResources PUBLIC cxx_std_20)
target_link_libraries(HoroEditorUiInspectorResources PUBLIC
    HoroEngine::AssetCatalog HoroEngine::EditorUiCanvasEditTypes HoroEngine::RuntimeUiCore)

add_library(HoroUiInspectorInternal STATIC editor/ui/UiCanvasPreview.cpp editor/ui/UiInspectorCommand.cpp)
target_compile_features(HoroUiInspectorInternal PUBLIC cxx_std_20)
target_link_libraries(HoroUiInspectorInternal PUBLIC
    HoroEngine::EditorUiCanvasDocument HoroEngine::EditorUiInspectorResources HoroEditorUiCanvasPresentationModelInternal)
set(_horo_inspector_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-ui-inspector")
foreach(header IN ITEMS UiCanvasPreview.h UiInspectorCommand.h)
    horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/${header}" "${_horo_inspector_headers}/${header}")
endforeach()
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/UiCanvasPreview.h"
    "${_horo_inspector_headers}/editor/ui/UiCanvasPreview.h")
target_include_directories(HoroUiInspectorInternal INTERFACE "${_horo_inspector_headers}")
