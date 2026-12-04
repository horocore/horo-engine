# Source document workspace

[EditorWorkspaceControllerSourceCommands.cpp](EditorWorkspaceControllerSourceCommands.cpp)
routes source actions. The language and persistence adapters coordinate editor services
and save operations. [EditorSourcePresentation.cpp](EditorSourcePresentation.cpp) opens
and focuses the embedded document through the current owners.
[EditorWorkspaceViewSource.cpp](EditorWorkspaceViewSource.cpp) selects the active tab and
routes the typed actions emitted by [SourceDocumentView.cpp](SourceDocumentView.cpp).
