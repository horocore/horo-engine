# Terrain authoring

[Workspace commands](workspace/README.md) connect terrain documents and tools to the editor.
The [document](document/README.md) holds the workspace's connection to the authoritative source.
[Assets](assets/README.md) handles creation and format, [brushes](brushes/README.md) produces edits,
and the [foliage palette](foliage/README.md) supplies paint selection.

`HoroEditorTerrainBrushesInternal` builds the edit producers and foliage palette and
selection models once for the workspace and focused authoring tests.
`HoroEditorTerrainViewportGeometryInternal` owns first-sample-origin camera framing,
canonical surface picking, and source projection without an ImGui dependency.
`HoroEditorTerrainViewportToolInternal` connects that geometry to the terrain
controls and gesture overlay. The Editor and `HoroTerrainViewportToolTests`
use the same adapter and document host through build-only headers.

`HoroEditorFoliagePalettePresentationInternal` draws the palette over the current
terrain frame. `HoroEditorTerrainAssetCreationModalInternal` owns the creation form
and submits typed drafts to the workspace. The `editor-terrain-presentation` profile
builds and exercises both surfaces with offscreen ImGui.
