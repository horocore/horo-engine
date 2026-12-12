# ADR-183 Persistent World Scope and Consistency

- **Status** Proposed
- **Date** 2026-12-12
- **Scope** Optional server-authoritative game state and recovery
- **Issue** [SAV-009.1](https://github.com/horocore/horo-engine/issues/1511)
- **Jira** [HORO-1511](https://horo-engine.atlassian.net/browse/HORO-1511)
- **Parent** [SAV-009](https://github.com/horocore/horo-engine/issues/1506)
- **Related** [ADR-012](012-world-streaming-partition-authority-and-subsystem-boundaries.md), [ADR-112](112-save-archive-container-and-compatibility-policy.md), [ADR-113](113-local-storage-user-profile-and-slot-ownership.md), [ADR-114](114-canonical-runtime-world-persistence-boundary.md), [ADR-115](115-cloud-save-authority-revision-and-conflict-policy.md)
- **Normative document** [Save Game And Persistence](../architecture/runtime/save-game-and-persistence.md)

## Context

A single-player game can restart from its last local save. A hosted world can
outlive a process, change owners and serve several players at once. If two
owners can independently acknowledge moving the same item, each player can
end up with a different durable account of who owns it. A cloud file revision
alone cannot serialize that transfer.

This proposal defines the guarantees a future repository must demonstrate.
It does not enable a database, online service or new archive format.

## Decision

### Choose an authority before opening a session

| Use case | Writer and publication boundary | Availability and recovery |
| --- | --- | --- |
| Local game | The bound profile publishes one complete slot generation under the catalog lease. | Offline operation remains available. Reopen validates the selected generation and retained evidence. |
| Cloud synchronization | The bound user conditionally publishes an opaque copy of a committed generation against a provider revision. | Offline branches can diverge. Retain both until the owner verifies ancestry or confirms a resolution under ADR-115. |
| Session checkpoint | The simulation owner captures a coherent tick. The checkpoint becomes durable only after an explicit storage commit. | A process restart can lose uncommitted ticks. A client cannot promote its own checkpoint into a hosted world. |
| Persistent world | An authorized server publishes a transaction within one repository partition under a current writer epoch. | An unavailable authority suspends writes. Reopen reconciles pending outcomes before admitting a successor writer. |

Only a product that selects the final mode needs a repository. Use a distinct
server owner under the product and environment. Bind each session to a realm,
partition, timeline and writer epoch. The host resolves these identities from
trusted configuration. A connection, machine name or display string conveys
no ownership. Loading or deleting an identically numbered local slot has no
effect on a server partition.

### Publish a consistent cut

Serialize transactions within one partition. A committed read sees a complete
published revision. A paged scan pins that revision and rejects a continuation
after expiry or a scope change. Writers provide the expected head and writer
epoch. Reject stale or revoked writers at publication, even if they started
before a handoff. Advance the head, affected records, ownership changes,
tombstones and transaction receipt atomically. Stage large immutable payloads
before this step and verify them before publishing references. An unreachable
staged object can be reclaimed after active readers and maintenance holds end.

Group entities that must transfer ownership together in one partition. A cell
boundary need not be a transaction boundary. Reject transfers spanning independent
authorities until a separately qualified coordination protocol exists. A read
replica may serve a labelled historical view. Authoritative decisions require
a current read. A partitioned server cannot accept offline authoritative writes.

### Reconcile interrupted operations

1. Bind a logical mutation ID to the authority, expected head and canonical
   request digest. A retry of the same request returns its recorded outcome.
   Reject reuse with different content. Retain reconciliation evidence through
   the advertised retry horizon and reject expired attempts.
2. Report committed only after the selected durability policy is satisfied.
   The minimum for production is survival of an acknowledged write across
   process failure and storage reopen. A product requiring machine loss
   tolerance must qualify that capability independently.
3. Before publication, cancellation can return a definite uncommitted result.
   After an ambiguous timeout or shutdown, retain the original mutation ID
   and report unknown. Resolve it by querying the authoritative receipt.
   A missing observation during an outage cannot establish absence.
4. Stop admission on shutdown, drain until the configured deadline and hand
   unresolved operations to recovery. Before enabling the next writer, fence
   the old epoch and recover a consistent head. Previously issued commands
   cannot advance a restored timeline.

### Bound recovery and maintenance

The deployment declares maximum accepted checkpoint age, recovery time,
backup interval, retention holds, retry horizon and resource budgets. Reject
production admission when required guarantees are unavailable. Measure
recovery from loss of authority to a verified, writable head. Measure data
loss against the last acknowledged revision and separately report the age of
the most recent simulation checkpoint.

Pin exact ancestors while replaying bounded deltas. Validate generation ancestry,
artifact integrity and canonical materialization independently. Preserve the active
head and held history if a backup drill, migration or consolidation fails. Restore
into a new timeline, verify the candidate, then quiesce the current writer and
conditionally promote against the observed head. Require clients to resynchronize
before issuing more commands. Retain the source checkpoint and an audit record of
the operator decision.

### Integration responsibilities

- World Streaming supplies stable partition membership and a coherent cut of
  active and dormant cells. Gameplay modules own versioned canonical records
  and validate candidate state before activation.
- Networking supplies authenticated session context and coordinates client
  resynchronization. Save owns generation checks and durable receipts.
- Release verification checks historical schema and content support against
  the packaged reader. Operations owns backup drills, retention policy,
  outage procedures and alerts for unresolved outcomes.
- The host selects an asynchronous repository adapter. Gameplay sees typed
  capabilities, handles, page cursors and outcomes. Database connections,
  credentials and vendor object types stay inside the adapter.

## Consequences

The null adapter must reject repository admission without affecting local
saves. A deterministic in-memory adapter can verify ordering, cancellation,
idempotency and stale epochs. It cannot certify physical durability. Production
adapters need independent crash, partition, failover and restore evidence.
Test two writers racing the same head, lost acknowledgements, retry after
restart, cursor expiry, interrupted compaction and rollback with clients still
holding the previous epoch. Record the backend, build, workload and fault schedule.

## Rejected Alternatives

- Requiring a distributed database for every game adds an online dependency to
  ordinary offline saves.
- Choosing the latest wall clock permits skew to discard acknowledged state.
- Updating the old and new owners independently can duplicate an entity or
  lose it between writes.
- Retrying an uncertain mutation under a new ID can apply the same reward twice.
