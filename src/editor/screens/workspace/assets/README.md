# Scene asset integration

[AssetSceneDrop.cpp](AssetSceneDrop.cpp) validates which assets can be dropped into a Scene.
[AssetViewportPlacement.cpp](AssetViewportPlacement.cpp) resolves placement and applies transient previews to the viewport snapshot.
[PrefabDropGeometry.cpp](PrefabDropGeometry.cpp) prepares geometry and mesh leases from a detached prefab definition.
[EditorWorkspaceControllerAssetInstantiation.cpp](EditorWorkspaceControllerAssetInstantiation.cpp)
handles placing assets in the scene, while
[EditorWorkspaceControllerSceneAssets.cpp](EditorWorkspaceControllerSceneAssets.cpp) manages
scene asset state. Asset discovery and editing commands start in the [content browser](browser/README.md).
