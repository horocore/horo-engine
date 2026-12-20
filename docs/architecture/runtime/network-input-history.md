# Tick-addressed gameplay input

[NET-005.3](https://github.com/horocore/horo-engine/issues/1144) provides an
opt-in command ledger for the [prediction boundary](multiplayer-replication-architecture.md#prediction-and-reconciliation-boundary).
Hosts link `HoroEngine::NetworkInputHistory` and include
`Horo/Network/NetworkInputHistory.h`. Existing NetworkRuntime callers require
no migration. A non-predicted composition creates no ledger.

## Activation and lifecycle

A host composes one ledger per admitted player stream on the fixed-tick owner
thread. The server grants a fresh non-zero stream ID, first positive simulation
tick, negotiated command schema and window limits. Both endpoints pin the same
session, object occurrence, ownership revision and autonomous peer. Local
connection and admission generations come from each endpoint's active session.
The host supplies current grant evidence for every operation, including the
authenticated caller on packet receipt. It must revoke the ledger at disconnect,
ownership change, object retirement, scene travel, resync or shutdown. A new
activation needs a fresh grant even when the object and connection survive.

An accepted receipt weakly observes the client ledger that retired its prefix.
Moving the ledger preserves that evidence. Calling `Shutdown`, overflowing
the pending window, replacing the ledger or destroying its final owner makes
`AcceptedFor` return false even if the caller kept the old grant. This also
applies while a bound role remains live. Copied tick and correction values
remain readable for historical inspection. Weak references retain only the
lifetime control block after teardown, so the frame array is released immediately.
Rebuild consumers of `NetworkInputHistory` and `NetworkInputAcknowledgement`
together. The wire format is unchanged.

Hosts supporting ownership transfer can use `NetworkInputHistory::CreateBound`
with the same shared role state used at the transfer safe point. A weak
reference to the original role fences input and local ACK evidence after
shutdown, destruction or the first different committed revision. Returning
to the same owner requires a fresh stream even if no input was consumed
during the interim. The first ledger operation after revocation frees the
ring. Staged and cancelled transfers leave it usable. This local guard
does not send a new grant to remote peers. The host must still deliver
the new projection and revoke old admissions on disconnect.

Moving a role stops its source. Replacing a role in place advances a local
storage generation, even when the new binding repeats every original ID.
An attached ledger, its receipts and cached positions cannot follow the
move or revive after replacement. Self-assignment keeps the existing
publication and any staged transition. Counter exhaustion stops the role
instead of wrapping. Rebuild consumers of `ReplicationRoleState` and the
input types together. This generation is never serialized.

Compare cached prediction positions on the role owner thread.
`SameActivation` checks both the ring identity and the live role binding,
including the interval between a committed transfer and the next ledger
operation. Positions retain neither owner. Rebuild consumers embedding
`NetworkPredictionPosition` after this layout change.

Payloads travel inside the host's authenticated, schema-registered message lane.
The host owns caller admission, direction, rate and byte budgets, scheduling and
transport. A packet cannot establish a grant. Gameplay still validates the
semantics of the command before applying any authoritative state change.

## Fixed-tick flow

1. The client records each [GameplayInputFrame](input-architecture.md) from
   the existing builder once, including neutral ticks. Sequence one corresponds
   to the first granted tick. Every successor advances tick and sequence by one.
   A repeated clock projection creates no extra input.
2. The client calls `EncodeBatch` with a pending tick. The result contains that
   tick and as many complete contiguous successors as fit both the caller's
   payload budget and the batch bound. If a single frame cannot fit, the
   destination remains unchanged. The host
   may resend any retained suffix after loss. Encoding and transport success
   release no history.
3. `ReceiveBatch` accepts reordered batches within the forward window. A
   conflicting buffered command, invalid row or overrun rejects the entire
   batch before publication. Exact duplicates and already decided ticks add
   nothing. The server calls `Consume` once for the next scheduled tick.
   Missing input yields a neutral frame and a gap flag. A late packet cannot
   repeat a gameplay edge or rewind that decision.
4. `EncodeAcknowledgement` covers every decision through the most recent
   consumed tick. The latest missing tick persists across receipt loss.
   `Acknowledge` releases only a consistent prefix through an already produced
   tick. It requests correction for a newly acknowledged gap, once per accepted
   prefix. A future receipt cannot release unproduced input. The host owns
   correction and recovery if the clocks cannot converge within the window.

History storage is allocated once for 1–256 consecutive ticks. The same bound
limits pending age in simulation ticks and server lookahead. Each packet has
1–16 commands at most, bounded by the window. Client overflow clears the ledger
and returns `ResyncRequired`. Per [ADR-100](../../adr/100-prediction-capability-tiers-and-determinism-policy.md),
the host discards the candidate and resumes authoritative state until a fresh
stream is acknowledged. No checkpoint, restore or replay owner is created here.

## Payload version 1

All integers and binary32 bit patterns use big-endian byte order. Every payload
starts with 64 bytes in this order.

| Field | Width in bytes |
|---|---:|
| Version, kind (1 batch, 2 receipt) | 1 each |
| Session, authority epoch, object slot | 8 each |
| Object generation | 4 |
| Role revision, autonomous owner, input stream | 8 each |
| Message schema | 2 |
| First granted tick | 8 |

A batch carries its first tick and sequence (8 bytes each), a one-byte count and
17 bytes per frame. Each frame carries finite move X/Y and look X/Y axes with
positive zero as the sole zero encoding. Flag bits 0–4 encode jump pressed,
interact pressed, move down, move pressed and move released. Higher bits must
be zero. Ticks and sequences advance implicitly across rows. The maximum batch
payload is 353 bytes.

A receipt carries the cumulative tick, matching sequence and last missing tick
(8 bytes each, 88 bytes overall). Zero means no missing tick. Both layouts
require exact sizes. Neither accepts counter wrap.

## Canonical prediction checkpoints

[NET-005.4](https://github.com/horocore/horo-engine/issues/1145) adds an optional
native target, `HoroEngine::NetworkPhysicsPrediction`. It adapts the canonical
Physics owner for an independently qualified prediction island consisting of
exactly one private Physics world. The host must validate the complete
[ADR-100](../../adr/100-prediction-capability-tiers-and-determinism-policy.md)
descriptor, determinism profile, schema, role and provider set before opting in.
An unspecified or composite closure is rejected. Games involving Character,
mutable Gameplay state or other providers still require an aggregate owner.
This adapter neither negotiates rollback nor enables it for ordinary sessions.

Create the timeline before the first input, using a shared `CreateBound`
ledger. At each joined post-commit fence, record the input before simulation,
advance the normal world, then call `Capture` before retiring that input.
Reserve the fixed slot array, aggregate payload budget and the Physics owner's
independent snapshot pool, including at least one free scratch slot for
rotation or decoding. Each entry holds an immutable owner lease, its charged
capacity and the SHA-256 of exactly `PhysicsStateSnapshot::Bytes()`. No
simulation pointers or alternative state codec cross the boundary.

Only the latest cumulative receipt accepted by the same live ring can
authorize a correction. The host authenticates the server and its exact
descriptor, object, scene and world mapping independently of the payload
digest. `RestoreCurrent` can publish only at the latest captured input tick.
It rejects a retained older receipt before hashing bytes or reserving a
decode slot. That receipt requires bounded replay. The current path
checks the unchanged live publication, exact compatibility tuple, owner
decode and final publication claim. A successful correction retires the
superseded branch. Earlier ticks need the complete unacknowledged suffix.
A missing checkpoint or exhausted capture budget requires the host to leave
prediction, discard the ledger and request authoritative resynchronization.
Shut down this timeline before retiring its world, changing scenes or
replacing the stream. A fresh activation needs a fresh grant.

## Bounded authoritative replay

[NET-005.5](https://github.com/horocore/horo-engine/issues/1146) supports
same-topology worlds whose complete input mapping produces only the canonical
velocity and wake commands accepted by the Physics replay owner. It must be
a pure projection of the recorded input, independent of speculative state.
The host supplies the exact local command batch in canonical order at
`Capture`. Network checks the publication count and tick, scene and world
keys, then copies the commands into preallocated slots. Command storage costs
`checkpoints * commandsPerTick * sizeof(PhysicsStructuralCommand)` bytes
against the aggregate payload limit. The world independently bounds its
solver, snapshot and staging workspace. A composite game, state-dependent
mapping or replayable external effects need additional owner hooks.

Enable replay only with a qualified fixed quantum, a positive tick bound below
the checkpoint count and an aggregate command allowance. The host supplies a
positive increasing frame ordinal to `Reconcile`. One admitted attempt consumes
that frame, including a cancelled attempt. A duplicate of an already
published correction leaves the frame available for a newer receipt.
No wall clock advances the ledger. The adapter checks the receipt, live
checkpoint, cancellation and payload hash before planning replay. It checks
the entire suffix against the tick and command limits before acquiring a
decoder slot. A full snapshot pool cannot mask a terminal budget decision.
Only a replay that fits proceeds to decoding and compatibility checks.

A receipt through N replays the saved commands from N+1 through the latest
captured M in a private owner candidate. The owner uses its ordinary fixed
steps. One successful publication exposes only M. A subsequent receipt can
reuse remaining command batches and compatibility evidence. Hashes from the
superseded prediction are no longer available for comparison.

A `Published` report identifies the two ticks and actual command count.
`HistoryExpired`, `TickLimit` and `CommandLimit` retire the timeline with zero
replayed commands. The host must discard pending inputs, request full state
and run without prediction until a newly granted stream is ready. A rejected
scope, incompatible state, invalid command or cancellation cannot publish a
partial correction. Persistent incompatibility requires the same downgrade.

### Local convergence check

The [NET-005.10](https://github.com/horocore/horo-engine/issues/1151)
qualification in `HoroNetworkPhysicsPredictionTests` uses separate client
and authority worlds in one native runtime. A deterministic link drops
movement at tick 6 and delays and duplicates the receipt and resend with
jitter. The authority consumes neutral input for tick 6, then the original
commands for 7 and 8. The simulation remains paused while the transport clock
advances. The test verifies different hashes before correction, bounded
retention, one publication and byte-hash equality at tick 8. The host supplies
the confirmed snapshot through a local immutable lease. This exercises
same-build owner replay, without qualifying a state transfer protocol,
different platforms or multi-provider games.

### Correction diagnostics

A host that declares the complete canonical snapshot as a field can supply
`NetworkPhysicsDiagnosticTarget` on either correction path. It binds a local
observer, that field ID, the preceding cumulative sequence and an absolute
error already measured for the confirmed tick in the field's declared unit.
Omit the target when the descriptor has no matching field. The adapter compares
existing SHA-256 values after publication. It skips equal or superseded
predictions. No observer retains the borrowed bytes or checkpoint leases.
A cancelled, rejected or over-budget candidate emits no observation. A stale
debugger or inconsistent sequence cannot change the correction decision.

### Ownership transfer and pool capacity

After a role commit, call `RefreshAuthority` on the owner thread before
activating a successor on the same snapshot pool, even when the previous
player is idle. A committed revision change, destroyed ledger or terminal
stream returns every retained checkpoint and drops the copied command arrays.
The first ordinary owner operation performs the same check. A staged change,
stale packet or foreign-thread probe cannot evict a valid activation.
The successor receives a fresh input grant and cannot inherit a pending
command, ACK or predicted snapshot from the previous owner.
