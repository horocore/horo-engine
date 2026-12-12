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

## Character layers

Use `CaptureCharacterInspection` with the selected scene binding. Compare the
result with the current publication and controller identity supplied by the
host. Never construct the expected identity from a retained stale snapshot.
`BuildCharacterDebugGeometry` emits world-space line pairs for one requested
layer at a time. Feed these pairs into the viewport line batch with the
host's theme color and physical pixel width.

Inspect `evidenceLimited` and `outputTruncated` independently. Slope sliding
and step application are committed decisions. They can exist even if no
drawable probe remains. Step sweeps and platform frames come from the
recorded observations. The builder never runs a new query to fill a gap.

## Source navigation

`ResolvePhysicsDebugSelection` accepts a category and the original index
within that category. Keep that index when filtering rows. Contacts and
broadphase pairs need an explicit first or second endpoint. A contact with
shape evidence must resolve that exact collider and its owner. A stale
shape cannot silently redirect the selection to its body.
`ResolvePhysicsDiagnosticSelection` reads typed diagnostic context only.

Refresh the binding tables and authored component views together after
each scene change. A binding slot alone cannot identify an unpublished
replacement in a different document revision. Use only a `Resolved` result
and revalidate the returned component generation before editing. A copied
asset ID still requires a catalog lookup. Neither resolver opens an asset,
changes the document selection or owns a runtime pointer.

## Physics dock in Play

Open the Physics tab after starting Play with the Canonical solver. The
desktop Play host copies evidence on demand after the first completed step.
A paused session reuses the same observation until the world, completed
tick or publication revision changes. Detaching the pane removes its read
callback. The UI never retains the simulation or advances it.

Choose a category, then search for a slot and generation such as `12.3`.
The table uses stable column meanings within each category. Select a row
to read its complete fields, including values clipped at narrow widths.
Body identity does not imply a pose, velocity, sleep state or timing.
An unavailable query or broadphase source does not mean zero hits.
A maximum of 128 records and one seventh of the global byte allowance
are reserved per category. Source loss and capture truncation are shown
separately. A host supplying navigation must drain the request after draw,
resolve it against the exact table and reject stale identities. The default
desktop host provides read-only evidence without document navigation.

Rebuild editor panels using `WorkspacePanelContext.h` and Play host
implementations after adopting the optional debugger callback. The dock
consumes only the detached presentation and the shared editor table.

## Inspecting a Character during Play

Choose Character controllers in the Physics dock. Select by authored
object and component or by controller slot and generation. Pause Play
to keep the selection fixed while reading its last committed movement.
A single step follows the exact same entity, component and controller
generations. Replacement, ambiguous identity or filtering the row out
clears selection. Inspect the source tick, age, probe retention,
contact loss, support slope and platform body where available.

The inspector accepts at most 64 scene bindings in publication order.
Rejected and omitted bindings have separate counters. The Character and
Physics worlds must agree on world identity and completed tick. An idle
controller may still show older movement. A newly placed controller with
no movement has no inferred ground, platform or contact state.
The inspector does not drive time or modify the scene. The Play host
continues to own pause, step and teardown.
