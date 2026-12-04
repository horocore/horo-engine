add_library(HoroEditorUiCanvasPresentationInternal STATIC
    editor/screens/workspace/ui_canvas/UiCanvasDocumentView.cpp
    editor/screens/workspace/panels/inspector/ui_canvas/UiCanvasInspectorPanel.cpp
    editor/screens/workspace/panels/inspector/ui_canvas/UiInspectorAuthoringWidgets.cpp
    editor/screens/workspace/panels/inspector/ui_canvas/UiInspectorWidgets.cpp)
target_compile_features(HoroEditorUiCanvasPresentationInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorUiCanvasPresentationInternal
    PUBLIC HoroEditorUiCanvasPresentationModelInternal HoroEditorGuiContext HoroThirdParty::ImGui
    PRIVATE HoroEditorGuiLiveApi HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization)

set(_horo_canvas_view_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-ui-canvas-presentation")
set(_horo_canvas_view_root "${CMAKE_CURRENT_SOURCE_DIR}/editor/screens/workspace")
foreach(header IN ITEMS ui_canvas/UiCanvasDocumentView.h ui_canvas/UiCanvasWorkspaceAction.h ui_canvas/UiCanvasWorkspaceDocument.h
        panels/inspector/ui_canvas/UiCanvasInspectorPanel.h panels/inspector/ui_canvas/UiInspectorAuthoringWidgets.h
        panels/inspector/ui_canvas/UiInspectorWidgets.h)
    horo_forward_build_header("${_horo_canvas_view_root}/${header}"
        "${_horo_canvas_view_headers}/editor/screens/workspace/${header}")
endforeach()
target_include_directories(HoroEditorUiCanvasPresentationInternal
    PUBLIC "$<BUILD_INTERFACE:${_horo_canvas_view_headers}>")
