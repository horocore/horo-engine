# Environment query authoring

[EditorWorkspaceEnvironmentQueryDocument.cpp](EditorWorkspaceEnvironmentQueryDocument.cpp)
handles query documents, with separate adapters for external updates and recovery.
[EditorWorkspaceEnvironmentQuery.cpp](EditorWorkspaceEnvironmentQuery.cpp) coordinates
preview and checks its document fence before publishing results.
[EnvironmentQueryAuthoringView](EnvironmentQueryAuthoringView.h) draws the active
query from borrowed values and emits revision-fenced edit and recovery requests.
The `editor-environment-query` build profile exercises these controls offscreen.
[Preview adapters](preview/README.md) connect available physics and navigation services.
