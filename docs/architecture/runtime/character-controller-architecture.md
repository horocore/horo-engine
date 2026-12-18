# Character Controller Architecture

## Purpose

This document defines Horo Engine's character controller and surface interaction
runtime. It specifies the kinematic character controller, slope and step
handling, moving platforms, physics surface events, and the contract between
animation root motion, gameplay movement, and the physics world.

The goal is to give gameplay systems a stable, deterministic way to move
characters in a physics world without exposing the full complexity of rigid-body
dynamics to every gameplay module.

[ADR-061](../../adr/061-animation-ownership-update-order-and-clock.md) owns the
fixed-tick animation/root-motion ordering and pose handoff. This document owns
movement admission, collision resolution, and the resulting transform.

## Scope

Covered:

- kinematic character controller
- capsule controller geometry and queries
- ground detection and slope handling
- step climbing and step-down behavior
- moving platform attachment and velocity transfer
- surface material detection and events
- integration with animation root motion
- integration with scene runtime and physics world

Not covered:

- AI pathfinding and navigation mesh (see future navigation document)
- vehicle physics
- ragdoll physics (see [Physics Architecture](./physics-architecture.md))
- full gameplay locomotion state machines (gameplay module concern)

## Core Decisions

- The character controller is kinematic. It queries physics and moves by
  explicit position updates, not by simulating a dynamic body.
- The controller owns a single capsule collider used for collision queries.
- Gameplay sets desired velocity; the controller resolves collisions and
  reports the final displacement.
- Slope and step handling are deterministic and configurable per controller.
- Moving platforms transfer velocity and optionally angular velocity to
  standing characters.
- Physics material assets own contact coefficients; downstream application bindings select gameplay, footstep Audio and VFX semantics.
- Root motion from animation may feed into the controller as a delta request,
  but the controller decides the final transform.
- [ADR-089](../../adr/089-character-controller-ownership-implementation-and-update-order.md)
  makes Horo's bounded query/sweep pipeline the semantic implementation. Private
  Jolt narrowphase queries supply collision evidence; no native Character class or
  replaceable backend ABI owns public behavior.
- Each active scene generation owns one `CharacterWorld` paired with its exact
  Physics world/filter/origin generations.
- Character updates exactly once per attempted fixed tick and publishes the
  collision-root transform only with successful tick commit.
- [ADR-090](../../adr/090-character-dynamic-body-visibility-push-and-proxy-policy.md)
  defines explicit `Disabled`, `ObstacleOnly`, `OneWayPush` and
  `BidirectionalProxy` dynamic interaction modes. Character remains root authority
  in every mode; unsupported capability never silently changes the effective mode.
- [ADR-118](../../adr/118-animation-character-and-gameplay-authority-during-cinematics.md)
  keeps Character as collision-root authority during cinematics. Each claimed channel
  is GameplayControlled or CinematicControlled; whole-game pause performs no move.

## Implementation And Ownership

The first `Horo::Character` implementation lives behind `HoroEngine::Physics`.
`CharacterWorld` owns controller slots/state, tick command admission, support
attachments, fixed-capacity query/contact/impulse/event scratch and immutable debug
snapshots for one scene generation. The host publishes it with the exact Physics
world in ADR-087's aggregate scene transaction.

`CharacterWorldSettings` is the single immutable per-scene authority for retained
controller, command, contact, event, query, impulse, diagnostic and debug capacity;
fixed-tick work and scratch ceilings; and optional checkpoint/resimulation budgets.
The host captures its versioned canonical content identity before Character-world
activation. Defaults are deterministic and platform-neutral; renderer or device
selection cannot enlarge them. A live world cannot mutate individual settings:
adopting another snapshot requires complete transactional world replacement.
Capacity or work exhaustion rejects/truncates only through the owning later runtime
contract, preserves the last valid controller state, and reports against these named
limits through structured counters and diagnostics. Per-controller capsule,
locomotion, slope, step and gravity policy remains in
`CharacterControllerDescriptor`.

`CharacterDiagnosticRecord` is the CHR-007.1 backend-neutral projection for
rejected commands, degraded lifecycle, query/solver failures, and exhausted
Character-owned limits. Every record owns a valid controller handle, matching
scene generation, non-zero simulation tick, stable category/code/severity, and a
bounded message. Optional metadata is a closed, ordered, fixed-capacity vocabulary
for the paired Physics world, operation sequence, requested count, and capacity.
Unknown codes, malformed identity/tick evidence, unordered metadata, and oversized
messages fail before publication. When Character wraps a declared Physics error,
the record retains that exact typed Physics code separately; consumers never parse
messages or flatten cause chains to recover the source failure.

Owners maintain one `CharacterDiagnosticRateLimiter` per
controller/category/code stream. The limiter is allocation-free and owner-thread
only, admits a finite number of records per tick, enforces a minimum tick interval,
counts suppressed and out-of-order attempts with saturating counters, and performs
no logging or callback execution. Observability, editor, and debug consumers read
immutable retained records after Character publication; they do not own rate policy
or simulation mutation. `maximumDiagnosticRecords` remains the scene-wide retained
record bound; a retaining layer that reaches it must preserve Character state and
report aggregate drop telemetry rather than allocating or evicting
nondeterministically.

`CharacterMetricCapture` is an optional caller-owned output for one synchronous
fixed-tick attempt. When present, Character counts actual sweep calls, movement
iterations and resolved contacts, records active controller occupancy and
cumulative bounded-storage overflow pressure, and times reached tick phases on
the owner thread. A failed attempt is marked without a publication revision;
invalid pre-admission input leaves an empty capture. With no capture, the tick
does no clock reads or metric publication. Host composition prebinds closed
`subsystem=character` Telemetry series and publishes the detached snapshot only
after the tick returns, with exact world, scene and host revision validation.
The binding closes before the world retires; presentation consumers never borrow
mutable controller records or query adapters.

### Desired-motion producer boundary

`HoroEngine::CharacterInput` owns `Horo/CharacterInput/DesiredMotionAdapter.h`.
It is an explicit downstream integration target depending on Input and Physics;
neither subsystem depends on it or discovers the other. Navigation producers may
translate their own types into `DesiredMotionIntent` through an explicitly granted
`ExternalIntent` principal. No Navigation type enters a Character contract.

The host issues a dedicated `CharacterCapability`, selects the live controller and
principal, and explicitly grants permission (default denied). Gameplay capture
borrows the host-selected router/context after higher-priority input consumers and
before fixed simulation. It retains bounded action evidence, held world-space
velocity and one pending jump edge, not devices or mutable router state. The router
address is retained solely for capture-owner identity; the host closes this adapter
before destroying/replacing the router to exclude address reuse. At load time the
adapter admits at most 512 actions/overrides and 32 effective bindings per selected
action; capture admits at most 64 contexts and 16 current/previous gamepads.

`ConsumeInput` assigns the exact host tick and producer correlation. Presentation
frames with no simulation tick retain pending edges; catch-up ticks retain axes but
consume jump once. Focus or priority loss clears held intent and pending edges even
when the committed presentation frame has not changed. Duplicate captures never
read action edges again. An eligible neutral axis authors a present zero velocity;
an uncaptured/ineligible producer authors absence, not an implicit stop command.
The input basis/speed are finite, admitted host policy, not camera or Navigation
state discovered by Character.

`DesiredMotionFrame` is an immutable fixed-size value carrying exact tick,
correlation, principal, controller and grant generation. Submission and replay use
that value without reading a router; replay requires the same live grant and does
not remap stale identities implicitly. Non-absent frames use the existing
`QueueMovementCommand`, preserving correlation as command sequence. Missing
consumers, wrong principals, late/duplicate commands and revoked grants remain
typed failures. Full/busy admissions retain no hidden backlog and do not advance
the adapter submission watermark, permitting exact caller-owned retry. Absent
frames enqueue nothing but still validate the live capability and advance the
adapter watermark. Simulation advancement and published results remain solely
CharacterWorld/host-owned.

Input context/configuration/assignment replacement closes the adapter's dedicated
grant and clears pending input. Reload prepares a fresh adapter/grant completely
before moving it over the prior owner; failed preparation leaves prior authority
unchanged. Shutdown/destruction revokes before releasing local state; moved-from
owners fail closed. Existing Character command-closure semantics remain unchanged:
revocation discards queued commands before freeze, never rewrites a frozen tick.
A frozen command reserves its sequence against future input until the Scene
owner commits or aborts. An abort releases revoked reservations for retry.
Successful capture/translation/admission adds no heap allocation; creation is
load-time and may throw `std::bad_alloc` without adopting or revoking the caller's
grant. The boundary adds no serialized representation or asset version and changes
no existing Input/Physics public signature; callers opt in through the new owning
target and its staged-header consumer. This is not a cinematic lease arbiter or a
Navigation runtime implementation.

`Create` admits the router through a read-only load-time borrow; later input capture
still requires the mutable router owned by the host. The `const InputRouter *`
parameter replaces the previous mutable-pointer declaration because creation only
reads routing evidence. Existing mutable-router call sites remain source-compatible;
callers taking the function address must update its parameter type and consumers
must rebuild for the changed symbol. Gameplay regression fixtures create through a
const view and then capture through the original mutable router, preserving the
same owner identity. The action binding remains a by-value load-time parameter.

The public lifecycle surfaces are `Horo/Physics/CharacterWorld.h` and the
`HoroPhysicsSceneIntegration` adapter owning the
`Horo/Physics/PhysicsSceneActivation.h` participant. The adapter is the explicit
composition boundary that may depend on both Physics and RuntimeScene; neither
core target reverses the architecture dependency direction. The Physics
runtime issues historically monotonic world identities, so recreating a participant
cannot reuse one. The application-owned activation authority supplies a coherent
collision-filter and local-origin generation snapshot for each candidate. Physics
revalidates that evidence immediately before publication. Character issues its own
never-reused process-local world identity while preparing the bounded slot table.
`RuntimeSceneService` owns one aggregate of the detached Scene and fully finalized
participant candidates. After all fallible preparation and evidence validation
succeeds, one no-fail aggregate ownership switch publishes it; failure retires only
the candidate and leaves the old aggregate visible. `Shutdown` is idempotent, drains
every owned controller record, and runs before the paired Physics world is retired.
Slot reuse advances a non-wrapping generation; exhausted slots are retired instead
of allowing an older handle to alias a replacement. Active controller creation and
destruction remain rejected until their structural safe-point command payloads are
defined; CHR-001.4 supplies the separate bounded movement-command pipeline.

The Horo algorithm performs bounded overlap recovery, support classification,
platform carry, capsule sweep/slide, guarded step-up/forward/down, vertical motion,
ground snap and contact canonicalization. It borrows one read-only world/tick-
affine `CharacterPhysicsQueryContext`; the private adapter maps Horo queries and
staged impulses to Jolt. It never mutates bodies from a native collector.

`JPH::Character` and `JPH::CharacterVirtual` are not state or behavior authorities.
There is no public backend selector. Replacing the private Physics query adapter
must pass the same Horo golden, determinism and performance qualification.

## Canonical State, Checkpoint And Restore

[ADR-092](../../adr/092-character-controller-determinism-and-state-composition.md)
defines `CanonicalCharacterStateV1` and `CharacterStateCodecV1` as the only state
that may resume Character simulation. Save, replay and future networking consume
that shared typed model/codec; transport/envelope policy cannot create another
authoritative field set.

The canonical world header binds the committed tick, scene/structural revision,
paired Physics checkpoint, determinism fingerprint, exact world-origin state,
collision/profile revisions and command protocol. Ordered controller records contain
only resume-required semantic state:

- stable authored controller binding, descriptor/profile revisions and state
  sequence;
- global collision root, up/heading, achieved and gravity/free-fall velocity;
- stance/geometry transition continuation and fixed-point remainders;
- grounding/support attachment, resolved surface and platform carry evidence;
- command/root-motion/teleport/stance/fact watermarks;
- pending transfer velocity and ADR-090 dynamic reaction;
- any versioned algorithm remainder or named Character-owned random stream.

Native handles/proxies/manifolds/query caches, scratch, candidate state, immutable
descriptor duplicates, published output payloads, presentation/pose/debug state and
foreign Gameplay/Animation/Network history are excluded. Derived private state is
rebuilt against a detached Physics candidate.

SHA-256 over domain-separated canonical bytes is the exact determinism authority.
Field-specific numeric tolerances are diagnostic only and cannot accept restore or
make a failed exact comparison pass. Capture takes one aggregate committed
Scene/Physics/Character cut. Restore validates and publishes that complete candidate
atomically; standalone or partial Character restore is forbidden.

### Portable Character continuation

`CaptureCharacterState` projects committed controller records at a joined
barrier. It releases the owner locks before encoding. Portable captures work
with replay history disabled, consume no checkpoint slots and leave queued
input untouched. The host supplies the exact authored roster and stable Physics body
and shape mappings. Capture validates the controller generations and the
Physics and Character ticks. It emits only stable identities. The global
position is the exact origin in millimeters plus the binary32 local offset.
This preserves sub-millimeter positions without rounding the local root.
The current algorithm changes stance immediately. Only a custom capsule
stores dimensions. Scene-only motion can advance the movement result while
the producer command sequence remains unchanged.

`CharacterStateCodecV1` uses little-endian HCHR records. The header includes
the paired Physics payload hash and the host's determinism fingerprint.
Each row has a length, an ordered object/component identity and optional
support and platform fields. SHA-256 covers the ordered length/digest table
and the domain-separated world. The decoder requires an independently
selected header and the entire destination roster. It rejects noncanonical
float encodings, incomplete rows, excess bytes and unknown versions.
The default budget is 4,096 controllers and 2 MiB. The codec also enforces
an absolute ceiling of 65,536 controllers.

A participating host registers `CharacterStateSaveDescriptor` after the
Physics state participant. At the owner barrier, `CaptureJoined` acquires
one native Physics snapshot, binds its digest and build fingerprint to the
portable roster, and returns both payloads together. The host supplies its
content profile and the stable bindings. A rejected projection releases the
private solver slot. The adapter verifies the pinned lease, barrier
and structural revision and copies the same payload available to Network.
The owner supplies a private prepared world and freshly resolved support
evidence to `CharacterStateSaveAdapter::PrepareRestore` after reconstructing
Physics. This requires a spare capture slot in the detached solver. The
adapter checks the committed tick and SHA-256 of the entire reconstructed
snapshot against the paired record before calling `PreparePortableRestore`.
An exhausted slot budget or mismatch aborts staging. A blocked
capsule, stale support or missing descriptor rejects the candidate. A load
preserves the teleport watermark and discards queued commands. It never
issues a synthetic teleport or replays a movement event. The returned
world remains prepared until the aggregate owner activates it.

The Editor Play Physics-only archive path still rejects a populated Character
owner. It cannot safely accept a Character scene until the host supplies the
joined roster, bindings and publication transaction.

Bounded full/delta history may retain canonical bytes and hashes. The resimulation
coordinator separately owns complete ordered producer command histories and replays
the ordinary fixed-tick pipeline. History exhaustion or missing input ends the
rewind horizon explicitly.

The Scene coordinator can reserve a process-local `CharacterMovementJournal`
before the first frame. Frame count and total command storage are bounded
independently by the world's captured command capacity. `Record` copies the
complete next movement frame, including replacements and explicit empty ticks.
It orders by controller and sequence and checks continuity from each committed
watermark. Sparse or duplicate sequences fail recording even when ordinary
live input could replace an earlier intent. A rejected frame consumes no slot.

For reapplication the coordinator supplies the journal to the ordinary
`CharacterSceneFixedAccess::Stage` transaction. The exact owner, Physics
revision, tick, quantum and controller generations must match. The owner discards revoked
producer requests under the queue lock before checking for competing input.
Any remaining live command rejects the attempt. During replay the producer fence covers all
ticks until commit or abort. External Physics queries, platform targets,
teleports and Animation packets remain separately coordinated inputs.
The journal holds no producer callbacks or borrowed requests. It grants no
permission to revive revoked clients, reconstruct a different world or
restore a standalone Character checkpoint.

For a fixed Physics query publication, the host may instead reserve
`PrepareSpawnReplay` at tick zero with history explicitly enabled. The
reservation includes the authored descriptors, initial poses, frame table
and command storage in the retained byte limit. Frame count also obeys
the checkpoint count limit. `ReplayFromSpawn` accepts a complete prefix up
to the configured resimulation tick limit and the source's completed tick.
It spawns a fresh private Character generation, checks initial placement,
remaps every source handle and executes the ordinary fixed-step solver.
The temporary world uses the captured world capacities and per-tick work
limits. Cancellation or an invalid frame discards all candidate output.
Only terminal observations keyed to the source roster leave the operation.

Before replay, revalidate every controller in the original roster, including
those without movement commands. A reserved teleport prevents a stable
read. A committed teleport makes every prefix unsupported because the
controller retains only the latest teleport tick. Earlier teleports may
have changed an earlier prefix. A cancelled request or a failed clearance
check leaves the committed movement history eligible.

This profile evaluates recorded movement against one unchanged Physics view.
The host supplies all motion through those commands. External teleports,
changing Physics publications, independent platform targets, peer clipping,
pushes and external Animation streams require their own histories and fall
outside this profile. It does not install state, restore an arbitrary
checkpoint or publish events into the live world.

For an unchanged solver publication the Scene owner may capture a V1
in-process continuation with `CharacterSceneFixedAccess::CaptureCheckpoint`.
Capture and restore run at an idle owner fence with history enabled. Live
checkpoints from that owner share its checkpoint count and payload byte
limits. Each retains one Physics query grant and the original cancellation
fences for queued movement. Capture excludes already revoked requests from
the retained payload and byte budget without draining the live queue.
Releasing the final copy frees the grant and
makes its budget reusable on the next capture.

`RestoreCheckpoint` requires the original active Character owner and the
same runtime, solver generation, query publication, filter and origin.
Reset revokes the grant even when numeric IDs and revisions repeat.
Every retained moving base must resolve to its sampled shape, motion type
and pose. Predicted bases that have not been published are ineligible.

The result owns a detached active world and a source-to-candidate handle
table in source slot order. Committed pose, gravity and achieved velocity,
effective capsule, stance, ground and platform evidence, command and root
motion watermarks and still-authorized queued requests continue together.
Cancellation, budget failure or an invalid member discards the candidate.
The source stays live. New producer capabilities, diagnostics and event
delivery start independently. The Scene owner retains responsibility for
publication. This path supplies no disk or network encoding and grants no
permission to replace the live Physics world independently.

`ReplayFromCheckpoint` advances a detached continuation through a contiguous
movement journal. Capture before admitting that tick's inputs. The first
record must address exactly the tick following capture. An empty tick
consumes one unit of the resimulation limit. The limit applies to the
distance from the checkpoint, including the requested terminal tick.
The source must already have completed that tick. A retained queue, a
subsequent teleport, an incompatible roster or a changed Physics view
prevents replay. The same movement-only constraints as spawn replay apply.
A failed attempt publishes neither a partial candidate nor live events.

[ADR-100](../../adr/100-prediction-capability-tiers-and-determinism-policy.md)
uses this contract only for an explicitly admitted `RollbackResimulation` provider
closure. `NonPredicted` and `LocalPrediction` do not construct Character checkpoint
history merely because a client is autonomous. Network rollback must pair Character
with the exact Physics/world checkpoint and all other participating providers; it
cannot restore a standalone Character blob or a network-specific field subset.

## Character Controller Component

`Horo::Character::CharacterControllerDescriptor` is the exact inert live creation
contract. It binds typed capsule geometry, root/up/gravity, canonical collision
profile/query-channel filtering, fallback material and a fixed contact budget to one
scene, Character-world and Physics-world generation. Pure validation proves
representation and owner-generation consistency without allocating a controller or
proving registry liveness; the CHR-001.3 world manager owns slot admission and stale
generation checks.

The component attaches to a scene object. While active, `CharacterWorld` owns the
authoritative collision-root position, capsule up basis and heading. Scene Transform
is the committed projection; arbitrary systems do not write it. Gameplay owns
desired heading, Animation owns root-motion rotation/visual pose and Physics owns
platform motion evidence under ADR-089.

[ADR-161](../../adr/161-xr-interaction-runtime-ui-locomotion-and-accessibility-ownership.md)
applies this authority to XR. Gameplay converts routed XR actions and tracking-space
evidence into tick-assigned movement, turn or teleport intents. Character validates
collision/clearance and owns the committed root; Camera motion, room-scale head motion,
recenter and raw XR poses cannot write it. An optional body-follow policy produces a
future Character intent rather than a render-frame Transform update.

## Update Order

```text
Attempted Fixed Tick
  Gameplay/AI/Nav stage movement, facing, animation parameters and platform targets
  Animation evaluates and stages the exact tick's root-motion request
  Physics freezes the Character query/platform-motion snapshot
  Character applies platform carry and resolves intent/root motion with Horo sweeps
  Physics applies staged commands and steps once
  Physics publishes rigid-body/contact/platform results
  Character finalizes support and the authoritative collision-root transform
  Post-Physics animation pose override/finalization runs
  Tick commit publishes Physics, Character, transforms, poses and events atomically
```

For a direct `CharacterWorld::AdvanceFixedTick`, the freeze and movement
observers see the previous committed controller transforms and locomotion.
The owner commits records, event evidence and the completed tick marker
under the same registry and publication locks before invoking the final
observer. No observer runs under those locks. A shutdown requested during
movement observation prevents publication of that step.


The controller moves once after animation root motion/query evidence is staged and
before each Physics fixed step. Post-Physics Character work finalizes support and
publication only; it never performs a hidden second move. Catch-up repeats the
complete sequence and never reuses or accumulates a render-frame root delta.

## Collision And Visual Orientation

`CharacterWorld` owns a finite unit capsule up basis and collision heading twist.
Gameplay owns optional absolute desired heading. Animation owns local root-motion
rotation and visual pose. Physics owns platform angular evidence. Presentation owns
visual lean/aim overlays.

Character applies optional platform twist about its up basis, then an explicit
Gameplay desired heading, then admitted root-motion twist. Root `Override` ignores
Gameplay desired heading for that tick and applies root twist to the carried
heading. Root translation uses the pre-root heading. Platform tilt and root/visual
pitch or roll never rotate the capsule; changing the up basis is a typed safe-point
command with clearance validation.

## Cinematic Control Arbitration

Before a sequence starts, the application requests generation-scoped Character
claims for translation, heading, stance/jump or a separately admitted teleport
capability. Required conflicts fail aggregate player activation; optional tracks
disable visibly. The resulting per-tick authority snapshot selects exactly one source
for each claimed channel:

- `GameplayControlled` consumes the ordinary Gameplay/AI command and configured
  Animation root-motion policy; or
- `CinematicControlled` consumes the ADR-117-selected cinematic command and returns
  `SuppressedByCinematic` for ordinary commands targeting the same channel.

Suppressed movement, heading, jump, stance and actions are not queued for replay after
the claim releases. Unclaimed channels remain accepted. The baseline does not sum
gameplay and cinematic displacement; a future cooperative mode must be an explicit
Character-owned reducer with its own collision/timing contract.

A cinematic command carries exact scene/controller/player/tick/generation/order
identity and no caller-selected delta or native body handle. Character performs the
same platform carry, root-motion composition, bounded Horo sweeps, collision/dynamic
interaction and Physics command staging used by gameplay. Cinematic Runtime never
writes Scene Transform or bypasses the controller with a visual-root value.

Host gameplay pause produces no Character tick or movement. Collision-aware cutscene
movement therefore keeps simulation running and suppresses selected Gameplay/AI
control through owner leases. Presentation pose motion while paused cannot update the
capsule, accumulate root motion or become a resume-time catch-up displacement.

## Movement Resolution

### Input

`Horo::Character::CharacterMovementRequest` owns an exact tick and producer
sequence, generation-checked controller identity, explicit optional desired velocity
and heading, jump intent and typed stance intent. It contains no caller delta time.

`CharacterWorld::QueueMovementCommand` copies requests into storage reserved by the
immutable world settings. Producers use non-blocking admission: contention returns
`RejectedBusy`, exhaustion returns `RejectedFull`, and neither path mutates controller
state. Admission reserves both a queue slot and a slot in the requested tick's
command scratch. Replacements each occupy a slot until freeze. Revoked requests
release their reservation before a producer retries. A full tick can refuse
a command while a later tick still admits work. The producer retains a
refused request and its sequence.
Exact duplicate controller/tick/sequence positions, stale producer sequences,
and commands for a closed tick fail during admission with
`character.command.order_invalid`. Queued sequences for one controller must increase
across future ticks, independent of producer arrival order. Before movement, the owner
thread freezes the eligible frame and orders it by tick, stable controller handle and
sequence. A greater sequence for the same controller and tick replaces the earlier
intent; only the final replacement executes. A controller with no command performs
no movement for that tick, and an earlier intent is never replayed. The world itself
must advance through consecutive ticks, so a skipped attempted tick is an explicit
order error rather than an inferred catch-up policy.

The controller consumes `FixedStepContext::fixedDelta`; callers cannot provide a
different delta. Desired translation/facing use explicit presence and root-motion
composition modes, not zero-vector/epsilon inference.

### Output

`Horo::Character::CharacterMovementResult` owns fixed-capacity ordered contacts,
typed collision flags, achieved motion and optional grounded-surface evidence for
one committed tick. Its active contact prefix is bounded by the descriptor and the
absolute inline ceiling; truncation is explicit and no result path allocates a
contact vector. Later world publication may expose immutable borrowed generations,
but it cannot change this payload's validation semantics.

### Collision Pass

The controller resolves movement in passes:

1. **Ground detection** — cast a sphere/capsule probe downward to find standing
   surface.
2. **Step up** — if blocked by a vertical obstacle within `stepOffset`, attempt
   to step onto it.
3. **Horizontal movement** — sweep the capsule along desired horizontal velocity,
   slide against obstacles.
4. **Vertical movement** — apply gravity and jump velocity, sweep vertically.
5. **Step down** — after horizontal movement, snap to ground if within step
   offset.
6. **Surface material query** — read surface material from touched colliders.

All sweeps use the physics query API, not direct transform mutation.

### Geometric Robustness (CHR-002.6)

The ordinary fixed-tick pipeline uses continuous whole-capsule casts, including for
thin obstacles: it does not sample only endpoints or replace collision with a center
ray. Every negative approach to a blocking normal participates, including grazing
approaches below the old `0.00001` normal threshold. Travel stops at the nearest
cast boundary minus skin; each subsequent projected displacement is cast again.
Only complete, finite, generation-valid query inventories authorize movement.
Truncated sweeps fail with `CapacityExceeded` before candidate publication because
the omitted evidence cannot be assumed farther away. Contact presentation may still
truncate independently; it does not remove solver constraints.

Each attempted movement owns at most 32 distinct blocking normals across its
successive casts. Exact duplicates from coplanar seams share one constraint. Existing
slope/step policy runs first, then a bounded feasible-cone projection preserves valid
face or two-plane crease travel without scaling clipped movement back through a wall.
Candidate enumeration is canonical: at most 32 face and 496 pair candidates, each
checked against at most 32 normals. Closed corners stop; a feasible crease is not
collapsed merely because sequential projections conflict. The set is tick-local
scratch, not retained contacts, another state authority or a per-frame allocation.

The admitted speed envelope is `length(desiredVelocity) * fixedDelta <=
maximumDisplacementMetersPerTick` (default 128 m); a 60-Hz tick therefore permits
at most 7680 m/s of requested vector magnitude before other Physics scale limits.
This is a safety ceiling, not recommended locomotion tuning. Non-finite or excessive
intent fails before movement queries. Gravity travel and the final combined motion
must also satisfy the existing envelope. Continuous evidence must come from the
captured coherent Physics snapshot; this does not infer future obstacle motion or
replace Physics rigid-body CCD.

The immutable world movement-iteration limit (default 8) is shared by commanded
travel, gravity and steep sliding. If further travel cannot be cast within that
limit, the result retains only already checked travel and publishes
`CharacterMovementTermination::IterationLimit`. Constraint storage exhaustion
likewise discards unswept travel and publishes `ConstraintLimit`. Both reset unswept
gravity continuation rather than accumulating pressure behind the stop. Complete
resolution reports `Complete`; reaching a limit with no remaining travel is not
exhaustion. These closed, controller/tick-correlated result values are owned solver
diagnostics, distinct from contact truncation. Ground classification still uses its
own budgeted cast at the checked pose. Query-budget exhaustion, malformed evidence,
provider failure or lifecycle retirement continues to abort the whole candidate
tick and preserves all committed controller state.

Migration: the existing Physics-owned movement result appends the termination
diagnostic and rejects unknown discriminants or nonzero gravity continuation on a
limited result. Custom sweep adapters must no longer
return truncated inventories as successful travel evidence. In-process consumers
rebuild; no additional public header, target dependency, serialized schema or native
controller authority is introduced. This changes the prior exhausted-gravity/slide
iteration failure into a successful conservative pose plus diagnostic, without
weakening query failure, rollback or geometric admission. Unit fixed-tick oracles
and canonical Physics/Gameplay/Scene cases qualify corners, grazing casts, coplanar
seams, high-speed thin boxes, valid final capsule clearance and limit diagnostics.

## Ground Detection

Ground detection determines whether the character is standing on a surface.

Rules:

- a downward sweep within `skinWidth + smallEpsilon` must hit a surface
- the hit normal must point above the controller's horizontal plane and its
  angle from the descriptor's `up` must satisfy the configured slope limit
- the hit collider must be on the ground collision layer
- dynamic bodies do not count as ground unless configured

If no valid ground is found, the character is airborne.

## Slope Handling

Slopes within `slopeLimitDegrees` are walkable. Slopes above the limit block
movement unless the character is sliding down.

The runtime descriptor owns `preserveHorizontalSpeedOnSlopes` (default true)
and typed `CharacterSteepSlopePolicy::{Stop, Slide}` (default Stop). Walkable
blocking normals lift remaining displacement along the descriptor's `up` axis,
preserving its entire horizontal vector rather than normalizing an orthogonal
projection. Golden ramp qualification allows 0.001 m/s error in each horizontal
velocity component, including the exact slope-limit boundary. Ground selection,
step admission, event classification and result validation share a 0.001 degree
angular tolerance. The angle uses the cross product magnitude and dot product
with `atan2`, preserving shallow slopes when the dot product rounds to one.
The tolerance cannot turn a vertical wall into supporting ground. Normals with
an up component of 0.00001 or less never enter the division used by ramp lifting.

Non-walkable upward-facing normals remove horizontal motion into the steep face
before resolving any downward component. This cannot create ascent from horizontal
intent; contour and downhill travel remain available. Conflicting simultaneous
planes fail closed when a later projection violates an earlier blocking plane.
No speed restoration scales a wall-clipped vector back through an obstacle.

A capsule's low contact point on a walkable plane is not by itself a stair.
Before applying rejected-step ascent clipping, the runtime may certify continuous
support with one budgeted downward cast from the current collision root. Every
nearest low blocking contact must match the closest touching walkable support's
body, shape, subshape, normal and plane. The entire remaining displacement is then projected onto that slope and
re-swept before any travel commits, preserving horizontal speed and initial
clearance even when its elevation change exceeds the authored stair-height limit.
Different normals, offset planes or foreign surfaces still require the complete
step path; query errors, malformed evidence and exhausted capacity roll back the
candidate tick.

Stop adds no automatic surface drift. Slide uses the committed Character-owned
`gravityVelocityMetersPerSecond` from the locomotion snapshot, distinct from
caller-owned desired velocity and displacement-derived achieved velocity. It
projects prior gravity velocity and descriptor gravity onto the steep face,
computes `nextVelocity = priorVelocity + tangentGravity * fixedDelta`, and sweeps
`0.5 * (priorVelocity + nextVelocity) * fixedDelta`. Repeated ticks retain actual
acceleration; unobstructed planar reference cases agree across equal-duration
fixed-tick partitions within 0.00001 m and 0.00001 m/s. This continuation is
observable, finite-validated, staged with the movement result and committed only
with the whole tick, following ADR-092. It introduces no separate slide accumulator.

Slide starts only when the nearest downward blocking evidence is steep and within
skin width. Upward tangent gravity cannot produce a climb. Any blocking slide sweep resets gravity continuation, so obstructed displacement
cannot accumulate pressure independently of the contact-retention capacity. Motion
still slides against the canonical blocking normals. Continuation also resets on
walkable support, Stop, and teleport. Failed ticks preserve the prior snapshot and
continuation. Leaving steep support carries that same velocity into free flight;
changing capsule geometry alone cannot cancel airborne velocity.

Slide displacement uses the same collision sweeps and remaining movement-iteration
budget, including for sub-minimum ordinary movement distances. Zero ordinary
movement consumes no movement iteration. A required slide with no remaining
movement iterations retains the checked pose and publishes `IterationLimit`,
with no unswept gravity continuation. The shared query budget includes both support
probes. A steep surface does not publish grounded or
platform support, and the reducer never snaps through the nearest steep face to a
deeper walkable surface. Failed queries or shutdown discard all candidate motion
before publication.

## Jump And Airborne Resolution (CHR-002.5)

`jumpSpeedMetersPerSecond` is finite and nonnegative; zero disables jumping. A
jump command consumes only the previous committed grounded state. Its accepted
impulse replaces the Character continuation with `up * jumpSpeedMetersPerSecond`;
subsequent airborne commands cannot reapply it. Producers submit discrete jump
intent; a command on a later grounded tick is a new jump. Spawn first establishes
support through the ordinary bounded ground query. Desired gameplay velocity
remains separate from Character-owned gravity velocity.

Ordinary movement and support classification run first. If no walkable or steep
support remains, the remaining shared movement-iteration budget resolves
`nextVelocity = priorVelocity + gravity * fixedDelta` and
`0.5 * (priorVelocity + nextVelocity) * fixedDelta`. Gravity travel is resolved even
below the ordinary intent threshold. Upward continuation suppresses downward snap;
airborne landing probes use skin-width reach rather than step-height reach. The
initial spawn support probe retains ordinary ground acquisition reach. Ceiling
collision removes only continuation into each canonical blocking normal, retaining
tangent velocity; conflicting corner constraints fail closed. Landing resets the
continuation. Steep slide retains its established bounded obstructed-slide policy
and does not integrate a second gravity phase during the same tick.

The committed result owns `jumpApplied` and the closed `CharacterGroundTransition`
value (`None`, `LeftGround`, `Landed`). The world derives exactly one transition
from previous and candidate grounded states. Repeated support contacts produce
`None`; failed query, capacity exhaustion and shutdown publish no candidate fact.
Consumers identify facts by controller/tick/sequence and consume each committed
result once. No callback or render frame can independently emit a landing.
Consecutive fixed ticks consume their exact admitted command frames; a tick with
no command continues to preserve its prior controller snapshot as specified above.

Migration: controller descriptor and movement result grow appended fields owned by
`HoroEngine::Physics` in the existing header registry. In-process Physics consumers
must rebuild; no new header or dependency is published. Custom movement-result
providers may retain `None`; CharacterWorld owns transition derivation. Native
Physics/Scene/Gameplay consumers and the public-header consumer cover the appended
fields. Actual capsule changes now preserve airborne continuation; teleport remains
the explicit reset boundary. There is no additional velocity accumulator or state
codec authority.

## Step Handling

Step climbing:

- detect obstacle in movement direction
- test whether the top of the obstacle is within `stepOffset`
- move the capsule up by step height
- sweep horizontally
- step down onto the new surface

Step down:

- after horizontal movement, sweep down by `stepOffset`
- if a valid ground is found, snap to it
- preserve momentum if the drop is significant

Character setup, including disabled components, and resident controller admission
require a finite ground probe distance. The shared `CharacterGroundProbeDistance`
in `CharacterPolicies.h` adds step height, skin width twice and the support
tolerance of 0.00001 m in that order using binary32. The downward sweep uses
the same calculation. Existing scenes whose extreme values overflow the probe
must reduce step height or skin width before activation. The schema and struct
layout are unchanged. Rebuild PhysicsModel, Physics and dependent Scene and
editor consumers when adopting the new inline helper.

The CHR-002.4 implementation uses `maximumStepHeightMeters` as the maximum
physical rise and downward snap, excluding the maintained skin gap. A zero limit
disables ascent and drop snapping while retaining touching-floor classification.
A blocked lower-capsule contact first verifies touching walkable support, then
casts upward, forward and downward. Eligibility covers the authored maximum rise
as well as the lower hemisphere; the final actual surface elevation still must fit
the height limit. A rounded capsule edge can certify the nearest contact against a
walkable point no farther than one capsule radius ahead only if a bounded forward
cast is clear and the point has the same body, shape, subshape and surface plane.
Lookahead supplies only that plane normal; it never extends the requested horizontal
endpoint or changes the actual contact point/distance. Missing, steep, foreign or
non-coplanar support rejects the step. A complete step already owns its checked
support, so ordinary post-movement snap cannot overwrite it with the rounded-edge
collision normal. The complete actual landing capsule must pass overlap clearance. Rejected candidates leave ordinary movement
unchanged; rounded lower contacts cannot manufacture uphill projection after a
failed step. All casts and clearance probes consume the shared fixed-tick query
budget and propagate malformed evidence, capacity and lifecycle failure before
publication. No native Character controller or unbounded retry participates.

Step behavior is configurable:

- `maxStepHeight`
- `minStepDepth`
- `stepSpeed` — how fast the character visually ascends

## Moving Platforms

When the character is grounded on a moving platform, the controller must track
the platform's transform and velocity.

```cpp
struct MovingPlatformAttachment {
    PhysicsBodyId platformBody;
    Transform localTransformOnPlatform;
    Vec3 platformLinearVelocity;
    Vec3 platformAngularVelocity;
};
```

Rules:

- attachment is established on ground contact with a platform body
- local offset is stored in platform space
- on the next attempted fixed tick, stage-3 evidence supplies the admitted
  kinematic target or committed dynamic point velocity
- platform carry is swept before the character's own movement
- full platform rotation transports the attachment point; only twist about the
  Character-owned up basis affects heading when explicitly enabled
- the final post-Physics platform result updates next-tick attachment evidence and
  never causes a hidden second move in the current tick
- detachment happens when the character leaves the platform, becomes airborne, or
  is teleported

The implemented fixed-tick seam accepts a bounded borrowed `platformTargets` span of
already-admitted `PhysicsKinematicTargetCommand` values. The host supplies its frozen
stage-3 inventory for the exact scene/world/tick; Character rejects duplicates,
foreign generations, invalid poses and capacity overflow before consuming commands.
A kinematic body without a new target remains at its captured pose. The Physics query
adapter copies completed-snapshot linear/angular velocity for admitted dynamic carry;
Character predicts exactly one fixed quantum. Neither path reads presentation poses.

A prepared moving support also stages one owned `PhysicsQueryBodyPoseFrame`: its
captured source pose and publication, exact body/shape generations, predicted pose
and consuming tick. The same frame reaches every carry, shape-clearance, intent,
step and ground capsule query. Only the carry-phase copy selects typed `CoMovingCarry`
participation to omit its own transport support; unrelated obstacles and the original
exclusion remain effective. All later probes use `PredictedPose` participation.
A simultaneous stance or explicit shape change first retains captured-start clearance,
then also checks the bottom-preserving transported endpoint against the predicted
frame. Both must admit the new geometry; its actual carry remains swept against
unrelated obstacles. This prevents a rising support from falsely blocking the old
root while preserving an old ceiling or a blocked destination.
The canonical adapter queries that body privately at
the predicted pose while unrelated obstacles retain captured poses; native transforms
and publications remain unchanged. Custom providers must explicitly advertise
`PredictedBodyPose` and honor both overlap and sweep frames. Captured-only providers
fail closed before carry. This extends resident Physics query admission under the
installed Project collision schema; see the Physics architecture migration contract.

Carry shares the ordinary query/iteration budget and is swept before desired motion.
`platformCarriedDisplacement` records checked travel, while total achieved velocity
continues to include carry and intent. Blocked carry detaches with
`platformCarryRejected`; failed queries roll back the whole staged tick. The staged
attachment uses the predicted target frame so the next tick cannot replay the same
motion. Capsule up remains fixed; `inheritPlatformHeading` admits only twist about up.

`platformLeaveVelocity` explicitly selects `None`, body `Linear`, or full attachment
`Point` velocity. A jump transfers it before free-flight integration; walk-off and
`detachPlatformRequested` record it once in committed free-flight continuation for
the next quantum. Point transfer uses the transported attachment for jump, the actual
post-intent position for walk-off, and the start-of-tick point for explicit detach
(which skips carry). Rejected carry is known before any transfer can enter free-flight
displacement or continuation. No later airborne tick repeats that transfer. Stale bindings,
blocked carry and teleport do not invent departure velocity. Teleport clears the
attachment and continuation through the existing placement lifecycle.

If the captured support moves the stored local root beyond the per-tick displacement
limit, or a kinematic target translates farther than that limit from its captured
pose, the old binding is stale. Check each segment before deriving departure velocity,
even when the two motions cancel. The same binding can be acquired again on a later
tick. A different valid support can be acquired immediately. A mismatched origin
generation rejects the tick before the support read and preserves committed state.

The internal `CharacterSceneFixedAccess::Rebase` hook handles the Character
participant of a joined origin shift. The host must fence readers and command
production and provide the matching shifted Physics view. The hook requires the
exact pre-shift descriptor and completed publication, a newer origin and Physics
revision, no queued input and a fully spawned roster. It validates every translated
root and attachment before changing any slot. Subtract the same delta from roots,
active contacts, ground points, sampled support poses, retained event points and
debug probe origins. Local attachment frames, velocities, source stamps, authored
spawn defaults and simulation tick remain unchanged. The next movement checks
the actual support generation and reports a stale or vanished base before carry.
The hook does not shift live solver bodies or schedule a streaming transaction.

This adds Horo-only data to existing Character contracts. Existing aggregate callers
keep their default no-transfer policy; hosts supplying kinematic motion must forward
the same admitted target inventory to Character and Physics. There is no second
platform simulation owner or post-Physics corrective movement.

[ADR-108](../../adr/108-dynamic-overlay-carving-and-tile-rebuild-policy.md)
keeps moving-platform motion and attachment under Character/Physics authority.
Navigation may expose a stable timed or conditional link for a platform transfer,
but the 1.0 baseline does not continuously move or rebuild grounded NavMesh with
the platform. When transfer conditions cannot be proven, the link remains
unavailable and the dynamic-change outcome is typed rather than inferred from
render or Physics transforms.

## Surface Materials

[ADR-181](../../adr/181-physics-material-surface-and-cross-system-identity.md)
separates physical coefficients from optional gameplay surface identity. A
collider/shape material slot binds a physical material asset and may separately
bind a project `SurfaceMaterialId`. Mesh and compound subshapes preserve their
authored slot mapping. The surface catalog carries no friction, sound or VFX
asset; application/Gameplay binding assets select optional consumer cues from
the committed semantic surface. A physical asset can serve several surfaces,
and several physical assets can share a surface.

### Implemented physical evidence contract

`CharacterSweepHit` consumes the existing Physics-owned `PhysicsQueryMaterial`
asset UUID, exact asset generation and authored material slot. It also copies the
optional authored `PhysicsShapeSubresourceId`; native child indexes never escape
Physics. Selected ground evidence and retained contacts preserve those values,
body/shape world and slot generations, and `CharacterMaterialSource`:

- `Query` means the Physics adapter supplied the physical binding.
- `DescriptorFallback` means the binding was absent and Character used the
  admitted descriptor's exact physical fallback. It does not claim that the
  collider owns that binding or that a semantic surface was resolved.

Invalid present material/child identities fail the whole tick before publication;
absence alone does not. Ground selection includes authored child identity in its
canonical ordering. Contact reduction distinguishes children of the same shape.
No support clears all ground references, point and provenance. The selected
support point is retained independently of the bounded contact prefix.

`BuildCharacterGroundSurfaceFact` validates a copied committed locomotion snapshot
against its captured descriptor, then projects selected support into one bounded
owned fact. It preserves scene/controller/world, tick, command sequence, state
revision and transform publication revision. Airborne snapshots produce no fact.
The projection accesses no live world, material registry or consumer and can run
on copied snapshots after shutdown. It does not generate transition cadence or
Animation markers; those adapters consume the fact at their owning boundaries.
The existing bounded internal event storage retains the same enriched contact
identity and rejects malformed child/provenance evidence.

Missing or deleted physical bindings in a new valid Physics query use the explicit
fallback; existing copied facts retain their original UUID/generation/slot.
An old fact never resolves implicitly to the latest material revision. Reload
publishes a new complete world/mapping at the Physics safe point, and consumers
must fence old world generations. Missing/deleted downstream bindings, failed
optional consumers, consumer reload and shutdown suppress presentation without
feeding back into Character movement or rewriting historical facts.

The immutable Physics `SurfaceCatalogSnapshot` and `PhysicsSurfaceWorldBinding`
now provide the separate semantic identity, catalogue revision/fingerprint and
mapping generation. Character retains that exact world capture. Query evidence
must match it before any candidate is committed. Physical-only hits may use the
explicit catalog-valid controller `defaultSurface`; an absent component value
inherits only the captured Project default. These two semantic origins are
`Query` and `DescriptorDefault`, independent of physical material provenance.
A present invalid or unregistered default is rejected, never silently inherited.
Legacy empty catalogue/no default keeps physical movement available and reports
`CharacterSurfaceAvailability::Unavailable`. No physical ID, coefficient or name
is converted into a semantic surface.

The source field `characterController.collision.defaultSurface` is an optional
strict canonical UUID string in Character component schema 1 under the 0.3
persistent contract. Absence remains absent through source round trips; `null`,
wrong types and invalid IDs fail parsing. Runtime catalogue/mapping generations
are not authored. Replacing the catalogue creates a new captured world rather
than mutating the meaning of old snapshots.

## Locomotion Facts And Footstep Correlation

The controller publishes bounded physical facts based on committed contacts and
state changes. It does not own animation cadence and never emits `Footstep`.

Events:

| Event | Trigger |
|---|---|
| `Landed` | Transition from airborne to grounded. |
| `LeftGround` | Transition from grounded to airborne. |
| `HitWall` | Horizontal movement blocked by surface. |
| `HitCeiling` | Vertical movement blocked above. |
| `SurfaceChanged` | Committed semantic ground surface changed; physical asset revision changes alone are insufficient. |
| `SlideStart` / `SlideEnd` | Started/stopped sliding on steep slope. |

Events carry:

- Physics physical asset/generation/slot, body/shape and optional authored child references; independently admitted semantic identity and mapping evidence
- explicit query or descriptor-fallback provenance
- contact point and normal
- impact velocity
- controller reference

Facts carry stable scene/controller/tick/result identity plus bounded material,
contact and achieved/impact velocity evidence where applicable. Repeated raw
contacts do not create another state-transition fact.

`CharacterMovementResult::sliding` is produced by the admitted steep gravity-slide
branch after its final support reduction. Events compare the previous committed
record with the final preflighted candidate, once per controller/tick. Wall and
ceiling events describe collision-state entry; sustained raw contacts do not
repeat them. `SurfaceChanged` requires grounded support on both sides, two
semantic IDs and comparable catalogue/mapping evidence. A physical-only revision
change or a transition to unknown meaning does not manufacture this event.

`CharacterWorld::CaptureEvents` and its scoped capability wrapper copy immutable
`CharacterMovementEvent` and `CharacterEventTerminalState` values into caller
spans on the owner thread after commit. Events carry controller, tick, command
sequence, state revision, transform publication revision, kind/ordinal and a
separate world stream watermark. Consumers deduplicate that tuple and advance
their own watermark; reads never consume facts or invoke consumers. No callback,
native pointer or world ownership escapes. Already copied values survive
consumer retirement, world replacement and shutdown. Revoked or stale
capabilities cannot read new publications.

`maximumQueuedEvents` bounds the retained journal. Newer ticks take retention
priority; within a tick Landed/LeftGround/SlideEnd precede ordinary contact hints,
then canonical controller/kind/ordinal order decides ties. Evictions and rejected
facts increment explicit per-publication `droppedEvents` and saturating
`cumulativeDroppedEvents`. These measure journal retention pressure and can
include facts a consumer already read; without a stored consumer cursor/history
they do not claim exact per-consumer historical loss. `readDroppedEvents` separately
counts unseen retained facts omitted by this capture's output quota.
Every resident controller also has a complete terminal-state copy in storage
reserved from `maximumControllers`, independent of event loss. It preserves
actual ground/slide/collision/semantic state and its original source tick and
revisions. An undersized terminal span rejects before modifying either output;
an undersized event span returns a deterministic prefix and explicit read loss.
A no-command tick advances only the stream watermark, emits zero new facts and
does not relabel old support as a newly queried contact. Failed ticks never swap
the published event/terminal buffers.

Preparation reserves two event buffers and two terminal buffers (at most
`2 * maximumQueuedEvents * sizeof(CharacterMovementEvent)` plus
`2 * maximumControllers * sizeof(CharacterEventTerminalState)`), in addition to
existing movement storage. Projection uses a seven-entry stack array; append,
canonicalization, publication swaps and capture use no hot-path allocation.
Overflow reduction is bounded by the prepared event capacity per emitted fact;
no consumer backpressure can roll back movement or enlarge storage. Shutdown
closes admission and clears retained storage without synthesizing transitions.
Inbound sweep velocity is optional contact evidence; support-only probes do not
invent impact velocity. Achieved velocity remains separately identified.

[ADR-091](../../adr/091-footstep-and-locomotion-event-ownership.md) makes committed
Animation marker occurrences the authoritative timing source for animation-driven
footsteps. After atomic tick commit, an application/Gameplay-owned locomotion
presentation adapter correlates the occurrence with the exact same-tick Character
snapshot and its resolved support material/contact. It then submits immutable,
deduplicated cue intents to Audio and VFX through their own admission contracts.

Missing markers produce no inferred Character footstep. Missing/stale same-tick
ground evidence suppresses presentation without a new Physics query. Missing,
failed or shutting-down Audio/VFX consumers cannot alter Animation, Character or
Gameplay simulation results. Applications may map `Landed` or other facts to
distinct presentation cues, but cannot relabel them as the marker occurrence.

## Root Motion Integration

Animation root motion may provide a rigid movement delta. Character resolves
translation through `CharacterRootTranslation` and rotation through
`CharacterRootRotation`.

The controller treats root motion as one tick-addressed movement request and
resolves it through the same collision passes. Animation produces it directly from
the authoritative fixed-tick interval; presentation frames never accumulate root
motion. This ensures animation-driven movement respects walls, slopes, and steps.

The Scene request identifies its scene, animation instance, simulation tick, and root-
motion generation. Controller resolution stages a consumption marker in the tick
transaction; only successful tick commit makes that marker durable. Aborting an
attempt discards its marker and request lease, so a retry of the same simulation
tick can consume the newly staged equivalent request. After a successful commit,
another request with that identity is a duplicate and is rejected. Presentation/
editor-preview, stale, duplicate-after-commit, or leaked aborted-attempt requests
are invalid. Reverse player traversal may submit the inverse directed delta when
animation and gameplay policy admit it; the controller still performs ordinary
forward collision resolution and does not reverse physics.

The non-installed Scene fixed-tick boundary keeps a resolved candidate private
until the host commits the exact tick and scheduler attempt. The paired Scene
owner can copy candidate root feedback before publication. Controller transforms,
events, and the tick watermark become visible together at commit. An aborted
attempt releases the queue for retry and retains its gameplay commands. A root
command must carry the current scheduler attempt before the world can stage it.

Editor Play and the authoritative headless Scene host route opted-in actors
through the published Character binding for their current Scene. The staged
packet can supply movement when there is no gameplay command, without taking a
sequence number from the gameplay queue. With a gameplay command present the
host's suggestion preserves explicit velocity intent, including zero. An actor
without a live Character binding keeps an unavailable result. If native
Physics has already attempted its in-place step, abort fences that Scene
incarnation from further ticks so it cannot continue with mismatched owners.
Replica Animation instances can load the same authored component and sample it
for presentation without producing an authoritative movement request.

Gameplay selects the admitted translation/rotation mode before command closure.
`Suggest` uses an explicit gameplay-translation presence bit, not a velocity
epsilon. Platform carry applies first. Desired gameplay heading establishes the
pre-root basis, root translation is rotated by that basis, and admitted root twist
then composes under ADR-089. Root pitch/roll remains visual and never tilts the
capsule.

`CharacterMovementRequest::rootMotion` carries that rigid delta and the source
scheduler tick and attempt. The receiving controller keeps the last committed
source for its lifetime. A host validates its Scene and animation instance before
converting the source to a Character command. The translation intent sweep
attributes each accepted segment to its root contribution. Slide and slope
constraints apply to the combined path and to its ordinary movement contribution
using the same collision evidence. The solver uses their difference to carry root
attribution into the next segment. A completed step attributes the horizontal
travel. Platform carry, ground correction, and gravity stay outside this result.

`CharacterMovementResult::rootMotion` retains the applied displacement in the
starting root frame and the remainder from that applied pose to the requested
endpoint. Collision heading consumes only the selected twist. Keeping the
remainder explicit lets callers distinguish a blocked interval from one that
completed. An unresolved or rejected command publishes no consumption marker.

## Physics Material Query

During sweeps, the controller reads copied physical material evidence and the
optional semantic surface binding of the supporting collider. For grounded
support with no semantic binding, Character uses its explicit project-valid
default `SurfaceMaterialId`. This is independent of the implemented descriptor's
physical `PhysicsQueryMaterial` fallback. No valid support means no ground surface;
no live catalog lookup occurs during a sweep. A grounded committed result has a
valid semantic surface only after the ADR-181 typed projection and default are
implemented; current C++ query/results expose physical material evidence only.

## Collider Filtering

The controller selects one stable project `PhysicsQueryChannelId` and explicit
typed selectors under ADR-086. Collider profiles answer that channel with
`Ignore`, `Overlap` or `Block`; serialized/native layer masks are not controller
identity. Trigger inclusion is explicit. Trigger enter/exit events remain owned by
the gameplay volume/Physics event contract, not controller surface events.

### Implemented bounded collision selectors

`CharacterCollisionSelectors` intersects the descriptor's stable query channel with
at most one required layer, one required profile and one excluded body identity.
Every spawn recovery, teleport clearance, shape clearance, movement sweep and
floor/snap probe receives the same owned selectors. Character physical probes
exclude triggers and query `Overlap` responses before collection and recovery;
trigger evidence from a custom sweep adapter is also ineligible for contact and
ground reduction. Sweep hits copy typed layer/profile evidence when selected;
missing or malformed evidence fails closed, while valid mismatches and excluded
body identities cannot block or become ground. Ignored channel responses are
absent from the query inventory.

`CharacterMovementRequest::filterChange` replaces the complete selector value for
its addressed tick. The final replacement command selected at command closure
supplies the filter for that tick's shape and movement probes. Only successful
atomic tick publication persists it to the controller policy. Admission, future
commands and failed ticks cannot change the committed filter. An explicit empty
value clears selectors; absence retains them. Teleports use the last committed
filter. Changes require a spawned controller and obey command capacity, sequence,
world-generation and shutdown validation.

`CharacterPhysicsQueryAdapter` borrows one explicitly selected Physics world on
its owner thread. It maps probes to inline analytic capsule queries, using fixed
world-owned native collector storage and stack capsule geometry. It admits only
blocking, non-trigger fixtures before reduction, preserves typed query errors and
fails rather than silently accepting over-capacity evidence. Recovery chooses the
first positive penetration in Physics' canonical hit ordering and then re-probes
under Character's iteration/displacement budget.

The adapter currently uses the supported canonical immediate-query fixture
inventory. Authored scene/cooked collider query projection and immutable Physics
snapshot execution retain their documented unsupported status; this change does
not infer collision layers or query responses from a scene collision profile.
Application composition may use the adapter with Scene's transform command buffer
and the existing Gameplay Physics capability; no native API enters those contracts.

## Planar controller pairs

The initial query profile remains independent by default. To enable the
owner-lane planar pair profile, pass a complete roster in
`CharacterSceneFixedInput::peers` on every attempt. Scene binds one stable,
nonzero authored identity to each exact spawned handle and retains that
mapping across attempts. Character copies the roster and committed poses
under its registry lock before probing the environment. The snapshot is
local to the attempted tick. An omitted controller, duplicate ID or handle,
stale generation or initial penetration rejects the frame without moving
any participant. Spawn and teleport placement must establish separation
before enabling this profile.

The profile covers at most 64 upright, gravity-free capsules with horizontal
intent. Each member keeps its current shape. An idle member still blocks.
A sorted pass considers each unordered pair once using the constant vertical
gap between the two capsule axis segments and their relative horizontal
sweep. The earlier incoming root limits both travel fractions. The smaller
skin provides stopping clearance. All members apply the minimum fractions
simultaneously after a pass. At most eight shortening passes run, followed
by an exact physical-radius check. This costs at most 2,016 pair checks per
pass and requires fixed stack storage.

A long queue can propagate a stop by only one controller per pass. If the
physical-radius check still finds incoming pairs, the solver holds the
remaining movers in those pairs at their starts. It then holds any mover
whose path would enter a newly stationary capsule. Each member can enter
this queue once, with at most 2,016 extra pair checks in total. Other paths
keep their solved travel. Holds expire with the attempt, so the queue can
advance when its leader moves next tick. No controller observes a partially
committed neighbor.

The ordinary movement solver consumes the shortened velocity for this attempt
only. A second swept check of the actual start-to-end segments rejects unsafe
results before publication. A peer stop records a side collision without a
synthetic Physics body or surface. The profile admits straight planar paths
only. Vertical movement, platform transport, root motion, shape changes and
teleport are outside this profile. A failed stage retains queued commands.
An abort discards the candidate and a retry takes a new immutable snapshot.
No cross-platform or checkpoint compatibility is implied.

## Dynamic-Body Visibility And Push

Query visibility, Character-to-body push and body-to-Character reaction are
separate policies:

| Effective mode | Query blocker | Push authority | Body sees Character | Character reaction |
|---|---|---|---|---|
| `Disabled` | No dynamic body | None | No | None |
| `ObstacleOnly` | Selected dynamics | None | No | Support/carry only |
| `OneWayPush` | Selected dynamics | Canonical staged Horo impulse | No | Support/carry only |
| `BidirectionalProxy` | Selected dynamics | Physics contact with private proxy | Yes | Bounded next-tick evidence |

The query channel and proxy collision profile are independent stable ADR-086
identities. The baseline proxy collides only with explicitly admitted dynamic-body
profiles; static, kinematic, sensor and other Character proxies ignore it. It is
not ground, a trigger producer, a public body or a constraint endpoint.

`OneWayPush` reduces query hits into fixed-capacity, stable-ID-ordered Physics
impulse commands after collection. `BidirectionalProxy` instead stages one private
kinematic capsule target after Character resolves movement. Physics owns the pair's
solver impulse, so the same body receives no query-derived push in that mode.

Post-step proxy contacts reduce into one bounded `CharacterDynamicReaction`. The
current collision root is unchanged. The next attempted tick converts the committed
reaction through the interaction profile and resolves it with ordinary sweeps. A
stale controller/body/world/proxy generation, teleport, mode/profile change or
overflow invalidates or fails according to the typed policy.

Requested and effective modes are inspectable. A descriptor may name one exact
fallback; without it, missing query/impulse/proxy/reaction capability or an
unqualified determinism tier rejects scene activation. Disabled interaction is an
explicit mode, not a runtime error fallback.

### One-way push implementation, revision 1

A Scene owner can opt into `CharacterSceneFixedAccess::CommitOneWayPush`
after staging at the next shared tick. This private operation consumes the
attempt and advances both owners once. The existing `Commit` path creates no
proxy, scans no contacts and schedules no impulses. The application host
retains its default query-only behavior. Authored mode negotiation and
bidirectional proxies remain separate work.

The opt-in path requires a joined Physics publication, matching world, scene,
filter generation and query revision, and the same fixed quantum. It requires
an exclusive pre-step without deferred edits or staged platform targets.
The owner checks cancellation at the commitment fence. On admission failure
the host can abort the staged attempt and retry. A fatal solver failure after
native integration begins follows the normal terminal world lifecycle.

Only retained blocking sweeps with measured inbound velocity participate.
The owner sorts by controller, body, authored child, point, normal and shape
before applying any budget. A truncated result or more than 128 candidate
contacts fails admission. The configured Character impulse capacity, Physics
command limit and distinct-body budget can tighten these bounds.

For contact velocity `v` relative to the body's point velocity, the normal
component is `n * dot(v,n)`. Separating contacts contribute nothing. Multiply
the normal and residual tangent by their respective transfer factors in
[0, 1], then multiply their sum by the reduced mass
`1 / (1 / virtualMass + inverseBodyMass)`. Clamp the magnitude to the
smallest remaining contact, body or tick allowance in newton seconds.
Opposite impulses both spend budget. All point velocities come from the
same pre-step state. Physics applies the completed batch at the contact
points and owns the resulting angular response. A sleeping body can be
excluded explicitly. Query fixtures, sensors, statics, kinematics, locked
translation and masses outside the inclusive profile window receive nothing.

## Crouching And Size Changes

The controller supports runtime size changes:

- crouch reduces capsule height
- a resize request checks for ceiling clearance
- if clearance is insufficient, crouch is rejected or the character is forced
  into crouch until space is available
- size changes do not alter `stepOffset`; if crouched geometry requires different
  step behavior, the gameplay system must use a separate controller descriptor or
  override the movement request accordingly

The instantaneous runtime contract uses `CharacterMovementRequest::shapeChange`
for an explicit radius/cylindrical-half-height replacement, or `Stand`/`Crouch`
against the immutable descriptor's standing capsule and optional `crouchedCapsule`.
The crouch profile keeps the standing radius and reduces cylindrical height.
Explicit geometry requires `Keep` stance; a conflicting named stance, missing
crouch profile, malformed dimensions or out-of-envelope capsule publishes `Invalid`.
This replaces the former accepted-but-unused stance intent; callers that request
crouch must provide the descriptor profile and current overlap adapter.

The collision root remains the capsule center. Instantaneous resize shifts that
center by `up * (newHalfHeight + newRadius - oldHalfHeight - oldRadius)` so the
bottom point stays fixed. This deliberately replaces CHR-003.1's center-fixed
contract for named stances and explicit shape replacements. Existing callers keep
the same request schema but must use the committed center publication rather than
assuming resize leaves the transform unchanged. The bounded movement envelope
includes the center shift and subsequent movement; achieved velocity excludes the
resize offset. The shifted candidate must be finite and inside the local-origin
and per-tick displacement bounds before Physics is called.
Every different candidate geometry, including shrink, uses one exact-tick
overlap probe at that shifted center without depenetration. An overlap publishes `Blocked` and keeps the
prior geometry/stance; a clear candidate publishes `Applied`. Query errors retain
their original typed cause and fail the attempted tick. Identity, authored descriptor,
step policy and heading are preserved. The effective capsule and stance live in the
owned locomotion snapshot; later movement and teleport queries use that capsule.
Shape results cannot be supplied by an adapter. All controller candidates preflight
before any geometry or transform is committed. Failed ticks publish no candidate.
Without a movement sweep, applied resize detaches support and requires grounding
revalidation; the sweep path resolves support against the new geometry immediately.
Shape clearance and movement/ground sweeps share the immutable per-tick query
budget; exhausting it aborts the attempt before another adapter call.
Production clearance uses `PhysicsCapsuleOverlapQuery` through a host-admitted
`PhysicsQueryEventCapability`. The Physics-owned `CharacterClearanceQuery` captures
exact world/scene, Character generation, fixed tick, origin/filter generations and
Physics publication revision. `GameplayPhysicsContext::AcquireCharacterClearance`
uses the same module permission and cancellation fence as ordinary Physics clients.
The host prepares Character with the actual Physics publication revision and calls
`RefreshPhysicsSnapshot` with the paired world identity and current publication
between operations after Physics ticks or fixture changes. This owner-thread,
monotonic update changes no owner generation, settings or controller state and is
forbidden during tick/placement callbacks. Query contexts never adopt their own
revision implicitly; retained contexts remain subject to exact snapshot checks.
Its borrowed context is valid only while the captured adapter remains stationary
and alive for the synchronous owner-thread operation. There is no retained
`PhysicsWorld` pointer, resident Character collider or callback allocation. Canonical
Physics constructs the analytic query capsule on the stack, aligns it to the owned
up axis and uses the existing bounded collectors and channel/selector filtering.
A blocker returns presence with zero recovery displacement: resize never invokes
depenetration. Spawn recovery still requires its separate non-zero recovery vector.
Overlap-only/trigger contacts do not block clearance. Native collector overflow,
stale publication, world retirement and module revocation preserve typed failures
and abort the attempted Character tick before publication.
Queue capacity, replacement, generation and shutdown rules are the movement rules.
No transition is retried implicitly on a later tick.

Size changes are fixed-tick commands. A gradual transition advances once per
committed tick under a typed profile; presentation delta never changes collision
height. Every intermediate capsule requires clearance or the command reports its
declared hold/reject result.

## Validation And Safety

- The controller rejects invalid descriptors (negative radius, zero height).
- If the capsule is inside geometry on spawn, it attempts depenetration within
  a budget; otherwise it reports an error.
- Teleports bypass collision but flag the controller as needing ground
  re-evaluation. A teleport also detaches the character from any moving platform.
- Out-of-profile velocity/displacement returns a typed safety failure. An explicit
  profile may define deterministic saturation and reports the applied value; no
  silent clamp is permitted.

## Diagnostics

`CharacterWorld::CaptureDebugSnapshot` copies a detached, immutable, backend-neutral
debug value on the world owner thread between operations. It does not acquire
publication/registry locks, invoke adapters, allocate, or publish simulation state.
Capture during a tick or placement returns `Busy`; off-owner capture returns
`WrongThread`. Owned copies can subsequently be read on any thread and survive
world retirement. They are neither restore checkpoints nor mutation authority.

The snapshot projects the actual capsule and transform publication and, when
present, its committed locomotion/contact/ground/platform evidence. Spawn and
teleport do not fabricate locomotion evidence. Probe geometry is copied at actual
validated query returns, including the query's exact selectors; visualization
must not reconstruct unexecuted rays or step arcs from solver parameters.
Candidate traces are adopted only by successful state publication, so placement
failure and whole-frame rollback retain the previous committed trace.

Preparation reserves separate candidate and committed probe prefixes. Their
per-controller capacity is `min(32, maximumDebugPrimitives / (2 * maximumControllers))`
using integer division, exposed by `ProbeRetentionCapacity()`. Metadata is bounded
by controller capacity. Observation overflow never changes query admission or
movement: omitted counts and typed availability expose incomplete evidence.
A derived zero capacity reports `StorageUnavailable`; an external movement provider
without the capsule-sweep seam reports `UnsupportedProvider`, never invented probes.
Consumer probe/contact prefix limits are independent of solver constraints.

Capture requires exact controller, Physics world, filter, and origin generation
fences. Its source tick and Physics revision belong to the retained publication,
not a subsequently refreshed query context. Observation tick is the greater of
that source tick and the world's completed tick; age is their difference. An
explicit maximum age rejects stale evidence without replacing it. Public header
ownership remains with `HoroPhysics`; existing callers need no migration because
capture is an additive contract, not a replacement for locomotion publication.

An owner-thread inspector can retain a copy of a selected
`PhysicsSceneCharacterBinding` and pass it to
`PhysicsSceneActivationCandidate::CaptureCharacterInspection`. The current
publication must match the Scene object, component, entity incarnation and
controller generation before any snapshot is read. An old selection cannot
follow a newly spawned controller through a Play reset. Closing the inspector
drops only its detached copy. Reopening captures fresh evidence and leaves the
simulation and retained diagnostic history untouched. Consumers adopting this
additive API rebuild against `PhysicsSceneActivation.h`; no serialized data or
live capability is transferred.

Debug visualization:

- capsule shape
- ground probe ray
- step probe arcs
- contact points and normals
- surface material labels
- moving platform attachment line

Runtime variables:

- `cc.drawDebug`
- `cc.showSurfaceEvents`
- `cc.logTunnelingWarnings`

## Testing Requirements

- Unit tests for capsule-sweep resolution against simple primitives.
- Slope limit tests.
- Step up/down tests on known geometry.
- Moving platform attachment and detachment tests.
- Locomotion fact transition tests and footstep marker/surface correlation tests.
- Root motion collision tests.
- Root motion duplicate/stale generation and reverse-policy tests.
- Determinism tests for fixed-step playback under different render/catch-up grouping.
- Platform carry point rotation, dynamic point-velocity prediction, optional heading
  twist and no post-Physics second move.
- Capsule up, Gameplay desired heading, root twist and visual pitch/roll ownership.
- GameplayControlled/CinematicControlled claims, claimed/unclaimed command outcomes,
  multi-player priority conflicts and no suppressed-command backlog.
- Whole-game pause versus running-simulation cinematic control transfer, including no
  presentation/root-motion catch-up and ordinary collision-aware movement.
- Four-mode dynamic visibility/push/reaction truth table, including filtered,
  unsupported-capability and explicit-fallback cases.
- One-way command canonicalization, proxy pair exclusivity, no double impulse,
  bounded next-tick reaction and no post-Physics root write.
- Proxy spawn/resize/teleport/reload/removal/origin-shift generation and rollback.
- Canonical state golden bytes/hash, field completeness/exclusion, mixed-checkpoint
  rejection, aggregate restore rollback and bounded full/delta resimulation history.
- Private Physics-query adapter parity against Horo controller golden fixtures.
- Performance tests for many concurrent controllers.

## Related Documents

- [Character Setup UI Reference](../../../mock-studio/designs.md#architecture-runtime-character-setup): capsule, movement parameters, camera, and input bindings panel.

- [Physics Architecture](./physics-architecture.md): collision queries,
  materials, rigid bodies, and fixed-step world.
- [Animation Architecture](./animation-architecture.md): root motion and
  animation-driven movement.
- [ADR-118: Animation, Character and Gameplay Authority During Cinematics](../../adr/118-animation-character-and-gameplay-authority-during-cinematics.md)
- [Audio Architecture](./audio-architecture.md): audio event routing and
  variation containers.
- [VFX And Particles Architecture](./vfx-and-particles-architecture.md): impact
  effects and decals.
- [Scene Runtime](./scene-runtime.md): transform ownership and update order.

## Gameplay Runtime Scope And Revocation

`GameplayCharacterContext` is a downstream Gameplay/Physics integration, not a
second controller or simulation owner. Explicit host composition admits an exact
module principal, runtime Scene ID, scene activation generation, Character world
and paired active Physics world. Permission defaults denied. An omitted consumer
is typed `gameplay.character.unavailable`; a foreign principal or denied grant is
`gameplay.character.permission_denied`. Character's original affinity, stale-world,
handle, command-order and capacity errors pass through unchanged.

The host creates an anchor after dependencies are active. `GameModuleRuntimeServices`
is inert composition metadata; `GameModuleHostOptions` selects those anchors
explicitly. Every actual native load derives a new scope before factories and
passes it to `GameRuntimeContext::character` only after project services start.
Every BehaviorRuntime derives its own child and verifies the exact Scene. Native
and Lua behaviors consume the same canonical `CharacterCapability`. No concrete
world is discovered, selected or retained in a module-facing execution context.
Existing hosts without a selected Character world remain explicitly unavailable.

Delegation has a fixed depth of eight and shares the parent's cancellation chain.
Closing a child never closes its host anchor or a sibling; closing an ancestor
also rejects unfrozen queued descendant commands. Admission and result snapshots
preserve the existing tick, sequence/correlation, handle and publication identities.
Revocation after command closure does not rewrite that attempted tick's simulation.
The original world registry binds an immutable private issuer callback. A native
module's derived grant therefore allocates state, control blocks and weak registry
storage through the host image even when the public SDK method is linked into the
module. Consumers cannot replace that issuer. The last retained client and weak
entry may safely be released after the native module image has unloaded.

PrepareReload revokes Character before native callbacks and before a retained-runtime
lease can reject quiescence. Wrapper withdrawal closes authority even while a
native generation lease pins code. Controlled shutdown, failed activation and Scene
retirement revoke before cleanup callbacks and storage release. Exposed mutable
runtime-context copies are released while the native image is still loaded;
authoritative holders stay private to the host. Retained clients never retain a
Scene, controller record, consumer callback or owning world.

Lua gets a bounded `ctx.character.acquire()` projection with locked opaque client
and controller userdata. `client:controller(slot, generation)` resolves only a
validated Horo handle. `client:queue(handle, request)` accepts the complete closed
movement intent: decimal-string/integer `tick` and `correlation`, optional velocity
and heading arrays, jump, stance, capsule shape and typed collision selectors.
Unsigned tick/correlation values use lossless decimal strings on output; neither
world IDs nor body/controller generations pass through floating-point conversions.
Unknown keys, sparse arrays and malformed values fail before canonical admission;
authored lookup/length metamethods do not supply request data. `snapshot` returns
owned committed tick, correlation, revision, position and grounded facts.

Each VM incarnation owns a fresh child. A fixed weak inventory (at most 256 scopes
per script program, additionally bounded by the Character world) closes all old
script grants synchronously when compatible source replacement succeeds, before
the next callback or VM recreation. Failed replacement preserves current authority.
Callback failure, VM close and program destruction close their scopes. Source
generations reject overflow. No script userdata retains BehaviorContext, a VM
callback pointer, Scene storage or a raw world. The canonical owner remains the
only authority that advances fixed ticks or publishes simulation state.

See [Character capability migration](../../guides/gameplay-character-capability-migration.md)
for the deliberate native SDK12 layout and affected consumers.
