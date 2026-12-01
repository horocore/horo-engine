# UI canvas workspace

[EditorWorkspaceControllerUiCanvas.cpp](EditorWorkspaceControllerUiCanvas.cpp) routes
canvas document commands. [EditorWorkspaceViewUiCanvas.cpp](EditorWorkspaceViewUiCanvas.cpp)
selects the active Canvas projection and routes the document view's typed
action. [UiCanvasDocumentView.cpp](UiCanvasDocumentView.cpp) renders the
projection, handles preview gestures and hosts the embedded inspector.
The view and inspector build in `HoroEditorUiCanvasPresentationInternal`.
