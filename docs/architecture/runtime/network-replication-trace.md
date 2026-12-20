# Scheduled authority update tracing

NET-010.4 (#1199) uses the existing bounded `NetworkTrace` recorder at the headless
authority's committed transform update boundary. A host that opts in retains the
recorder and sets `HeadlessAuthorityUpdateLimits::trace` alongside `scheduling`.
The authority holds a weak reference. With no recorder, the stage wrappers call
the underlying operations directly, without allocating trace storage or reading
a clock.

Each admitted connection-bound attempt starts a local correlation with the
exact connection generation, committed simulation tick and world cancellation
token. The following stages share that correlation and have separate operation IDs.

- `Schedule` measures selection under the connection's budget. A successful empty
  selection ends the attempt here.
- `Capture` measures a fresh attempt to sample the shared inventory. Subsequent
  recipients using the same sample incur no second capture charge. An initial
  snapshot can also populate the sample before the scheduled update.
- `Encode` measures projection and encoding for the selected recipient. A
  successful encode alone gives no evidence of transport delivery.

Typed errors produce failed stages. Cancellation can override a terminal status.
A host can close the recorder, drain completed records and release it independently
of the simulation. The fixed 256-record queue counts losses under contention or
overflow. Consumers must allow for incomplete correlations and inspect the drain's
drop count. Timing records contain no transform bytes, peer credentials or payloads.

Server commit correlations start independently of incoming I/O. Initial sync and
unscheduled authority updates are outside these sender scopes. The native headless Prefab integration fixture checks stage
order, identity, per-tick correlation, idle selection and continued publication
after tracing closes.

## Receiver timing

The receiver owner can call `ReplicationInboundApply::SetTrace` with a weak
recorder at an owner safe point. Passing an empty reference disables measurement.
The receiver retains no recorder lifetime or payload for diagnostics. Rebinding
during application or after shutdown fails without affecting staged state.

- `Decode` covers an admitted message after its route and object mapping resolve.
  It includes validation, duplicate handling and staging at the local network
  poll tick. Unresolved or foreign routes cannot choose the recorded connection.
- `Apply` covers one batch at a permitted scene safe point, including rollback
  and callback failure handling. Its tick comes from the local simulation work
  request. Several messages may contribute to this transaction, so it receives
  an independent correlation. Do not equate the two clock domains.

These scopes use the same fixed recorder as the sender. Expired, cancelled and
closed contexts remain inert. The measurements do not include replay or
network transit time.
