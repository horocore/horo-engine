# Terrain workspace commands

[EditorWorkspaceControllerTerrain.cpp](EditorWorkspaceControllerTerrain.cpp) coordinates
terrain documents. Additional handlers cover asset creation, cooking, and tool commands.
[EditorWorkspaceScreenTerrain.cpp](EditorWorkspaceScreenTerrain.cpp) and
[EditorWorkspaceViewTerrain.cpp](EditorWorkspaceViewTerrain.cpp) connect the
[terrain document and tool helpers](../README.md) to the screen.

The private workspace Terrain authoring state keeps the host factories, owned
cook session and accepted adoption fence together. Document observation checks
that fence through the cook owner. Completion moves into the preallocated
receipt before the workspace publishes it. Workspace shutdown revokes adoption
and drains the cook host before releasing its session.
