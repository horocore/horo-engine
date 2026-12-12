# Replication lifecycle qualification

NET-004.12 (#1141) exercises the record and publication boundaries described in
[Multiplayer replication architecture](multiplayer-replication-architecture.md).
Run the focused suite from the build directory after building
`HoroReplicationInboundApplyTests`.

```sh
tests/HoroReplicationInboundApplyTests '[apply][qualification]'
```

## Scenario

The headless test uses one connection and the production deterministic transport
under `NetworkChaosScenario`. The seed is 123. A send normally yields two copies
after one network tick. Tick 2 drops every send and tick 3 restores duplication.
The receiver uses the delivered bytes, checks the connection generation and
stages both copies. Tests distinguish network progress from Scene publication.

| Scenario | Required observations |
| --- | --- |
| Full state and 19 subsequent revisions | The first delta is lost. Each later delta uses the last successfully applied root. Both copies stage without moving the Scene. One object changes at each successful safe point. |
| Interrupted late join | One authored record arrives and the prefab record is lost. Cancellation discards the partial inventory. Retrying just the prefab leaves the old view current. Supplying the authored record again publishes both together once. |
| Ownership handoff | A new autonomous owner and role revision commit while the old delta is pending. The old update fails and leaves the published Scene current. |
| Travel | Cancelling the staged replacement preserves both mappings. Committing the replacement invalidates the old update and starts with an empty mapping table. |
| Disconnect and shutdown | Both copies still in flight are discarded. The admitted RPC is cancelled exactly once before Gameplay invocation. Both receiving world tables empty, the inbound codec reference expires and the sender's pinned root becomes stale. |

## Bounds and measurement

The receiver admits two objects, two pending records, a 256-byte record limit
and a retained-state charge of twice the sum of `sizeof(ReplicationDecodedState)`
and `sizeof(ReplicationCapturedField)`. Each object has one scalar field. This
fits one committed and one pending state in the incremental run, or two pending
objects in the initial run. The test gates the number applied per safe point.

An x86-64 Linux standalone run charged 672 bytes of retained state. Across 18
successful delta applications, the largest observed per-call counts were 12
allocation requests and 7,624 requested bytes. The executable prints the maxima
for each build. These figures are observations, since allocator and build
choices can change them. The scoped probe covers owner-thread C++ allocations
during safe-point application only. It excludes capture, network traffic, test
assertions, direct C allocation and other threads.

## Coverage limits

The fixture supplies authenticated route context, committed scalar source
values and the acknowledgement of a successful publication. It sends state
and RPC payloads over the impaired link. Envelope negotiation and ACK delivery
are outside this test. The production capture, codec, RPC dispatch, inbound
apply and Scene owner handle the records. The test never writes replica fields.
RPC and state share a peer session and have separate fixture worlds.

The initial snapshot targets pre-registered authored and prefab mappings.
Dynamic prefab creation, travel into a populated replacement Scene, and
convergence after a fresh owner projection still need end-to-end coverage.
The teardown cases exercise deterministic owner-thread ordering.
