# Inspecting a completed Physics tick

A host captures a bounded `PhysicsDebugSnapshot` on the owner thread after
publication. Keep the current world identity and published tick separately.
A retained snapshot remains readable after shutdown, but it does not establish
that the objects it describes are still live. Clear the current selection on
reset and reject any mismatch before presenting data as current.

## Contact and query markers

Link the internal editor target `HoroEditorPhysicsDebugInternal` and include
`PhysicsDebugGeometry.h`. Supply the current world, completed tick and revision
to `BuildPhysicsDebugGeometry`. The optional body filter compares both slot
and generation. Contact markers use the canonical first surface and point
toward the second even when the filter selects the second body. A query hit
without a normal gets a symmetric marker. Neither a trigger nor a contact end
implies a contact point. The world does not retain historical query paths.
The query layer requires a producer that explicitly captured query hits.

The output borrows the caller's vertex buffer. A zero-length span measures
demand. A short span yields whole markers in source order. Check `Complete()`
before describing a layer as exhaustive. Display dropped records, truncated
records, omitted contact points and invalid samples separately. A category
without a producer differs from a successful capture containing zero records.

Pass the returned triangle batch to `BuildViewportOverlayTriangles` before
reusing the buffer. Thickness is measured in world meters. The host must
honor the requested depth policy or decline submission. The builder does
not install a render pass or an editor toggle.
