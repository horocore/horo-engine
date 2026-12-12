# Per-recipient replication scheduling

[NET-006.5](https://github.com/horocore/horo-engine/issues/1156) and
[NET-006.7](https://github.com/horocore/horo-engine/issues/1158) implement
the recipient admission step in [interest management](multiplayer-replication-architecture.md#interest-management).

## Ownership and reservations

The authority owner prepares one ledger per admitted recipient and scheduling
generation. A profile change, disconnect or world replacement retires the old
ledger. Rebuilding the ledger during ordinary saturation would restore a fresh
burst and is invalid. The host must divide the global work budget before
opening ledgers. The sum of reservations cannot exceed the validated world
budget. The ledger clamps its own allowance to the profile. It does not arbitrate
between peers or debit the independent transport control lane.

At each committed tick the host provides one coalesced record per authorized
object in increasing identity order. Supply bounded encoding costs including
framing. A selected record reserves its entire upper bound even if subsequent
publication fails. Encoders must stop on exceeding a reservation. The scheduler
cannot measure execution time or roll back a transport operation. The visit
budget for collecting the input and the encoder work reservation are distinct.

## Deferral and recovery

- Keep required lifecycle records until successful handoff. Advance to ordinary
  state only after the required initial publication. Required control and spawn
  traffic precede optional state.
- For replaceable data retain only the newest complete snapshot per occurrence
  and schema. Preserve the earliest continuously eligible tick across replacement
  and send failures. Reset eligibility on successful handoff, loss of relevance,
  ownership change or replacement of the object or schema.
- The oldest eligible record wins within its class. At the starvation deadline
  cosmetic records compete with state by original eligibility. Priority,
  relevance, encoded cost and object identity break ties. When tokens fall
  short of a feasible required or overdue record, lower-ranked work waits for
  replenishment. Fractional bytes carry between ticks up to the burst ceiling.
- On a missed deadline or impossible single-record cost, the decision requests
  resync. The host must repair the baseline or repackage within the same
  limits. An optional miss cannot close a connection. A required record
  continuously unserved through the deadline and grace interval retires the
  ledger. The owner must close the affected session and resolve outstanding
  work. The scheduler never invokes transport callbacks.
- Only a fully validated cut consumes a tick. The report counts deferred,
  oversized and missed records separately. A missed record can also be oversized.
  A selected record is a reservation, not evidence of delivery.

The current policy bounds admission and reports infeasible service. It does
not certify a product profile, provide measured global CPU arbitration, or
implement the weighted deficit policy proposed in ADR-101.

## Committed public transform updates

The configured headless product passes the admitted project into its Scene
authority adapter. After reliable initial confirmation, each binding owns a
`ReplicationUpdateWindow` for exactly one connection, world and descriptor
generation. The window survives ordinary mapping edits and disappears on
disconnect or travel. The existing provider callback remains available for
independently budgeted routes. Providers consuming the binding's window
override `CaptureBoundUpdates`. Rebuild native providers against this extended
virtual interface.

Control, ownership changes and initial publication stay on their reliable
lanes. Eligible transforms are full unreliable updates from the latest committed
Scene tick. The adapter reserves the complete declared field width plus HRS1
and message headers. A single record must fit the current transport, negotiated
frame and registered codec before encoding. A fixed scheduling estimate of one
microsecond per scalar field is charged against an equal share of the project
work limit, divided by the greater of binding capacity and profile capacity.
This is a deterministic admission estimate. It does not measure elapsed time.
Capture and candidate ceilings still apply to the entire current mapping.

Only selected indices are encoded in canonical object order. Repeated flushes
of one commit cannot spend the allowance twice. After a successful local
transport handoff the binding confirms that exact object and tick, clearing
eligibility age without claiming remote delivery. Unsent objects retain their
original priority and are sampled from the next committed state. A role change
revokes only that object's eligibility. Neither ownership transfer nor removal
of an occurrence restores spent byte tokens.
