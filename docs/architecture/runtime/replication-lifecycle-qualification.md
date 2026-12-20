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
The receiver verifies the connection generation and processes each delivered
copy. Tests distinguish network progress from Scene publication.

| Scenario | Required observations |
| --- | --- |
| Full state and 19 subsequent revisions | The first delta is lost. Each later delta uses the last successfully applied root. Both copies stage without moving the Scene. One object changes at each successful safe point. |
| Interrupted late join | One authored record arrives and the prefab record is lost. Cancellation discards the partial inventory. Retrying just the prefab leaves the old view current. Supplying the authored record again publishes both together once. |
| Ownership handoff | A new autonomous owner and role revision commit while the old delta is pending. The old update fails and leaves the published Scene current. |
| Observer recovery after handoff | A queued RPC and both copies of a delayed RPC from the previous owner fail. Replaying the lost delta under the new role revision leaves the Scene unchanged. A fresh full state and a subsequent delta each publish once. |
| Travel | Cancelling the staged replacement preserves both mappings. Committing the replacement invalidates the old update and starts with an empty mapping table. |
| Populated travel | Two old spawn copies arrive after a new receiver takes over the same authored slot. Both fail as stale. Only the newly captured spawn publishes a value in the replacement Scene. |
| Disconnect and shutdown | Both copies still in flight are discarded. The admitted RPC is cancelled exactly once before Gameplay invocation. Both receiving world tables empty, the inbound codec reference expires and the sender's pinned root becomes stale. |

The recovery scenario transfers ownership from peer 10 to peer 11 at a
Gameplay safe point. The fixture projects the published authority binding
for a third peer who remains a simulated observer. It registers a replacement
receiver before retiring the old routes. The observer retains the value 4
while both copies of the old delta are rejected. Repeating the old full
state acknowledgement cannot establish a baseline for role revision 2.
The observer applies the new full state with value 11. Its acknowledgement
enables a delta to value 17. The other mapped object stays unchanged.

The populated travel case first retries a lost prefab record to publish the
original pair of values 7 and 9. The authority activates an authored root in
Scene 12 and sends its inventory page twice through the impaired link. The
assembly accepts one copy. Cancelling the first replica activation preserves
both mappings in Scene 10. During the retry the link holds two copies of the
original authored spawn until the replica commits Scene 11. The network slot
and authored identity remain the same, while the world session and authority
epoch advance to 2. A fresh receiver rejects both old copies. Independent
sender and receiver codecs deliver the replacement value 19 to exactly one
object at one safe point. The original Scene retains its previous values.

## Bounds and measurement

The receiver admits two objects, two pending records, a 256-byte record limit
and a retained-state charge of twice the sum of `sizeof(ReplicationDecodedState)`
and `sizeof(ReplicationCapturedField)`. Each object has one scalar field. This
fits one committed and one pending state in the incremental run, or two pending
objects in the initial run. The test gates the number applied per safe point.
The replacement receiver admits one object, one pending record and one
retained state under the same wire limit.
The handoff scenario bounds sender snapshot history to four entries, 4,096
bytes and 20 ticks.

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
The teardown scenario uses separate fixture worlds for RPC and state.
The recovery scenario shares the capture world's authority lifecycle with
RPC dispatch and supplies separate RPC and observer route contexts.

The original initial snapshot targets pre-registered authored and prefab
mappings. The populated travel case uses the authored inventory codec and
world activation APIs on the same connection. The fixture selects the next
world session and authority epoch and controls the activation safe point.
The product travel request and acknowledgement exchange is outside this test.
The fixture passes the committed role directly to the observer. Reliable
transmission of the ownership grant, prediction on the new owner's client,
and dynamic prefab creation still need separate coverage.
The teardown cases exercise deterministic owner-thread ordering.
