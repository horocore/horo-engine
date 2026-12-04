# Terrain asset creation

[TerrainAssetCreationModal.cpp](TerrainAssetCreationModal.cpp) presents the new terrain asset
workflow. [TerrainAssetCreation.h](TerrainAssetCreation.h) defines captured asset choices, and
[TerrainAssetFormat.cpp](TerrainAssetFormat.cpp) handles the workspace asset representation.
The [workspace route](../workspace/EditorWorkspaceScreenTerrain.cpp) publishes submitted drafts
through the captured terrain document. The [document host](../document/README.md) manages the opened asset.
