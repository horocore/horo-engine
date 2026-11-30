# Prefab hierarchy adapters

[PrefabHierarchySources.cpp](PrefabHierarchySources.cpp) captures source bytes and
the matching resolver under the host's project lease. The
[Editor Core hierarchy model](../../../../core/prefab/hierarchy/Targets.cmake)
projects the resolved data for display and validates commands against
source-owned object identities. The [document session](../document/README.md)
owns the authoritative source.
