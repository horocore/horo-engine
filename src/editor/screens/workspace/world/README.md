# World composition workspace

[EditorWorkspaceControllerWorldComposition.cpp](EditorWorkspaceControllerWorldComposition.cpp)
handles world composition commands, while the world source, streaming, and bake handlers cover
their respective authoring workflows. [WorldLayerOutliner.cpp](WorldLayerOutliner.cpp)
presents an immutable world snapshot and emits an intent.
`HoroEditorWorldLayerPresentationInternal` builds the outliner and the
create-layer modal together. The world composition tab translates the outliner
intent into a workspace command. `HoroEditorWorldWorkspace` provides the shared
intent type for the workspace model and the outliner. `HoroWorldLayerOutlinerRenderTests` exercises
the presentation target without building the Editor host.
