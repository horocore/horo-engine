# Prefab workspace commands

[EditorWorkspaceControllerPrefabDocuments.cpp](EditorWorkspaceControllerPrefabDocuments.cpp)
routes open prefab document commands. The other handlers cover prefab settings and applying
prefab operations in the workspace. See [document sessions](../document/README.md) for persistence,
[asset helpers](../assets/README.md) for creation and apply, and [hierarchy](../hierarchy/README.md)
for object projection.

`EditorWorkspacePrefabHierarchyState.h` retains the source callback supplied at
workspace construction. It also owns the current source proof and drop gesture,
and the two fixed compensation slots for a paired Prefab and Scene apply. Source
refresh retires the captured proof while pending compensation stays with the
workspace until teardown. Journal inspection separately gates writes on reopen.
