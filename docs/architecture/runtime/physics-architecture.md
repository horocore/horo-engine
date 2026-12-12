# Physics Architecture

## Purpose

This document defines physics-world ownership, fixed-step simulation, scene
synchronization, collision events, queries, determinism, threading, and
debugging for Horo Engine.

## Core Decisions

- Each active runtime scene owns or explicitly references one physics world.
- Physics advances only during fixed simulation ticks.
- Physics simulation operates in local cluster coordinates relative to the active floating origin.
- Origin shifts translate spatial proxies without altering velocities, momentum, contact caches, or waking sleeping bodies.
- Runtime components store typed body or shape handles, not owning pointers.
- Transform synchronization has one declared authority per body mode.
- Structural physics changes are deferred to safe points.
- Collision events are bounded tick results, not unrestricted process-bus
  traffic.
- Physics queries use explicit snapshots or world affinity.
- Backend-independent engine contracts do not expose solver implementation
  details.
- [ADR-084](../../adr/084-canonical-physics-solver-units-and-tolerances.md)
  selects pinned Jolt v5.6.0 as the one private initial solver; it does not create
  a runtime multi-solver ABI.
- [ADR-086](../../adr/086-collision-layer-profile-and-query-channel-policy.md)
  separates stable project collision layers, reusable profiles and query channels
  from generation-scoped packed/native filter representations.

## Canonical Solver, Units And Tolerance Profile

CanonicalV1 pins Jolt `v5.6.0` at commit
`e77f175595e64cb44218cc9d9d56fc365ad0e36a`, float precision and a serial Horo-
owned job profile. Jolt types, handles, listeners, locks, allocators, job objects
and binary state stay private to `HoroEngine::Physics`; public/scene/gameplay
contracts expose only Horo values and generation-checked handles.

Physics uses SI units: meters, seconds, kilograms, radians, newtons and derived SI
units. It shares Scene Math's right-handed, `+Y`-up, `-Z`-forward, column-vector
convention without a hidden axis/unit conversion. Default gravity is
`(0, -9.81, 0) m/s²`. Foreign content normalizes at import; Physics never guesses
centimeters or per-body scale.

The ADR-026 local float cluster has a hard half-extent of `8192 m` and a qualified
high-fidelity dynamic-contact radius of `4096 m`. Canonical ordinary dynamic
objects are `0.1..10 m`, static objects `0.1..2000 m`, and speeds `0..500 m/s`.
Out-of-profile data is diagnosed/rejected, not silently clamped.

`PhysicsToleranceProfileId::CanonicalV1` pins collision tolerance `1e-4 m`,
manifold tolerance `1e-3 m`, speculative distance and penetration slop `0.02 m`,
maximum correction `0.2 m`, warm-contact distance `0.01 m`, sleep velocity
`0.03 m/s`, sleep time `0.5 s`, and solver iterations `10/2`. Exact identities,
events, layers and serialization never use these as a generic epsilon.

Initial Horo qualification covers macOS 14+ arm64/x86_64, Windows 11 x86_64 and
Ubuntu 24.04 x86_64, including headless compositions. Android, iOS, WebAssembly,
other architectures and consoles remain unqualified/unsupported for shipped Horo
Physics until their explicit matrix exists. Upstream build support alone is not a
Horo support claim.

Each world captures one immutable `PhysicsWorldSettings` before native allocation.
The snapshot owns its descriptor values, so editing project defaults affects only a
subsequently rebuilt world. CanonicalV1 admits a `60 Hz` fixed step, one substep,
`10/2` velocity/position iterations, sleeping after `0.5 s` below `0.03 m/s`, and
discrete motion quality by default. Other well-formed solver schedules are rejected
until a qualified profile names them; native defaults never silently widen this set.
The snapshot also owns gravity, all world/resource limits, the `8192 m` local hard
half-extent, the `4096 m` dynamic-contact radius, and the selected non-finite policy.

Settings identity is SHA-256 over schema 3's fixed ordered field words encoded as
little-endian 64-bit values; float bit patterns are widened and signed zero is
canonicalized. It never hashes structure padding or native state. Diagnostics and
reference fixtures retain this identity, but checkpoint compatibility additionally
requires the exact solver build, determinism tier, world/origin/scene generations,
and relevant structure identities. Equal settings identity alone is not a replay or
checkpoint compatibility receipt.

Jolt is distributed under MIT with pinned license/notice/SBOM inputs. Solver
upgrades are dedicated compatibility changes reviewing release/API/default drift,
compile definitions, derived-cache invalidation, platform qualification,
performance and rollback. Horo never persists Jolt binary state as project/save
authority.

## Ownership

`HoroEngine::PhysicsDiagnostics` owns the shared error codes used by both the
Scene component model and the simulation-facing Physics descriptors.
`HoroEngine::PhysicsAuthoring` re-exports these diagnostics and owns portable pose validation, analytic shape
resolution, material encoding and decoding, and Physics errors. It links
Foundation and Assets. The Physics model and simulation targets expose the
same headers to existing consumers through their public dependencies. Native
Navigation baking links the authoring target directly. Native Physics state
compatibility and Navigation bake cache identity cover the extracted code, so
the migration can invalidate artifacts produced by older builds.

The always-built `HoroEngine::PhysicsModel` target owns the portable authored Scene
schema, normalized collision policy and immutable world simulation binding.
Project collision settings use this model for codec validation and explicit policy
capture. Existing Physics users retain access through the model's public link
and `PhysicsWorld.h` continues to include the binding declaration.
A rigid body has one stable body slot and explicit motion/mass policy;
colliders contribute stable slots, exact analytic or asset shape sources, local pose,
scale, collision profile and material mappings to an explicit body reference;
constraints name two exact body/world endpoints and a typed fixed or distance policy.
Each payload carries schema version and generation, and scene persistence round-trips
only Horo identities and canonical units. Runtime handles, native solver IDs, filter
indices, leases and cooked payloads are deliberately unsupported in this durable
surface.

RuntimeScene validates aggregate producer identity and reference invariants before
publishing an immutable definition: bodies never arise implicitly, every body has a
bounded non-empty collider set, static planes bind only static bodies, and constraints
cannot discover endpoints by hierarchy or name. This remains inert admission; native
planning, resource resolution, activation, rollback and retirement stay with the
solver-bearing Physics scene participant defined by ADR-087 and PHY-006.3.

### Legacy trigger-volume schema migration

`TriggerVolumeComponent` is an authoring-only compatibility value for scene files
written before the canonical Physics producer schema. At the editor-to-runtime
boundary, an enabled legacy value is normalized into exactly one explicit static
`RigidBodyComponent` and one enabled sensor `ColliderComponent` on the same
`SceneObjectId`. The collider uses the matching analytic shape, an identity
body-local pose, unit scale, and the canonical Physics schema version. A disabled
legacy value produces no Physics producers.

The projection uses stable local body/collider slots and an explicitly captured
project sensor profile and real cooked Physics material dependency. There are no
engine-generated compatibility profile/material IDs or default substitutions. An
enabled legacy value without this context fails with
`scene_conversion.trigger_volume_project_binding_missing`; a disabled value needs
no binding. Authored persistence remains lossless.

Each migrated canonical producer pair retains scene-owned portable validation
evidence: the selected profile, semantic collision-schema fingerprint, material
asset/type, authored material revision and exact cooked payload digest. Canonical
collider fields remain behavior authority; the evidence must agree with them.
Runtime/filter activation generations stay in the operation capture and never
enter cooked content. Workers reject changed captures even under unchanged source
revisions. Cook/cache/cell reconstruction preserves proof in canonical object order
and rejects duplicates or conflicting semantic authorities before publication.

`HoroEngine::ProjectPhysicsCapture` validates that proof through the portable
Physics model and Scene trigger binding contracts. Its public header exposes
the simulation binding value and trigger evidence. The offline trigger cook
host uses that capture alongside the Prefab cook service. Run
`python scripts/dev.py test --module project-physics-capture --suite HoroProjectPhysicsCaptureBoundaryConsumer`
to verify the capture independently of the solver, Scene conversion and Save.

The Physics scene participant verifies this evidence against the installed Project
schema and resolved immutable material payload before native world allocation.
Missing dependencies, stale semantics and mismatched bytes fail closed; material
lookup is mandatory. Cooked Scene format `horo.scene.runtime.v2` requires the proof
array (empty for scenes without legacy migration). Previous cooked v1 content must
be recooked from unchanged authored sources; readers never silently discard proof.
The editor's explicit Null Physics composition remains omitted capability; native
qualification uses an explicitly selected canonical headless composition.

Migration never merges ambiguous sources: an enabled legacy trigger beside an
explicit rigid body, collider, or constraint returns a stable conversion error.
Unknown shape values and canonical component schema versions are rejected rather
than guessed, clamped, or silently dropped. The authored document remains the
source of truth until an editor transaction can replace the convenience component
with project-owned canonical IDs.

The persistence reader therefore keeps the existing scene-file version and legacy
authoring field lossless; it does not write derived body/collider IDs back into the
file. Shape values outside the legacy enum, malformed enabled flags, unsupported
scene versions, and canonical Physics schema-version mismatches fail at their
owning parser or conversion boundary with no partial runtime candidate.

```text
SceneRuntime
  +-- PhysicsWorld
        +-- Bodies
        +-- Shapes
        +-- Constraints
        +-- Broadphase
        +-- Solver
        +-- Tick Event Buffer
```

The physics world owns bodies, shapes, constraints, broadphase proxies, and
solver state. ECS components hold generation-checked handles.

`PhysicsRuntime` is an explicit process-composition owner. `Canonical` is used by
both graphical and headless hosts that require simulation; `Null` explicitly
reports omitted Physics and unsupported features. It is never an automatic fallback.
The initial lifecycle implementation advertises canonical world creation, analytic
scene-shape admission, rigid-body and fixed/distance-constraint staging, and the
owner-thread immediate-query capability. Immutable solver snapshot queries and origin-
rebasing behavior remain unsupported. A bounded queued batch accepts copied query
commands on the owner thread and runs them only when the owner calls
`ProcessQueryBatch` outside a fixed step. This lets a frame submit without waiting
for query execution; a worker may poll or cancel its result handle, but may not
submit or execute native queries. At most one batch is pending per world. Each
batch's request count fits the world's query budget. Its total requested hit
capacity has an independent hard cap of `MaximumPhysicsQueryBatchHits` (4096),
regardless of the world's query-count setting. Admitted
requests also consume the per-tick query count, including batches later cancelled;
saturation rejects admission. The result is published all-or-nothing in request order, with
owned Horo hit values that remain readable after world retirement. Cancellation,
capability revocation, world retirement and publication changes terminate pending
batches with distinct typed errors. Cancellation that arrives after publication
leaves the completed result intact. Cancellation and completion race at one terminal
mutex: cancellation before publication discards every prepared hit, while completed
publication makes later cancellation ineffective. Hosts must pump the explicit owner-thread safe
point; a batch does not schedule itself or require a worker/job service.
Simulation filters remain closed until the validated collision-
profile table is installed; scene activation still validates authored profiles and
materials and publishes complete body/shape/constraint bindings, but does not claim
contact filtering support from the closed native filter. Immediate queries admit resident scene bodies only through their explicit retained collision bindings and the installed Project schema. Analytic query fixtures remain a separate admission path and do not replace scene activation.

`BodyMutation` is available only for a live canonical solver world. A resident scene
body can receive one owned `Change/Body` payload per exact future tick. The order
key names its one-based Horo body slot; the payload retains the full generation-
checked handle. Admission validates the current body, replacement shape and policy
between fixed ticks without touching native state. The complete tick frame is
revalidated before any mutation, then body changes apply in canonical order at
`ApplyDeferredPreStep`. This catches a constraint admitted after the queued body
change before any native setter runs.
They retain the Horo handle and current solver pose. Shape changes update native
broadphase bounds and invalidate the contact cache; shape or mode changes wake a
moving body. Mass and velocity edits wake it; changes to locked axes or speed
ceilings wake it too. A damping-only edit preserves activity unless the caller
requests `Wake`. Static bodies never wake.
Successful application updates the owner-thread body policy readback. The policy's
pose and velocities are creation or last-command intent, not live solver output.
The reconciliation readback also translates native motion, shape, mass, bounds,
pose, velocity and activity without extending the body lifetime. Observed mass
is absent when all translation axes are locked because the solver's inverse mass
is then zero even for a dynamic body. The retained mass policy remains available.
Mass preparation and native-body existence checks precede the first setter. The
owner thread keeps the same native body ID through that safe point. An unexpected
native lock loss fails the world terminally without publishing a partial tick and
requires reset.

The pinned solver reserves motion storage for static bodies with shapes that can
move, allowing static-to-kinematic/dynamic transitions without changing native
body identity. Static-only shapes, malformed mass/velocity, absent shapes, stale
handles and duplicate same-body/tick requests reject before the safe point.
Constrained body mutation and per-body depenetration-speed changes report
`OperationUnsupported` until their native reconciliation paths are qualified.
This path does not create/destroy bodies or perform runtime shape cooking.
The initial closed collision filter prevents contact generation, so native shape
bounds and activity are qualified here; contact-cache invalidation follows the
pinned solver's `SetShape` operation and needs contact regression coverage when
collision-profile filtering opens.

`PrepareWorld` builds an isolated unpublished candidate from one captured settings
snapshot. It owns scratch storage, serial job dispatch, filters and native system
in dependency order. `Activate` binds a valid host-issued world generation without
native startup or successful-path allocation, rejects duplicate active identities,
and transitions a prepared world exactly once. The host remains responsible for
never reusing historical world generations and for publishing the complete scene
bundle atomically. Preparing a candidate publishes no identity or events.
Within one runtime, `IssueWorldIdentity` advances beyond every successful
explicit activation as well as previously issued identities. Lower reserved
IDs may activate later without rewinding the issuer. Binding the maximum
generation exhausts automatic issuance for the remaining runtime lifetime.
Reset and unload never reopen an issued range.

Runtime creation, preparation, activation and teardown are serialized on the Physics
owner thread. Shutdown closes new admission immediately. Internal world leases keep
the process-owned Jolt registration alive until all world resources have retired,
even if a host releases its runtime wrapper too early. Normal composition still
destroys scene worlds before the process runtime. Repeated world/runtime shutdown
is idempotent, and no process-global static initializer starts the native lifecycle.
Foreign-thread shutdown calls have no effect. During a synchronous tick observer,
world unload returns `InvalidState` and world shutdown leaves the in-flight owner
intact. Hosts perform teardown on the owner thread after the tick returns. Reset
revokes snapshot access before releasing the solver and recreates it with the
original collision schema, generation and surface binding.

World reset is an owner-thread transaction that closes admission, retires the native
world, invalidates its published identity, clears queued commands and every publication
domain, and rebuilds an unpublished candidate from the same immutable settings. A
successful reset returns to `PreparedSolver` or `PreparedNull` and requires a new
host-issued generation before work resumes; repeated reset while prepared is a no-op.
Scene unload is a distinct idempotent terminal path that retires the world before
component storage disappears. Fatal solver or joined-child failure retains the exact
typed error and prior coherent publication until reset, scene unload or shutdown.

Expected stage failures return `physics.initialization.failed` after reverse-order
rollback. Horo ownership-allocation failure is contained before returning a typed
capacity error. The private Horo world preparation unit keeps C++ unwinding enabled
so a failed table reservation releases the partially constructed owner and its
earlier allocations. It translates allocation failures to `CapacityExceeded` before
returning to the caller, including native clone and restart paths. RTTI stays
disabled. Native Jolt allocation cannot unwind through its no-exception frames:
the explicitly installed allocation hooks terminate on heap exhaustion rather than
returning a null pointer into native code. This is not a recoverable world-creation
OOM guarantee or a replacement for process-wide memory admission. Body quarantine
retires the corrupt body and attached constraints after the joined solver step,
before event reduction and publication. The body handle is stale thereafter;
recovery requires a new body through an explicit scene activation or rebuild.
Zero body capacity remains a valid descriptor for omitted compositions, but canonical
preparation rejects it with `OperationUnsupported` before allocation: the pinned
native broad phase requires storage for its root nodes even in an empty world.

Scene unload disables physics updates, drains scene-scoped queries/jobs, removes
bindings, and destroys the world before component storage disappears.

## Handles

```cpp
using BodyHandle = Handle<PhysicsBodyTag>;
using ShapeHandle = Handle<PhysicsShapeTag>;
using ConstraintHandle = Handle<PhysicsConstraintTag>;
```

Stale handles return typed errors or empty query results according to the API
contract. They never alias newly created physics objects.

Each world owns separate bounded body, shape and constraint registries. Candidate
preparation allocates their slot tables before publication; activation binds the
host-issued `PhysicsWorldId` without allocation. A successful removal increments
the slot generation before reuse. A slot already at the generation ceiling is
retired permanently, and the registry never wraps it to an earlier identity.
Full registries distinguish temporarily occupied capacity from terminal generation
exhaustion with stable typed diagnostics. Native solver IDs, pointers and leases
remain values of the target-private mapping and never become public handle fields.

Constraint requests use a generation-checked `ConstraintHandle` only after the
owner-thread structural safe point publishes them. Their endpoints are explicit:
the first is a live body-local frame and the second is either another distinct
body-local frame or a world frame bound to the receiving world's current origin
epoch. Anchor poses are relative to body poses, not native centers of mass, and no
display name, traversal order, native ID or solver-owned pointer participates in
identity. World anchors are transient runtime intent; origin rebasing must rebind
or reject queued intent rather than treating numeric coordinates as durable identity.

`PhysicsFixedConstraint`, `PhysicsDistanceConstraint`, `PhysicsHingeConstraint` and
`PhysicsSliderConstraint` are typed runtime parameter policies. A hinge rotates
around each anchor frame's local `+Y`, with local `+X` defining the zero-angle
reference. A slider translates along each frame's local `+X`, with local `+Y`
fixing orientation. Hinge limits are finite within `[-pi, 0]` and `[0, pi]`;
slider limits are finite and bracket zero. These limits remain hard during
velocity control. `ReadSceneJointState` returns a
non-owning owner-thread copy of the current signed angle in radians or displacement
in meters. Fixed and distance joints return `OperationUnsupported` for that query.
The serializable Scene producer still supports fixed and distance only; hinge and
slider are runtime-only until a separate authored schema and migration are defined.

### Runtime hinge and slider velocity drives

Call `PhysicsWorld::ConfigureJointVelocityDrive` on the owner thread between
joined steps, with no pending scene group. A drive persists on that exact
joint until replaced, disabled or retired. Existing joints start undriven.
The target is the signed rate of the coordinate from `ReadSceneJointState`.
A positive target moves the second frame relative to the first. With a world
anchor, the dynamic first body therefore moves in the opposite direction.

| Drive | Target range | Symmetric motor effort cap |
| --- | --- | --- |
| `PhysicsHingeVelocityDrive` | −100 to 100 rad/s | Positive, at most 10⁹ N·m |
| `PhysicsSliderVelocityDrive` | −500 to 500 m/s | Positive, at most 10⁹ N |

A zero target brakes within the cap. Passing `std::nullopt` disables the
motor and allows coasting. Changing the drive clears that joint's cached
impulses and wakes dynamic endpoints. Repeating the same settings preserves
the cache. The cap bounds motor impulse per step to effort times fixed delta.
Hard limit reactions, collisions and other forces can change the total.
The target is subject to body safety settings and solver constraints.

At least one endpoint must be dynamic to enable a drive. Wrong units,
out-of-range values and stale identities leave the prior drive unchanged.
Runtime snapshot profiles reject these changes with `ProfileUnsupported`
because the existing state format cannot reconstruct effort caps.
Position targets, springs, friction and break policies on these axes remain
unsupported. Rebuild consumers of `PhysicsWorld.h`. Existing descriptors,
scene data and snapshot wire versions require no migration. Headless checks
use `[velocity-drive]` in `HoroPhysicsTests` and `HoroPhysicsStateWorldTests`.

### Runtime fixed-joint break monitoring

The owner can call `ConfigureJointBreak` between joined ticks to arm or
replace thresholds on a live fixed joint. Supply an empty optional to disarm.
Each supplied channel requires a finite positive threshold. Worlds with a
bound snapshot build reject this policy because the current state format
cannot resume it. Existing joints start unarmed. No scene-authoring format
changes are required. Rebuild consumers of the Physics headers.

With one solver substep, divide the magnitudes of the accumulated translation
and rotation impulses by the fixed quantum to obtain average force in newtons
and torque in newton metres. Sample active joints after the native update and
non-finite containment. A dormant solver cache contributes no measurement.
Strictly exceeding either threshold records a single event containing both
measurements and channel flags. This policy measures step averages and makes
no claim about instantaneous force peaks.

Arming reserves the full 256-event bound before the first monitored step.
A world accepts at most 256 armed joints. The owner orders crossed joints by
generation-qualified handle, retires them through the ordinary pair-filter
cleanup path and removes their Scene bindings before completed publication.
`ReadJointBreakEvents` copies the current batch without draining it. Consumers
use the exact world, scene, tick and retired constraint identity for correlation.
A newer publication invalidates access to the old batch. A previously copied
event remains an owned value. A short destination receives no partial data.

### Runtime multi-axis joints

`PhysicsConeTwistConstraint` pins the anchor origins, twists around local X
and bounds swing around local Y and Z with an elliptical cone. Each half angle
ranges from zero (locked) to pi (free). Twist bounds contain zero and lie in
[-pi, pi]. `PhysicsSixDofConstraint` uses independent XYZ translation and
rotation policies in the first anchor frame. Its swing limits form a pyramid,
so Y and Z can have asymmetric ranges. Translation uses meters and rotation
uses radians. Locked and free axes carry zero bounds. Limited axes require
a finite interval of positive width containing zero. Use Free for the entire
angular range or the entire representable translation range.

The pinned solver treats angular intervals strictly inside ±0.5 degrees as
locked and intervals extending past both ±179.5 degrees as free. A partial
limit in either tolerance band returns `OperationUnsupported`. Single-coordinate
readback is unavailable for both multi-axis kinds.

These runtime alternatives extend the descriptor because the old single-axis
parameters cannot express independent mobility. Rebuild consumers of the
descriptor and handle both alternatives in exhaustive visitors. Existing
construction and continuation formats retain their four joint kinds. Required
construction tracking rejects multi-axis creation before publication. In other
worlds a snapshot cannot bind a resident multi-axis joint. Serialized Scene
authoring remains unchanged.

Validation proves representation and owner consistency only;
admission separately requires exact-revision `PhysicsCapability::Constraints`
evidence before body resolution, lease retention or native creation. Unsupported,
temporarily unavailable and stale evidence remain distinct typed failures. Other
joint kinds need typed policy and qualification rather than approximation.

Canonical scene admission resolves both live body handles and converts each body-local
frame through that body's staged pose. Fixed joints preserve both frame orientations;
distance joints enforce their finite ordered minimum/maximum interval. Hinge and
slider joints use both complete frames and retain the declared signed axis. A joint owns
one native solver constraint until explicit owner-thread destruction or world reset,
unload or shutdown. Destruction checks the exact world and handle generation, removes
native ownership before its endpoints retire, and never revives an old handle.
Multiple joints on one body pair retain collision suppression until the last
suppressed joint is removed. The collision-pair lookup is immutable during a joined
solver tick; structural changes occur only outside that tick.

`PhysicsJointCollisionPolicy` defaults to disabling contacts between two connected
bodies. CanonicalV1's current scene object-layer filters are closed, so a request
to allow contacts between two body endpoints fails with `OperationUnsupported`;
it cannot silently claim to enable contacts. World-anchor joints have no second
body to filter. When scene collision profiles are enabled, their implementation
must qualify persistent-contact invalidation before enabling the allow policy.

Constraint solving inherits the immutable world's `PhysicsStepPolicy`. CanonicalV1
uses the qualified 10 velocity and 2 position iterations for the complete world;
individual constraints cannot override iteration counts. This keeps work budgets,
deterministic fingerprints and cross-backend behavior explicit. A future per-body
or per-constraint override requires a new typed capability/profile and qualification
matrix; passing native iteration fields through the descriptor is unsupported.

### Articulated body groups and pose handoff

For ragdolls and other articulated consumers, use one detached
`PrepareSceneGroup` transaction for topology and one `ReadDynamicBodyStates`
call for the complete set of dynamic poses. The integration owner keeps the ordered
mapping from its stable joint keys to generation-qualified body and constraint
handles. Physics owns simulation, constraint lifetime and copied body state.
Animation owns skeleton compatibility, authority mode, blending and recovery
under [ADR-061](../../adr/061-animation-ownership-update-order-and-clock.md).
Scene coordinates publication under
[ADR-087](../../adr/087-scene-to-physics-ownership-and-conversion.md).

1. Between joined ticks on the Physics owner thread, initialize each new body
   from the same committed pose, with explicit velocities and body-local anchors.
   Stage any retirement before `PrepareConstraints`. Bind endpoints using exact
   resident handles or handles reserved by this group. Keep the candidate mapping
   private through `ValidatePublication`. Publish it with the group at the host
   barrier. Destroying an unpublished preparation cancels it. Copy handles before
   releasing the preparation because its spans expire with it.
2. After a successful joined tick and before another preparation, pass that
   world's `PublishedTick()`, distinct dynamic handles in consumer order and
   caller-owned output to `ReadDynamicBodyStates` on the owner thread. A failed
   read leaves the output untouched. Discard the failed sample even if the buffer
   still holds a previous pose. Keep each required set within
   `PhysicsWorld::MaximumDynamicBodyReadback` (128). Separate reads have no
   shared commit guarantee. Static and kinematic transforms remain host inputs.
3. Before forwarding owned copies to workers, the integration owner validates
   scene, instance, skeleton, mapping generation, origin and tick. A body batch
   supplies the dynamic input to a pose override. It grants no write authority
   over Animation storage. On link replacement, discard all incident joint
   bindings and refresh the body mapping. Read again only after a new joined
   tick. Rebind the complete set on world replacement.

Individual body calls cost less staging space but can expose a partial chain.
A dedicated skeleton-aware Physics object would duplicate mapping lifetimes and
couple solver code to animation policy. The chosen seam costs bounded copy
storage and requires spare body and shape capacity while staging replacements.
Retiring joints release their constraint slots at publication.

This uses existing C++ contracts across headless and interactive hosts. Null
worlds cannot provide dynamic poses. Canonical runtime-only joint kinds retain
the authoring and snapshot restrictions above. This decision adds no serialized
format, motor policy or automatic transfer of solver caches. The
[chain handoff regression](../../../tests/unit/runtime/physics/PrefabPhysicsGroupTests.cpp)
runs in `HoroPrefabPhysicsGroupTests` with `[physics][native][prefab][handoff]`.

### Portable body intent and mass properties

Portable rigid-body intent stores motion, mass policy and initial velocities but no
runtime handle, world pose or native state. Scene conversion combines validated
intent with an admitted shape and world-frame pose into a runtime creation
descriptor. After publication, query snapshots expose current pose, velocities and
awake/sleeping evidence separately; they are not persistence input, creation policy,
mutation authority or a lifetime-extending body lease.

Mass properties are a separate Physics-owned semantic result. `PhysicsMass` applies
one uniform derived density to an admitted finite-volume contributor set so an
explicit total mass preserves the compound's geometric distribution; the derived
density must remain within the CanonicalV1 density envelope. `PhysicsDensity`
derives total mass directly in kg/m³. Each analytic contributor contributes volume,
center, and inertia in SI units, and Physics combines translated/rotated contributors
with the parallel-axis theorem before publishing one center-of-mass inertia tensor.
The bounded compound input is a borrowed span and is never retained. It does not
subtract overlapping regions or infer a collider from a render mesh. Exact cooked
shape artifacts may provide a complete `PhysicsMassPropertiesOverride`, which is
validated as finite positive mass and symmetric positive-definite inertia without
accepting native solver state. Empty, non-volumetric, overflowing, non-finite, or
invalid-inertia input fails before body publication; no value is clamped or silently
replaced.

## Trusted package and module contributions

The [package host](../extensions/plugin-system.md) resolves local trust,
dependencies, enabled contributions and target compatibility before activation.
A package manifest grants no Physics authority. Canonical Physics accepts data
and host-issued clients through the existing boundaries.

| Contribution | Owner and admission | Retirement |
|---|---|---|
| Collision geometry | Assets resolves the exact asset, subresource, content revision and target. Physics verifies the cooked artifact and owns its immutable shape lease. | A replacement is a new candidate. Existing worlds retain their leases until retirement. |
| Materials and surfaces | The host resolves stable slots, revisions and catalog mappings before world activation. Physics validates the mapping and retains its fingerprint. | A failed replacement leaves the prior mapping intact. A new generation must rebind the mapping. |
| Gameplay adapters | The host checks the module principal, permission and Scene activation before issuing the [gameplay context](../extensions/gameplay-runtime-integration.md#physics-execution-context-phy-0065). | Close the module cancellation fence before callbacks or code retirement. A replacement receives fresh grants. |

Only the joined world owner binds or revokes clients and publishes prepared
resources. Workers can prepare immutable data and retain completed result
values. They cannot register solver callbacks, native shapes, allocators or
contact listeners. The owner detaches cancelled admissions before reusing
registry capacity. Cancellation denies access even before the next owner
sweep. A retained client cannot acquire authority over its replacement.

Embedding native factories would make contact order, allocation ownership and
checkpoint compatibility depend on package code lifetime. Copying an entire
world per package would split collision authority. The shared solver instead
retains verified inputs and bounded, revocable client access. Unknown formats
or unsupported target profiles fail admission on desktop, headless and packaged
hosts. Null Physics exposes no solver client. Native code updates follow the
package host's restart policy unless a specific API proves safe unload.
Revocation alone does not authorize unloading a Physics binary. Canonical state
build binding currently requires process-static code lifetime.

## Shape Authoring, Cook And Runtime Boundary

[ADR-085](../../adr/085-physics-shape-authoring-cook-and-runtime-boundary.md)
separates typed authored collider descriptors, Physics-normalized cook input,
target-keyed Horo cook artifacts and immutable runtime shape leases. Scene and
gameplay data retain stable Horo asset/material/subshape IDs; source paths, native
Jolt types, pointers and serialized solver state do not cross the boundary.

`HoroEngine::PhysicsCollision` owns portable collision cooking, cooked
artifact validation and the shape cache. It links the Physics model and asset
catalog. The native world and the Destruction collision artifact pipeline
consume this target. Existing `HoroEngine::Physics` consumers inherit the
collision headers and symbols through its public link. The Gameplay Physics
SDK exports that same dependency.

Boxes, spheres, capsules and static planes use analytic descriptors. Convex hulls,
triangle meshes, height fields and compounds use bounded canonical geometry and
stable child/material mappings. Dynamic bodies accept primitives, convex hulls and
convex compounds; triangle meshes, height fields and static planes remain static.
Scale is validated and baked before cook rather than applied to runtime shapes.

The owner-thread immediate-query fixture admits an owned analytic compound with at
most 256 direct children. Each child has a stable fixture-local subshape ID, finite
body-local pose, material asset generation and slot, and collision layer, profile,
channel and query response. Native subshape paths are resolved through private
per-child user data before hits and contact observations are copied. Reordering
children leaves their Horo IDs unchanged. One-child native compounds may collapse
to their leaf; the adapter retains that child's metadata in this case. A fixture
copies its complete descriptor before native publication and releases it on
destruction, reset, scene unload or shutdown. Mixed sensor and solid children,
nested compounds, static-plane children and cooked-asset children are unsupported
by this immediate-query fixture. The authored scene/cooked-asset activation path
continues to report its existing explicit unsupported cases.

`PhysicsQueryFixtureDescriptor::shape` now selects one of the four analytic
primitive alternatives or `PhysicsCompoundShapeDescriptor`. Callers that held a
`PhysicsShapeDescriptor` should pass its concrete alternative with `std::visit`;
existing direct primitive fixture initializers remain valid. Query collection
examines a bounded native hit set before selecting `Any`, so per-child filters
cannot let an ignored child hide an admitted child.

The HeightField V1 tile cook consumes a bounded row-major sample grid with positive
horizontal spacing and vertical sample scale, plus one explicit hole bit and
material slot per cell. Hole cells carry no material identity. It publishes an
exact target-keyed artifact with verified bounds, table extents, source digest and
payload digest; the runtime loader owns canonical tables but performs no source
import or native solver construction. Each tile uses its own persistent
asset-local subresource ID. Cache eviction and shutdown release only the cache
retain, so a terrain-streaming replacement can prepare a new generation while
old readers hold their prior lease. Publication into a live world still belongs
to the Physics pre-step/aggregate scene barrier described below, not to the
offline cooker or cache.

Analytic authoring resolves one owned body-local pose and typed positive finite
scale into scale-free geometry before admission. Boxes admit component-wise
non-uniform scale. Spheres and capsules require uniform scale because an affine
non-uniform result is no longer that analytic kind. Static planes preserve their
exact equation by inverse-transpose normal transformation and signed-distance
renormalization. Degenerate, overflowing or non-finite results reject without
mutating the authored request; native backends never reinterpret these rules.

Cook identity binds semantic source and dependency digests to Horo shape/cooker
schemas, the canonical tolerance profile, target platform and the exact private
solver build fingerprint. Runtime activation consumes only validated artifacts;
it never imports or cooks source and never silently substitutes a primitive.
Shape replacement builds a candidate lease first and swaps body references only
at the Physics pre-step safe point, retaining old leases until all readers and
frames that can reference them have drained.

## Scene Conversion And Activation Ownership

[ADR-087](../../adr/087-scene-to-physics-ownership-and-conversion.md) makes
authored rigid-body components explicit body producers, collider components
explicit contributors to one named body shape and constraint components explicit
links between named body slots. Colliders, render meshes, primitives and hierarchy
never create implicit bodies; authoring conveniences persist complete component
bundles.

Physics owns `PhysicsScenePlanBuilder`, which consumes immutable typed scene data
and resolves body graphs, transforms, shape/material/filter dependencies,
constraints and stable writeback mappings without editor or native types. The host
injects Physics as a scene activation participant. It builds a closed detached
world candidate; neither workers nor editor code mutate the active world or publish
handles.

`RuntimeSceneService` owns the aggregate candidate and sole activation path.
`CommitDeferredLifecycleChanges` atomically publishes ECS storage, resource leases,
the Physics world and its generation-scoped binding table only after all fallible
work and final generation/budget validation succeed. Replacement failure destroys
only the candidate and leaves the prior scene/world/query state unchanged. The
first Physics tick occurs after the complete bundle is authoritative.

[ADR-137](../../adr/137-terrain-foliage-ownership-data-tier-and-lifecycle.md)
keeps terrain/foliage collision on this ownership path. Terrain supplies immutable
cooked shape-install descriptors tagged with exact dataset/tile/content generations;
Physics prepares and owns bodies, native shapes, thread affinity and retirement.
Terrain observes typed readiness/leases only and cannot mutate an active body or claim
collision ready from visual residency. Replacement publishes through the aggregate
scene/cell barrier and retains old Physics resources until Physics acknowledges release.

[ADR-141](../../adr/141-terrain-foliage-cross-system-ownership-and-readiness.md)
defines the receipt protocol for that barrier. Terrain lends a bounded immutable neutral
collision snapshot with exact Terrain/content/mutation/cell/request/origin evidence.
Physics validates and prepares its own shapes, bodies, filters and material mappings, then
returns generation-tagged Ready/Prepared/Published/Retired receipts. Prepared publication
executes at the Physics pre-step safe point into activation-scoped routing; ordinary
queries cannot discover it until RuntimeScene/World Streaming commits the aggregate root.
A stale snapshot/receipt or required Physics failure rolls back the candidate, never the
old collision world. Physics alone acknowledges retirement after steps, queries and shape/
body readers drain.

`PhysicsStaticTileAdmission` is the producer-side boundary for static collision tiles.
Terrain and World Streaming submit stable asset/subresource identities, a generation-scoped
producer token, an expected content version, an exact cooked shape reference, and finite
authored bounds. One tile admits one pending request. The owner reserves metadata capacity
before accepting, then returns an `Accepted` receipt that carries no collision readiness.
The execution owner rechecks that exact receipt and acknowledges activation, retirement,
failure, or cancellation separately. The admission object schedules no world or solver work.

A failed or cancelled replacement preserves the applied version. Retirement retains its
version fence until the producer closes, so a late submission cannot resurrect an old tile.
Producer close requires prior acknowledged retirement of active tiles and invalidates
remaining unactivated requests. A recycled producer slot has a new generation. This
producer contract complements the aggregate cell receipt. Native resource reclamation and
safe-point scheduling remain with the Physics execution owner.

### Streamed collision publication

The private `PhysicsStaticTileExecution` consumes an accepted receipt whose
producer authority matches the active Physics world. The owner resolves the
exact cache lease and supplies a rigid pose and an ordered Scene collision
binding. Static meshes admit up to 256 triangles and 768 vertices. Each
triangle has one authored subshape and one matching material slot.

HeightField V1 admits at most 128 cells including holes. The owner expands
the verified row-major samples with the cook's spacing, origin and vertical
scale before applying the rigid pose. Each solid cell splits along the
diagonal from minimum X and Z to maximum X and Z. Both upward-facing
triangles share one binding. The Scene supplies a distinct nonzero collider
slot for each solid cell in row-major order, with the tile subresource and
that cell's cooked material slot. Holes consume no binding and create no
triangles. Over-budget grids fail before scanning their tables.

Native triangle order is private. Queries and contacts recover the authored
evidence from each triangle's retained binding ordinal. The original lease
survives cache eviction. Restart construction profiles remain unsupported.
Run `HoroPhysicsTests '[heightfield-tile]'` with native Physics enabled to
check the diagonal, holes, material mapping, capacity, cancellation,
replacement, retirement and copied contact lifetime.

`Stage` constructs a detached group between joined steps. One world can have
one pending group. The old version remains queryable while replacement is
pending. Capacity must cover both the resident group and private candidate.
The Physics owner rechecks the exact receipt, world publication and cancellation
at `Publish`. It swaps the group through the existing broadphase barrier,
invalidates old query and event reads, then acknowledges the operation.
Only this path may retire the streamed shape. An old copied hit remains
an owned value with a stale body identity.

An admission failure or an abandoned preparation leaves the accepted request
available for retry or explicit cancellation. A revoked producer cannot
commit. World teardown aborts pending storage and releases native shapes
and their cache pins. A retained command can report its failed publication
to the original registry. The host retires the registry with its world
generation and never transfers its producer tokens to another world.

[ADR-144](../../adr/144-destruction-ownership-authority-state-and-runtime-geometry-boundary.md)
keeps fracture semantics outside Physics. Contacts are bounded tick/generation evidence;
they cannot mutate health, chunk membership or Scene structure from a solver callback.
Destruction consumes eligible evidence after the step and may stage a later transition.
Physics prepares only the exact pre-cooked convex chunk shapes/bodies named by that
transition, publishes them privately at its safe point and returns typed readiness to
the aggregate Scene commit. Core 1.0 performs no runtime mesh cutting, convex
decomposition, collision cook or fallback-shape invention.

[ADR-145](../../adr/145-destruction-source-chunk-geometry-collision-and-cook-ownership.md)
places canonical chunk geometry/connectivity and solver-neutral convex inputs in the DFR
artifact, not in Physics. Physics consumes one exact artifact/chunk/subshape revision,
validates dynamic-convex and mass/material/filter policy, and cooks a separately keyed
solver/profile/platform-private immutable shape artifact under ADR-085. It cannot alter
chunk topology/identity or substitute a box/mesh/recomputed hull; Destruction cannot
serialize Jolt data or claim a native shape ready.

[ADR-146](../../adr/146-destruction-runtime-activation-physics-cleanup-and-rollback.md)
defines the runtime body transaction. Contact callbacks append only bounded immutable
evidence; Destruction consumes it after the step and plans a later transition. Physics
prepares exact pre-cooked chunk bodies privately, applies staged initial impulses and
installs them at the pre-step safe point into transition-ticket routing. Ordinary queries
continue to resolve the old root until RuntimeScene aggregate commit. Before that commit,
cancel/failure retires only the candidate after readers drain; after it, recovery is a
new transaction rather than restoration of old native handles. Solver sleep cannot
authorize canonical chunk cleanup.

## Character Query Boundary

[ADR-089](../../adr/089-character-controller-ownership-implementation-and-update-order.md)
keeps the Horo Character domain behind the initial `HoroEngine::Physics` target but
does not expose Jolt Character classes or add a replaceable backend ABI. One scene-
owned `CharacterWorld` implements the bounded Horo overlap/support/carry/sweep/
slide/step/ground algorithm against a read-only, tick/world-generation-affine
`CharacterPhysicsQueryContext`.

The private adapter maps Horo capsule queries, filter/material evidence and staged
impulses/presence targets to Jolt narrowphase/body commands. Native collectors do
not run gameplay or mutate bodies. A private adapter/solver replacement must
reproduce Horo golden semantics and requalify determinism/performance.

Character movement stages before the Physics step from committed bodies, admitted
kinematic targets and support point-velocity evidence. Physics then applies staged
commands and steps once. Post-Physics Character work finalizes support/attachment
and publishes the collision root with tick commit; it never performs a second move.

[ADR-090](../../adr/090-character-dynamic-body-visibility-push-and-proxy-policy.md)
separates dynamic query visibility, one-way staged impulses and optional solver
visibility. In `BidirectionalProxy`, Physics privately owns one derived kinematic
capsule proxy per admitted Character. The proxy collides only with selected dynamics,
is not a public/authored body and never becomes transform authority. Physics reduces
post-step proxy contacts into bounded stable Horo reaction evidence; Character may
consume committed evidence on the next tick through its ordinary sweep solver.

One-way impulses and proxy solver impulses are mutually exclusive for a pair. Proxy
creation, target updates, filter/schema generations, contact evidence and retirement
are part of the same scene/world/Character lifecycle and fail closed when the exact
capability or qualified determinism tier is unavailable.

[ADR-092](../../adr/092-character-controller-determinism-and-state-composition.md)
requires every Character checkpoint to bind one exact committed Physics/world
checkpoint, tick, origin, structure and determinism fingerprint. Stable support-body
bindings resolve against that detached Physics candidate during restore. Character
cannot restore independently or persist Jolt bodies, proxy state, manifolds, query
caches or native IDs. Aggregate failure leaves the active Scene/Physics/Character
bundle unchanged.

## Fixed-Step Pipeline

One physics tick:

1. apply deferred body, shape, and constraint changes
2. copy kinematic targets from scene transforms
3. apply forces, impulses, and controller commands
4. run broadphase
5. generate and update contact manifolds
6. solve constraints
7. integrate dynamic bodies
8. write dynamic results to runtime transform state
9. produce bounded collision and trigger events
10. record metrics and debug snapshot

Physics uses the fixed delta provided by
[Runtime Lifecycle](./runtime-lifecycle.md). It does not measure wall time
internally.

## Body Modes

| Mode | Transform authority |
|---|---|
| Static | Scene definition; changes rebuild or update the physics representation |
| Kinematic | Scene/gameplay target drives physics |
| Dynamic | Physics result drives runtime transform |

Conflicting writes are rejected or ordered by an explicit controller contract.
A dynamic body cannot also be silently overwritten by an arbitrary transform
system after the physics step.

The backend-neutral `PhysicsBodyTransformAuthority` contract keeps the authored
seed, runtime pose and completed solver evidence as separate values. It retains
copied scene data only; it never owns a `SceneDocument` pointer and dynamic
publication never mutates the authored seed. Rendered transforms are a
presentation projection and are not an additional authority.

Static scene updates and kinematic targets are tick-addressed commands. Static
updates apply once at `ApplyDeferredPreStep`, before broadphase work, and carry
an explicit `UpdateBroadphase` or `Rebuild` policy. Kinematic targets apply once
at `CopyKinematicTargets`; the command is consumed by its exact fixed tick and
is never sampled from render cadence. A direct host transform write is rejected
with `physics.transform.authority_violation` for every active body. Dynamic
motion can cross that boundary only as an explicit `Teleport` or `Reset`
command at the pre-step safe point.

Dynamic poses are accepted only as `PhysicsDynamicTransformSnapshot` values
whose tick has completed. Publication updates runtime evidence after the
solver boundary and leaves the authored seed unchanged. A missing or stale
snapshot remains a typed read failure; no caller can infer a partially stepped
body as an authoritative transform.

`PhysicsBodyTransformAuthority` also owns a bounded presentation history in its
pre-reserved body records. After applying a fixed tick and publishing one copied
solver snapshot for every dynamic body, its owner commits that tick's complete
pose set with `CommitInterpolationTick`. The commit validates the entire set
before changing any previous/current endpoint. Static and kinematic poses join
the same completed-tick set; no renderer call advances or mutates simulation.
An owner-thread `InterpolationEndpoints` read returns an independent Horo value
that remains usable after later ticks or world retirement. Presentation may
evaluate that copy on any thread with finite `alpha` in `[0, 1]`; translation
uses linear interpolation, rotation uses shortest-path spherical interpolation,
and unbounded extrapolation is rejected. The first tick or a gap/discontinuity
returns the current completed pose for every render rate.

An explicit dynamic teleport/reset or static rebuild/update breaks history
continuity. Restore and reload invalidate the published pair immediately, so
presentation cannot consume a pre-restore pose while awaiting new solver evidence.
The next successful completed tick starts with equal previous/current endpoints,
never interpolating across the jump. A host-coordinated
origin shift at a completed-tick safe point translates both retained endpoints
and the detached runtime pose by the same finite delta and advances the origin
generation; queued transform commands must first be drained or translated by
their owner. This value operation does not itself rebase the native solver,
which remains unsupported by the current canonical world capability. Reloads
that construct a new authority candidate begin with empty history. Authored
poses remain separate from presentation and are not rewritten by solver
publication or origin rebasing.

## Dynamic Body Inputs

`PhysicsBodyDynamicsCommand` is the backend-neutral fixed-tick contract for dynamic
forces, impulses, torques, angular impulses, per-body gravity scale and linear or
angular velocity controls. Commands carry the exact tick, scene generation,
generation-checked body handle, stable source and source-owned sequence. A receiving
world revalidates that complete frame and the live dynamic-body generation before
bounded queue admission; producer timing, worker completion and native body IDs are
never ordering inputs.

Linear force and torque are SI rates integrated exactly once by the owning fixed
tick. Linear and angular impulses are instantaneous SI changes and are never scaled
by render delta or applied a second time during presentation. An optional force or
impulse application point is an absolute coordinate in the active world's local-origin
meter frame, never a body-relative offset; absence means center of mass. Gravity scale multiplies the world's immutable gravity
vector and does not mutate world settings. Version one admits finite non-negative
gravity scales through `100`.

Velocity controls explicitly select set or additive semantics. Their vectors must
fit the body's admitted linear/angular speed ceilings; the live owner also validates
the resulting value for an additive command before mutation. Static and kinematic
bodies reject this physical-input contract because their transform authority remains
host-owned. Every command names `WakeIfSleeping` or `PreserveSleeping`; zero-valued
commands are valid and the latter policy never creates an implicit wake transition.
Unknown modes, stale handles, wrong scene/tick affinity, non-finite inputs and values
outside the CanonicalV1 command bounds fail before solver mutation.

## Continuous Collision And Tunnelling

CanonicalV1 admits `Discrete` and `LinearCast` motion quality. The latter uses the
pinned solver's actual integrated linear displacement, not an estimated pre-step
velocity or a renderer delta. The initial world default and dimensionless inner-radius
threshold/maximum-penetration fractions belong to `PhysicsStepPolicy`: defaults are
`Discrete`, `0.75` and `0.25`; admitted fractions are finite in `(0, 1]`. Native
penetration is also capped by the existing penetration slop. No angular sweep is
provided: fast rotation, sensors, kinematic motion, and shapes without a positive
inner radius are outside the CCD support claim.

`PhysicsBodyContinuousCollision` owns an optional mode override. Absence inherits the
world default for eligible dynamic, non-sensor shapes; other inherited bodies stay
explicitly discrete. An explicit `LinearCast` request on an ineligible body fails with
`OperationUnsupported` before native body allocation or mutation. Unknown modes also
fail. Per-body thresholds are unavailable: the threshold is one world-owned policy,
not an approximation based on a copied velocity. Analytic, admitted positive-inner-radius
shapes and compounds use the same native eligibility proof; static-only cooked shapes
retain their separate shape/motion admission contract.

A body mode replacement uses the existing tick-addressed `PhysicsBodyMutation`,
including an empty override to restore inheritance. Effective world mode/threshold
replacement uses `PhysicsStructuralCommand::continuousCollision` on an exact
`Change/World` key. A command cannot carry both payloads. Only one world replacement
per tick is admitted. Both paths use the bounded existing command queue, exact world,
scene, tick and producer ordering; no second scheduler or settings registry exists.
All eligible commands revalidate before the first pre-step native mutation. The owner
applies them between joined native steps, never from a contact callback. Changing
mode wakes affected moving bodies and invalidates their native contact cache; changing
world fractions wakes/reconciles every affected CCD body. Body handles and current
poses/velocities are retained. Constrained body policy edits keep the existing explicit
unsupported reconciliation result. A pending detached body preparation must complete
before a world replacement or fixed step can execute.

`ReadContinuousCollision` copies effective policy and a world-lifetime revision;
`ReadSceneBodyReconciliation` also copies the native effective mode. The original
`PhysicsWorldSettings` snapshot and identity remain immutable. Effective revision
advances once for a changed world policy, not an identical request. Reads require the
owner lane outside stepping and fail after teardown; Null/omitted compositions cannot
fabricate policy evidence. Runtime commands and effective policy are required inputs
for future checkpoint compatibility, not replacements for an immutable initial-settings
identity or a complete determinism receipt.

The canonical thin-wall regression advances a 0.2-m-wide body at 400 m/s through a
0.05-m-thick static obstacle at 60 Hz. Discrete motion tunnels; `LinearCast` resolves
the encounter. Repeated identical native runs compare exact copied state within
ADR-088's `SameMachineDiagnostic` tier only; they do not promote cross-platform or
whole-product rollback support. A 24-pair Release workload measures only the native
fixed step (construction/readback/assertions excluded), reports the actual totals and
ratio, and gates CCD cost at at most 32 times that discrete fixture baseline. The
budget is a fixture-specific qualification guard, not a frame-wide performance claim.

Migration: world settings canonical encoding advances from schema 2 (34 words) to
schema 3 (36 words), including both CCD fractions. Old settings/checkpoint identity
must not be reinterpreted as schema 3; hosts rebuild from validated settings and
requalify exact fingerprints. Existing discrete defaults are behavior-preserving.
Body descriptors, mutation envelopes, reconciliation and the capability array gain
additive owned fields/`ContinuousCollision`; binary consumers must rebuild, and
exhaustive capability consumers must add the new value. The new public header has
one existing Physics target owner and installed consumer coverage. Durable Scene
schemas are unchanged: their existing conversion inherits the world default; this
change does not add a stringly editor authoring property or invent a persistence
version for the portable descriptor.

## Sleeping, Activation And Island Observations

Scene-body creation now defaults moving bodies to `PhysicsInitialBodyActivity::Awake`.
This corrects the prior implicit dormant creation behavior: existing scene activation
callers need no new input and dynamic bodies begin responding to gravity on the first
tick. Callers deliberately preparing dormant moving bodies must explicitly select
`Sleeping`, with exactly zero linear and angular velocity. Static or unknown initial
sleep requests fail with `OperationUnsupported`; nonzero sleeping velocities fail
with `DescriptorInvalid` before native allocation. Sleep-disabled world profiles
remain unqualified and cannot implicitly admit dormant bodies.

Automatic sleep belongs to the immutable CanonicalV1 solver policy: point motion
below `0.03 m/s` for `0.5 s`. It is not a scene-unload, entity-removal or persistence
signal. The existing wake-only `PhysicsBodyMutation` is admitted between ticks and
applies at the named pre-step safe point. Wake-only requests also support constrained
moving bodies; the solver propagates activation through connected bodies during the
joined step. Policy edits on constrained bodies remain unsupported. Static wake
requests fail; a repeated wake remains safe. Shape/mode/mass/velocity edits retain
the established wake rules, while damping-only edits preserve sleeping activity.
Forced live-body sleep, per-body sleep threshold overrides and island-wide commands
are unsupported rather than approximated by zeroing velocity or deleting bodies.

`PhysicsBodyActivity::Static` distinguishes bodies outside the activation lifecycle
from sleeping moving bodies. Consumers with exhaustive activity switches must add
this case; durable authored schemas and existing enum values remain unchanged.
`ReadSceneBodyReconciliation` returns copied per-body activity. `ReadSceneActivation`
returns the current exact world generation and static/awake-moving/sleeping-moving
scene-body counts, excluding query fixtures. Both require the owner thread, a live
canonical world and a safe point outside stepping; neither retains native resources.
Counts are bounded by resident bodies and require no successful-path allocation.
They describe current state, not a historical completed-tick publication. Copies
remain inert after reset/unload/shutdown, while new reads fail with typed lifecycle
errors. Null reports `CapabilityUnavailable` rather than inventing an empty solver.

Island counts, membership, stable IDs and lifetime are deliberately unavailable in
this initial contract. The observation's optional island count is absent, including
for an empty world; zero must never imply qualified island evidence. Horo exposes no
native island container or identity, and gameplay cannot infer durable ownership or
entity retirement from solver connectivity. Origin rebasing remains unsupported and
must later prove sleep preservation under its own transaction contract.

## Structural Changes

Creating or removing bodies, changing shapes, and modifying constraints while
the world is stepping are deferred through a physics command buffer.

Commands carry scene and generation identity. Late commands targeting an
unloaded scene or stale entity are discarded with diagnostics.

## Collision And Trigger Events

Tick events include:

- contact began
- contact persisted where requested
- contact ended
- trigger entered
- trigger exited

The native adapter copies body/shape handles, authored subshape and material
evidence, filter-schema generation, contact positions on both shapes, normals,
penetration and sensor state while the solver callback owns a locked manifold.
Each pair retains at most four distinct points in canonical Horo-value order;
additional native or multi-manifold evidence contributes to a saturating
omitted-point count without growing callback storage; repeated omitted evidence
may be counted again across callbacks. Negative penetration remains
valid speculative-contact evidence. Solid points may carry an explicitly named
pre-solve normal-impulse estimate; absent evidence (including sensors) is not a
zero applied impulse. The pinned solver's contact listener runs before its solver,
so actual applied post-step impulses are deliberately unavailable through this
callback. The bounded estimate uses the pinned solver's fixed four-iteration
two-body estimator and is not exact under multi-body interaction. No native body,
manifold pointer, callback-order token or consumer call crosses that boundary.
After the solver joins, Physics canonically orders each pair by its typed Horo
endpoint identity, coalesces duplicate manifold callbacks, and reconciles the
current pair set against the prior published set. A solid pair emits exactly one
`ContactBegin`, zero or more `ContactPersist`, and one `ContactEnd` over its
overlap lifetime. A sensor pair emits `TriggerEnter` and `TriggerExit` only;
sensors never receive a physical response. A solid shape therefore remains a
contact record even when its material/filter data is otherwise optional.

Events are stored in a world-owned bounded double buffer and consumed during the
declared post-physics phase. The owner swaps the immutable completed buffer only
after reconciliation, so no consumer observes native callback memory or a
partially reduced lifecycle table. They are not individually published to the
process-wide data bus.

An immersive editor agent admitted under
[ADR-172](../../adr/172-immersive-agent-ownership-authoring-mode-and-risk.md)
may consume bounded, generation-checked query or contact summaries as context.
Physics events remain simulation facts: contact, overlap, grab and throw evidence
never grants agent intent, proposal approval or solver-mutation authority.

`maximumInFlightPairs` bounds copied callback evidence and `maximumEvents` bounds
the published records. `PhysicsEventOverflowPolicy::DropNewest` retains the
canonical output prefix, increments dropped-record telemetry, emits one bounded
event diagnostic summary and advances the lifecycle table from the retained
evidence. `FailTick` suppresses that tick's event publication and fails the
world while preserving the prior coherent publication. Neither policy grows a
callback buffer, invokes a consumer from the solver, or leaves solver-owned
manifold storage in the event result.

The public `PhysicsContactSummary` migrated from one representative
`position/normal/penetrationDepthMeters/normalImpulseNewtonSeconds` tuple to
`pointCount`, `points[0..pointCount)` and `omittedPointCount`. Callers must read
the bounded array and distinguish absent `normalImpulseEstimateNewtonSeconds`
from an estimated zero; the old zero placeholder was not a measured impulse.

## Queries

Supported queries include ray, shape cast, overlap, and point tests.

Queries declare:

- target world and scene generation
- one stable project query channel plus explicit typed selectors where applicable
- whether triggers are included
- maximum result count
- ordering guarantee

The typed baseline represents ray, resident-shape sweep, resident-shape overlap
and point geometry as a closed variant. Every descriptor owns its geometry and
bounded selectors; it contains no native filter, callback or borrowed result
storage. A descriptor names one exact `PhysicsWorldId` and non-zero scene
generation. Resident shape/body selectors remain non-owning generation-checked
handles and are revalidated by the receiving world.

Rays, resident sweeps and inline capsule sweeps require a unit direction and
positive finite `maximumDistanceMeters` at most the diagonal of the hard
ADR-084 local cube. This inclusive limit is
`2.0F * MaximumPhysicsLocalHalfExtentMeters * std::numbers::sqrt3_v<float>`
(about 28,377.92 m). It covers every segment between two local points.
It limits travel alone, independent of narrower body admission settings.
Very long finite casts can overflow single-precision intersection products
and report a false miss. Immediate and batch validation return
`DescriptorInvalid` for excessive travel before execution or reservation.
Callers using a large finite sentinel for an unbounded cast must supply a
local segment length when upgrading. No persisted data or ABI changes.

`Closest` and `Any` admit exactly one result; `Any` uses the same deterministic
closest-first winner as `Closest` while expressing that only one admissible hit is
needed. `All` admits at most the descriptor's bounded maximum.
`ThroughFirstBlock` first orders all admitted evidence, then retains overlaps through
the closest blocking hit. The CanonicalV1 public hit ceiling is
`1024`; exceeding it fails admission instead of allocating or truncating silently.
When caller-provided storage cannot retain every contractually selected hit, the
result reports `truncated` explicitly.

Public ordering is closest distance first. Exact-distance ties order `Block`
before `Overlap`, then body slot/generation, shape slot/generation, stable
subshape identity, hit position/optional normal and exact material
asset/generation/slot evidence. Native
broadphase order, native IDs, pointers and face indexes never participate. Hits
with identical public evidence are equivalent; implementations may coalesce them
but cannot expose traversal order as a further tie-break.

Hits copy stable body, shape, layer, profile, query-channel, schema, optional
subshape and optional material evidence into caller-owned bounded storage. They
do not extend world, schema, shape or material leases. A missing geometric hit is
a successful zero-hit result; stale world/scene/filter generations and malformed
evidence are typed errors.

The Physics-owned query/event capability is issued by an active canonical world.
Each copy names one exact world generation and a never-reused capability generation.
At most 256 usable capability states may be issued by one world at once; expired or
explicitly revoked states release their admission slot.
The host decides which client receives it and may explicitly revoke it; Physics
does not decide module permissions. The host may issue the existing capability
with an explicit cancellation token; module/Scene/play retirement closes that
fence before storage destruction. Client and queued-batch access check the same
fence. A committed batch completion remains immutable after cancellation or world
retirement, while a pending batch becomes terminal. Batch polling is thread-safe
and never dereferences the retired world. Gameplay host binding and SDK migration
are specified in [Gameplay Runtime Integration](../extensions/gameplay-runtime-integration.md)
and [its migration guide](../../guides/gameplay-physics-capability-migration.md).
A command carries that identity and the exact
completed publication revision. Query submission is synchronous owner-thread
immediate execution and returns the completed tick/revision with bounded hit
metadata. Snapshot and asynchronous submission remain unsupported until a
qualified snapshot provider exists. World reset, retirement or replacement makes
retained capabilities stale; explicit revocation returns a distinct error.
The query revision prevents an unnoticed fixed-tick publication or immediate body/fixture
change between capture and admission. A successful structural edit advances the
revision and invalidates the older event read until another tick completes. The query
still samples the current owner-thread broadphase, whose own generation is reported
in `PhysicsQueryResult`.

The event reader accepts only the latest completed tick and revision, copying at
most the caller's bound into caller-owned records and reporting the exact count
omitted by caller storage separately from the published projection-drop count.
Clients can also read events for a bounded list of exact body handles. This read
preserves publication order and counts each matching record once against the
caller's bound, even when both endpoints are in the list.
Producer drops still describe the whole tick. Existing unfiltered callers retain
the same request and result types.
Earlier ticks are not readable through this
capability. It cannot run during stepping or from a solver/tick callback, and
returns no borrowed projection span. Both paths validate capability and world identity on
every access. They share Physics's owner-thread boundary; no client handle extends
the world or solver lifetime.

Capability callers caching a publication marker across fixture or body admission/removal
must recapture it before submitting another query. Event consumers must wait for the
next completed tick after that edit. `PhysicsEventReadCompletion::omittedRecordCount`
adds an exact caller-bound count; existing `truncated` checks remain valid.
When the 64-bit publication revision is exhausted, the next structural edit or
fixed tick fails with `physics.generation.exhausted` before mutating the world or
publishing another snapshot. Revision zero is never reused for an active world.

Immediate and queued batch queries execute on the physics owner thread outside a
step. The current native solver path does not publish an immutable broadphase or
shape lease set, so parallel solver reads and off-thread query execution remain
unsupported. Immediate callers must account for the resident-body admission and Project-table authority rules below. Consumers needing
non-blocking completion may submit the batch through their existing world-bound
capability, arrange one owner-thread `ProcessQueryBatch` safe point, and poll the
returned handle from any thread. Result handles own copied hits and never keep the
world or native solver alive.

CanonicalV1 owner-thread queries admit both bounded analytic query fixtures (box,
sphere, capsule, plane and qualified compounds) and resident scene bodies. Resident
admission requires an explicit retained collision binding, an installed normalized
Project schema, an enabled channel and the exact bound profile with querying enabled.
No default profile is substituted. Missing bindings or unavailable query responses
exclude a body; unknown required selectors reject the operation without partial hits.
Sensors yield Overlap and obey trigger and blocking-only selectors. A resident hit
copies stable body, shape, profile, layer and schema generation. Exactly one retained
collider supplies its optional authored subshape; exactly one material on that collider
supplies material evidence. Multiple colliders or materials remain explicit absence,
never a native subshape path reinterpreted as authored identity. Character's declared
material fallback remains authoritative when hit material is absent.

Fixture creation and retirement remain owner-thread operations outside a fixed step.
The native body filter applies selectors before callbacks; fixed collectors retain at
most 1024 total hits across all passes. Queries fail on overflow, without publishing
partial output. The scene generation must match the last completed publication.

`PhysicsQueryDescriptor::bodyPoseFrame` optionally owns one generation-checked body
and shape, its captured source pose, predicted pose, source publication revision and
next consuming tick. It is supported only for capsule overlap and sweep queries.
Both poses must be finite, normalized and within the Physics local-origin envelope.
The source must match the exact live resident body and current publication; selectors
must admit that body. Stale identities, publication, tick or source pose fail closed;
unsupported geometry or unavailable framed body reports a typed failure. Null and
native-omitted compositions retain their unavailable capability behavior.

The canonical adapter first queries all other bodies at captured poses, then rigidly
maps the capsule into the framed body's source coordinates and queries only that
body. It transforms copied contact points and normals back before shared bounded
projection. The typed `CoMovingCarry` participation is capsule-sweep-only: it validates
the same exact frame but omits that support from its own transport sweep. This avoids
an upward support's predicted pose penetrating the capsule's pre-transport start;
unrelated body filters remain unchanged. Ordinary intent, clearance and grounding use
`PredictedPose` participation and still collide with that support at its predicted pose.
No native body pose, solver publication, resident binding or shared shape
is mutated, and no shape is allocated. This is one synchronous owner-thread query,
not an immutable solver snapshot or general predicted world.

Migration for CHR-003.4: unframed queries now include explicitly bound resident scene
bodies, so callers must not combine duplicate resident and fixture representations of
the same obstacle. Installed Project tables now govern legacy fixture admission and
responses as well; qualification callers without a table retain their explicit fixture
metadata. `CharacterPhysicsQueryAdapter` advertises `PredictedBodyPose`; custom
Character providers must opt in and honor the optional owned frame on every overlap
and sweep request. The clearance-only provider remains `CapturedOnly` and rejects a
frame. Character forwards one prepared frame through carry, transported shape clearance,
intent, step and ground queries. A simultaneous shape change additionally checks its
captured start before the transported endpoint; this unframed start check retains
existing captured-obstacle clearance. Callbacks cannot retain borrowed storage.

## Layers And Filtering

[ADR-086](../../adr/086-collision-layer-profile-and-query-channel-policy.md)
defines separate opaque 128-bit `CollisionLayerId`, `CollisionProfileId` and
`PhysicsQueryChannelId` values. They are project-stable identities; display names,
list positions, serialized bitmasks and Jolt object-layer values are not identity.

The committed project collision schema owns one complete symmetric layer-pair
matrix. `Ignore` rejects simulation, `Overlap` detects without solver response and
`Block` admits contact solving. Every complete reusable profile selects exactly one
simulation layer and an explicit `Ignore`/`Overlap`/`Block` response for every
query channel. Simulation and query responses are distinct enum types and cannot
be substituted for one another.

Scene preparation validates exact profile/channel references and acquires an
immutable schema generation. The world deterministically compiles dense indices,
bitsets, broadphase partitions and native adapters as private state. Immediate
queries use the active generation; snapshot queries lease the captured generation.
Unknown IDs, missing/asymmetric entries and unsupported runtime changes fail with
typed diagnostics rather than using the project's authoring default.

Semantic schema changes build complete candidate tables and publish atomically at
the Physics pre-step safe point. Bodies retain typed IDs plus schema generation,
and every debug/event/query projection translates private indices back to Horo IDs.

### Captured Simulation Composition And CCD Migration

`PhysicsRuntime::PrepareWorld(settings, PhysicsWorldSimulationBinding)` explicitly
captures one `shared_ptr<const NormalizedCollisionSchema>` and its nonzero generation.
An absent owner requires generation zero and deliberately leaves simulation closed.
The existing one-argument call remains this closed composition; it does not install
an authoring default or claim CCD contact support. Application composition supplies
the validated Project schema. Scene activation captures the same binding in
`PhysicsSceneActivationSettings::simulation`, checks its generation against the
activation authority, and propagates exact authored collider profiles into bodies.
Existing compiled clients must rebuild for the extended preparation signature; the
source default argument preserves only explicit closed-world composition. Changing
the schema requires preparing a replacement detached Scene/world; the
current implementation does not mutate the captured table in place.

`PhysicsSceneBodyDescriptor::collision` selects one exact profile, hence its one
project layer, and owns optional collider metadata. The initial canonical compound
realization rejects mixed profiles and mixed sensor/solid contributors. A primitive
analytic collider has no authored subresource identity. Resolved material references
without generation evidence remain explicitly absent in the native projection;
neither native child ordinals nor asset hashes manufacture authored identities.
Caller-supplied retained material evidence requires an exact nonzero generation.
Replacing a body shape that retains authored collider metadata requires detached
recreation with a fresh binding, preserving the old body on rejection. An eligible
positive LinearCast request on a missing or simulation-disabled binding
fails before body publication, including body and world safe-point transitions.

The private adapter compiles at most 64 layer rows plus a reserved rejecting row
zero. Callback lookups use immutable bounded arrays, with no allocation, locks or
ambient schema registration. Ignore rejects contact; Overlap uses native sensor
settings; Block retains native solver response. Layer motion/sensor eligibility is
checked before allocation and again on a motion transition.

Scene shapes, scene bodies and query fixtures share one world-owned never-reused
slot issuer. Failed preparation burns slots instead of allowing stale attachment
aliases. Resident body indices retain full native IDs and Horo world generations;
retirement invalidates indices before destruction. Private query views borrow those
records, immutable table and shapes only during a joined synchronous world operation.
They cannot outlive the operation or bypass publication/shutdown fencing. The private
simulation view supplies exact profile/channel lookup, query-enabled policy, native
row-to-layer translation and captured filter generation. Unknown profile/channel
lookups return absence. A valid query-disabled profile returns Ignore. Captured filter
generation is independent of fixture inventory/query publication revisions.

For an installed Project table, mixed Scene and legacy fixture queries must validate
the required channel and contributor profile against that one authority before
collection; unknown IDs reject the operation without partial results. The deliberately
uninstalled fixture composition retains explicit fixture metadata for its existing
qualification seam, without claiming Project-table authority. Resident projection follows the immediate-query contract above; CCD qualification alone does not prove it. The body's retained `sensor` flag
means actual body sensor intent; a pair-specific Overlap response does not manufacture
a permanent sensor property or authored child/material identity.

## Determinism

[ADR-088](../../adr/088-physics-determinism-capability-and-support-tiers.md)
defines four fail-closed capability tiers: `Unspecified`, development-only
`SameMachineDiagnostic`, the 1.0 target `SameBuildSamePlatform`, and future
`CrossPlatformQualified`. The current architecture decision does not itself mark a
shipping tuple qualified; PHY-007.2/.3/.5/.8 ordering, state, replay and evidence
gates must pass first.

Compatibility is an exact versioned fingerprint over shipped participating module
bytes, pinned solver source/defines, compiler/ABI/ISA/FP/job profile, Horo Physics
algorithms/schemas, fixed delta, content/filter/shape/material/package manifests,
initial state and ordered command protocol. Tier 2 requires identical fingerprints
and a qualified platform class. Tier 3 uses separate member fingerprints plus one
explicit pairwise-evidenced compatibility group; enabling Jolt's cross-platform
define locally creates no claim.

The configured build fingerprint includes public headers visible to the native
Physics, authoring, model and collision compiler recipes. It tracks the
original source headers behind their staged include roots. All headers in those
roots participate, regardless of which preprocessor branches the compiler used.
The inventory also includes the Physics runtime, model, collision and state
target definitions. The generated compiler recipes record changes in how the
rest of the build configures those targets.
The build selects candidate Physics and Jolt recipes before decoding compiler
arguments. That selection keeps its timestamp when its contents match, so
unrelated changes to the complete compilation database do not rerun
fingerprint generation when the database records target outputs.
Each staged include root publishes a content-stable list of its owned headers.
The fingerprint step tracks the lists it can see through its compiler recipes,
so adding or removing unrelated Editor headers leaves it current. A build
with a direct repository include root tracks repository-wide membership.
The inventory change replaces existing build fingerprints once. Exact-build
artifacts and qualification evidence from the prior inventory must be generated
again before use with the new fingerprint.

Initial state and every mutation use stable Horo identity/order/seed and tick-indexed
command frames. Included checkpoints, body/constraint state, events, writeback,
origin and command results compare exact canonical encodings. Raw callback, native
enumeration and broadphase query order are excluded; an authoritative Horo query
must revalidate/canonicalize/sort results before it can influence simulation.

`PhysicsCommandOrderKey` is the single structural-command ordering authority. Its
version, simulation tick, Physics world generation, scene generation, semantic
target class, stable Horo target identity, command kind, stable source identity and
source-owned per-tick sequence form the canonical comparison tuple. The bounded
world queue admits future tick-indexed commands in any producer insertion order and
sorts in-place on the Physics owner thread before observation or native mutation.
Duplicate source positions, missing source predecessors, completed ticks and stale
world/scene generations reject the complete frame without changing the previously
published tick. Native IDs, pointers, container iteration, worker completion and
admission timing are not ordering inputs.

`PhysicsSeedPolicy` records the exact algorithm and version, immutable policy
revision, explicit root/session seeds and owning world generation. Randomness is
derived purely from that policy plus a named `PhysicsRandomStreamId`, stable
consumption owner and non-zero owner-controlled sequence. The policy has one fixed
little-endian encoding for later build/session fingerprint composition. Physics
does not read a process-global RNG, wall clock, process/thread identity or worker
schedule, and the derivation API owns no mutable hidden consumption state.

CanonicalV1 remains serial and uses the normal non-cross-platform build. Parallel
stepping or a future `CrossPlatformDeterministicV1` profile needs a new fingerprint,
performance/support matrix and qualification. Determinism alone does not authorize
rollback or lockstep; complete Horo snapshots, structural resimulation, history,
side-effect and Network authority contracts remain separate.

## Threading

The initial canonical model has one physics owner thread within the fixed tick.
Runtime creation, world activation, structural admission, native stepping and
publication stay on that thread; foreign mutable calls return the typed
`physics.thread_affinity.violation` error. Read-only published-tick snapshots are
the only current cross-thread world call.

Optional solver-neutral child work is admitted as an immutable per-tick batch and
dispatched through an injected Horo `JobSystem`. Workers may touch only job-owned
or privately synchronized data; they cannot mutate world structure, retain world
or adapter references, publish results, or begin the next tick. The owning
`TaskGroup` applies one finite deadline, cooperatively cancels on timeout/failure,
and drains every accepted child before `AdvanceFixedTick` returns. Publication
occurs only after a successful join. A child failure moves the world to `Failed`
once, leaves the prior publication intact and clears the simulating guard before
control returns; shutdown can then retire the world without live captures.

Internal parallelism may be expanded behind the world interface when:

- dependency order remains deterministic within the declared contract
- component storage is not accessed concurrently without snapshots
- task completion is joined before results are published
- shutdown and scene unload cancel or join all physics tasks

Gameplay code does not retain references into solver-owned temporary memory.

## Reload And Play Mode

Entering editor play creates a play-session physics world from the runtime scene
definition. Stopping play destroys it without modifying authoring transforms.

Reload rebuilds physics state by default. Preservation of velocity or sleep
state requires a typed policy keyed by stable object ID.

`PhysicsPlayWorldSession` supplies the Physics-owned part of this contract. A host
passes a matching immutable `RuntimeSceneDefinition` and resolved
`RuntimeSceneView` to `Prepare` between fixed ticks. Physics builds an unpublished
candidate with its own world identity and copied body poses; it retains neither
the source view nor an editor document pointer. The host keeps the original view's
scene alive and passes that view back to `Commit` so structural invalidation and
definition/asset generation changes reject publication. The host calls `Commit` only at
`CommitDeferredLifecycleChanges`, after fixed work and queries have drained. A
reload prepares a second candidate while the old world remains active; failed
preparation or publication validation retires only that candidate. Successful
commit retires the previous world and invalidates its handles. `Stop` at the same
safe point retires active and pending worlds; repeated stop is harmless. The host
must keep the process `PhysicsRuntime` alive through session destruction and
destroy the session on its owner thread after all work has joined.

The initial reload policy is a cold rebuild. Native solver state, velocity, sleep
state and contact caches are not transferred. The session can advance its active
world for an exact host fixed tick, but this API does not publish dynamic poses to
RuntimeScene or apply them to authoring data. The graphical Inspector authors canonical body/collider/sensor/fixed-distance values through
one Scene document transaction and aggregate typed validation; see
[Physics Inspector Controls](../../guides/physics-inspector-controls.md). This authoring UI does
not select or activate a solver. The graphical editor currently
composes an explicit Null Physics runtime and clones only core scene storage for
play, without cloning activation participants. A later editor composition ticket
must select an available solver, create a separate play-scene aggregate with this
Physics lifecycle, route fixed ticks and runtime transform publication, and stop
the aggregate before returning to edit mode. This Physics-owned contract alone
does not make editor Play simulate rigid bodies.

The Inspector's Physics presentation target draws detached authored drafts.
It borrows the project collision profile and material choices for the frame.
The workspace publishes those choices and owns validation and commit.

## Floating Origin Rebasing

CanonicalV1 uses local single-precision meters on every supported platform.
World Streaming owns the integer global frame, shift authorization and exact
successor generation. The host converts positions relative to the active frame.
Physics checks the body origin on each axis against the inclusive captured
`localHalfExtentMeters` (at most 8192 m) for resident bodies, detached batches,
scene groups, query fixtures and snapshot restore. Restore reconstructs that
origin from the center of mass and shape offset. Neither the contact-quality
radius nor the streaming trigger changes this bound. A body mutation has no
pose field and retains the live solver origin. This admission check alone does
not confine later motion or test every point of the shape.

**Current support.** `PhysicsCapability::OriginRebasing` is unsupported. Hosts
requiring a live Physics participant must reject the transaction before frame
publication. A detached `RebaseInterpolationHistory` operation translates the
live runtime pose, published dynamic pose and committed endpoints together.
Old copies retain their generation. This operation cannot authorize a solver
shift. Recreating bodies would lose contact history and risk waking islands.
A double-precision solver would require a separately qualified ABI and profile.

**Required protocol for a future adapter.** Use the existing World Streaming
`OriginRebaseTransaction` on the owner lane at
`OriginRebaseCommitPoint::PostSimulation`, after joined Physics work and before
extraction. For deterministic runs record the authorized tick, exact shift and
frame generations. During `IOriginRebaseParticipant::Prepare`, validate old and
new frames, fence pending commands, queries and topology edits, and stage all
changes in a receipt bound to this transaction and participant revision.
Failure, cancellation or shutdown before publication must leave the previous
frame and Physics state intact. The host keeps readers fenced through the
receipt's no-fail `ApplyPrepared`.

Subtract the same admitted delta from body origins, broadphase proxies, world
anchors, query positions and both interpolation endpoints. Preserve body-local
anchors, velocities, forces, impulses, mass, inertia, contact manifolds and
sleep state. Reject preparation if any invariant or bound cannot be preserved.

See [Coordinate Precision And Origin Rebasing](./coordinate-precision-and-origin-rebasing.md),
[ADR-026](../../adr/026-large-world-precision-and-floating-origin-strategy.md),
[ADR-084](../../adr/084-canonical-physics-solver-units-and-tolerances.md)
and [ADR-088](../../adr/088-physics-determinism-capability-and-support-tiers.md).

## Debugging And Metrics

Physics exposes:

- step, broadphase, narrowphase, and solver time
- active and sleeping body counts
- shape and constraint counts
- broadphase pair and contact counts
- command and event buffer depth
- dropped event count

Debug draw data is extracted into a bounded render snapshot. The renderer does
not access live physics storage.

`PhysicsDebugSnapshot` is the backend-neutral diagnostic value boundary for one
successfully published tick. The owner thread calls
`PhysicsWorld::CaptureDebugSnapshot` after `AdvanceFixedTick` returns and before
the next tick or world mutation. The call is opt-in and bounded by both record
and retained-record-storage byte limits; normal fixed ticks do no debug capture
work. The current canonical producer copies body, shape and constraint identities
from its private Horo handle registries, contact records from the published event
buffer, and applied-command/event counts from the completed-tick marker. It does
not report body pose or sleep state: the current scene registry retains admission
pose, which is not a reliable post-step value. Per-category availability
distinguishes an absent producer from an available empty category. Captured,
budget-truncated and producer-dropped counts remain separate. Consumers compare
world identity, tick and publication revision with the current marker; retaining
the snapshot never retains a world, solver object or native pointer.

There are no per-pair broadphase records or query history (immediate query hits
live in caller-owned buffers), so those categories remain explicitly unavailable.
The pipeline record contains actual publication counts, not stage timings; the
existing observer reports phase names only. An unavailable category cannot be
represented as an available empty result. This model does not add editor UI or
expose native solver containers.

## Error Handling

### Initial world resource profile

`PhysicsWorldBudgets` captures limits, not allocations or performance guarantees.
The initial profile uses the following independent reservations. Counts are
positive; reducing a limit never silently changes another field.

| Reservation | Default | Supported maximum |
|---|---:|---:|
| Resident shape identities | 65,536 | 1,048,576 |
| Contact body pairs | 65,536 | 1,048,576 |
| Contact constraints (not authored joints) | 10,240 | 1,048,576 |
| In-flight contact pairs | 16,384 | Contact-pair capacity |
| Command entries | 4,096 | 65,536 |
| Event entries | 8,192 | 65,536 |
| Query entries | 1,024 | 65,536 |
| Commands admitted per tick | 4,096 | Command capacity |
| Queries admitted per tick | 1,024 | Query capacity |
| Dedicated temporary solver storage | 64 MiB | 256 MiB |
| Resident immutable shape storage charged to a world | 256 MiB | 1 GiB |

Byte limits are positive. Body, collider-slot, authored-constraint and scene-plan
limits remain in `PhysicsWorldCapacity`; shape lease storage is not scene-plan
storage. These initial resource ceilings bound admission but do not establish
total native allocation size, a wall-clock tick deadline or qualified throughput.
World creation still accounts for all native overhead and process-wide budgets.

Shape, command and query admission rejects before exceeding capacity. Event
evidence/publication overflow follows the captured
`PhysicsEventOverflowPolicy`: `DropNewest` retains a deterministic canonical
prefix and publishes a coherent reduced lifecycle with dropped-record
telemetry, while `FailTick` suppresses tick publication and preserves the prior
coherent result. The pinned native temporary
allocator cannot recover from overflow: `PhysicsScratchExhaustionPolicy::FatalProcess`
is its explicit supported policy and the initial default. `FailTick` is rejected
before native allocation until a qualified recoverable allocator/solver path
exists. It is not implemented by returning a null pointer to native solver code,
throwing through no-exception native frames or using an unbounded malloc fallback.
This scratch policy is separate from non-finite body/world containment.

### Runtime diagnostics

Invalid user or scene data returns diagnostics. Internal solver invariant
violations use assertions in development and preserve safety checks in release.

Physics diagnostic evidence uses six closed categories: configuration, cook,
runtime, query, event and lifecycle. Records copy one canonical Physics error code,
severity, bounded message and at most eight typed context fields in stable key order.
The operation `Error` remains control-flow authority; a diagnostic record is inert
owned evidence with no logging, storage, event, lifetime or mutation authority.
Metrics/profiler ingestion and native solver callback translation remain separate
owning contracts.

The canonical solver adapter installs process-owned native trace/assertion callbacks
only for the admitted runtime lifetime and restores the prior hooks on retirement.
Callbacks may only attempt a non-blocking copy into one fixed per-world inbox while a
joined native step is active. The owner thread drains that inbox after the step,
normalizes validation, assertion and fatal conditions to stable `horo.physics` codes,
and retains one owned `PhysicsDiagnosticRecord`. Validation evidence is inert;
assertion and fatal evidence fail the world exactly once while preserving the prior
coherent publication. Explicit reset clears retained evidence; scene unload and shutdown preserve the first
terminal failure and its diagnostic,
and no callback may log, allocate, mutate gameplay state or retain native text.

`PhysicsMetricSnapshot` is the immutable bounded handoff for one committed tick.
Physics validates its exact world and publication revisions, finite host/adapter-
supplied durations, coherent counts and admitted world limits before invoking any
pre-bound Telemetry handle. Process composition registers the closed metric
vocabulary and selects `Off`, `Core` or `Detailed`; an unavailable required binding
rejects explicitly, while optional unavailable and policy-off bindings remain
distinct from a zero measurement. World activation creates the binding on the
Physics owner thread; moving the binding never transfers that affinity. The
world generation is validation evidence, never a metric dimension: process metrics
remain intentionally aggregate and low-cardinality. Valid dropped-event and
overflow evidence at the admitted bounds is still published; only impossible
one-over snapshots reject before invoking a provider. The fixed-step path performs
no string lookup,
dimension binding, clock read or heap growth. Telemetry contention, saturation,
shutdown and stale internal handles may lose observations but cannot influence
simulation admission, order, state or determinism. Detailed stage timings are
profiler-consumable measurements only; this slice does not create a second profiler
store, arm native capture or claim backend timing support.

NaN or non-finite body state is rejected at descriptor and mutation admission.
Rejected admission retains structured world and authored-entity evidence; mutation
rejection also retains the body, owning scene generation and consuming tick. No
rejected input changes resident solver state or invokes containment policy.
Before solver entry and after each joined native step, resident body pose, velocity and bounds are scanned
before event reduction or publication. The stable `physics.body_state.non_finite`
diagnostic carries world, body, scene object when supplied, scene generation and
tick. `SceneEntity` appends to the diagnostic context key vocabulary without
renumbering existing keys; direct world admission leaves it absent. Scene
activation passes its authored object ID into the body record. `QuarantineBody`
retires the native body and attached constraints at the
owner-thread safe point, suppresses its contact and trigger evidence, invalidates
query generation, removes authored body/collider/constraint bindings and drops
future payloads and observer dispatch for that handle. Bounded inert command keys
remain until their consuming tick so removing a source-sequence predecessor cannot
invalidate a healthy command from the same producer. These reservations still count
against queue and per-tick capacity until consumption, while pending-command metrics
exclude suppressed payloads; only the remaining
finite world may publish the tick. `FailWorld` aborts the tick, preserves the first
failure through unload/shutdown and publishes no further tick until an explicit
reset creates a new world generation. Immutable shape resources remain owned by
the world and are released at normal world teardown.

## Testing

The versioned [Physics Reference Scene Corpus](../../guides/physics-reference-scene-corpus.md)
owns the small reproducible fixtures for contact/trigger lifecycle projection,
query ordering and explicit unsupported capability outcomes. Its comparisons are
exact for stable Horo identities, event ticks and query float bit patterns; it
does not claim cross-platform determinism or silently substitute an unsupported
solver feature.

### Physics Foundation Qualification Matrix

The Physics foundation contract is qualified in headless CI on Ubuntu 24.04
x86_64/GCC, macOS 14+ arm64 or x86_64/Clang, and Windows 11 x86_64/MSVC. Both
`Canonical` and explicit `Null` compositions build on every supported platform;
Canonical solver execution runs wherever the pinned native solver target is enabled,
while Null fixtures prove omitted-capability behavior without a graphics or window
dependency.

Qualification evidence is split by invariant rather than duplicated in one monolithic
fixture:

- `PhysicsFoundationQualificationTests` exercises two-world isolation, interleaved
  stepping and destruction, repeated reset/unload/shutdown, fatal joined-job cleanup,
  terminal diagnostics and explicit headless Null behavior.
- `PhysicsWorldTests` covers render-rate variation, fixed-phase ordering,
  deferred-command canonicalization, stale world/scene rejection, bounded command
  overflow, thread affinity and coherent publication. `FrameSchedulerTests` owns the
  shared fixed-tick catch-up limit exercised by the Physics participant.
- `PhysicsHandleRegistryTests` covers stale and cross-world handles plus terminal
  generation retirement.
- `CanonicalPhysicsRuntimeTests` injects every supported partial process/world
  initialization failure and proves reverse-order native resource rollback.

All supported platform jobs execute the public fixtures. The native lifecycle fixture
also checks process-global allocator/factory release and per-world scratch, job-system
and solver counts; no successful test may leave native ownership live at process
teardown.

Required tests cover:

- fixed-step independence from render frame rate
- body and shape handle generation
- static, kinematic, and dynamic transform authority
- deferred mutation during simulation
- deterministic ordering fixtures
- collision begin/end and trigger semantics
- bounded event overflow
- query filtering and stable ordering
- scene unload and stale command rejection
- reload preservation policy
- non-finite state detection
- core collider shape primitives resolve correctly from the primitive catalog
- origin shift position translation without velocity or momentum alterations
- sleeping island preservation across origin rebasing transactions
- terrain/foliage collision descriptor generation, aggregate activation, stale
  replacement rejection and Physics-owned retirement
- Terrain collision snapshot/receipt generations, adversarial owner-safe-point order,
  required/optional failure and no partial query visibility before aggregate commit
- destruction contacts remain immutable post-step evidence, while pre-cooked chunk
  bodies prepare/rollback/publish/retire through Physics safe points without runtime
  geometry or collision cooking
- destruction body receipts remain transition/world/binding-generation scoped; private
  publication is not query visibility, and aggregate commit is the rollback boundary

## Related Documents

- [Physics Debugger UI Reference](../../../mock-studio/designs.md#architecture-runtime-physics-debugger): collision layers, contact pairs, rigidbody inspection, and solver diagnostics panel.

- [Coordinate Precision And Origin Rebasing](./coordinate-precision-and-origin-rebasing.md)
- [ADR-026: Large-World Precision and Floating Origin Strategy](../../adr/026-large-world-precision-and-floating-origin-strategy.md)
- [Runtime Lifecycle](./runtime-lifecycle.md)
- [Scene Runtime](./scene-runtime.md)
- [World Streaming Architecture](./world-streaming-architecture.md)
- [Input Architecture](./input-architecture.md)
- [Built-In Scene Primitives](./built-in-scene-primitives.md)
- [Ownership And Resource Lifetime](../foundation/ownership-and-resource-lifetime.md)
- [Observability Metrics And Profiling](../observability/observability-performance.md)
- [ADR-137: Terrain and Foliage Ownership, Data, Tier and Lifecycle](../../adr/137-terrain-foliage-ownership-data-tier-and-lifecycle.md)
- [ADR-141: Terrain/Foliage Cross-System Ownership and Readiness](../../adr/141-terrain-foliage-cross-system-ownership-and-readiness.md)
- [ADR-144: Destruction Ownership, Authority, State and Runtime Geometry Boundary](../../adr/144-destruction-ownership-authority-state-and-runtime-geometry-boundary.md)
- [ADR-145: Destruction Source, Chunk Geometry, Collision and Cook Ownership](../../adr/145-destruction-source-chunk-geometry-collision-and-cook-ownership.md)
- [ADR-146: Destruction Runtime Activation, Physics, Cleanup and Rollback](../../adr/146-destruction-runtime-activation-physics-cleanup-and-rollback.md)

### Flat Convex Compound Artifacts

`PhysicsCompoundCook.h` defines the source-free flat convex compound envelope used by
DFR collision cooking. Children carry stable asset-local IDs, explicit physical-material
slots and exact verified convex references. Their finite transforms/scales are baked
into a shared local coordinate space before this boundary. Up to 256 children are
encoded in stable-ID order, with complete asset/subresource/target/dependency identity,
bounded extents and integrity keys. Compound nesting and non-convex children reject;
there is no simplification, primitive substitution or target fallback.

`LoadCookedPhysicsCompound` verifies the outer envelope and every embedded convex
artifact through the existing Physics loader. `PhysicsCookedShapeCache` accounts the
complete decoded child storage and publishes an immutable lease only after complete
construction. Eviction/replacement/shutdown preserve old active leases. These canonical
artifact tables retain the existing cache's backend-neutral boundary; world/body native
activation remains under the existing Physics preparation contract.

## Analytic Character clearance

`PhysicsCapsuleOverlapQuery` appends a Horo-owned analytic alternative to the
existing query geometry variant. It admits positive finite radius/cylindrical
half-height, a local-envelope position and a finite unit up axis. Unlike a resident
shape query it needs no body/shape slot: canonical Physics keeps the capsule on the
stack for the immediate narrow-phase call. Existing deterministic ordering,
selectors, trigger policy, fixed collector bounds, capability cancellation and
publication affinity apply without a second query authority. No native type or
handle is exposed. All C++ consumers must rebuild for the extended variant; never
serialize variant indexes. Existing resident queries retain their layout and
behavior. Ownership stays with `HoroEngine::Physics`, including the
`CharacterClearanceQuery` adapter; Gameplay owns only permission admission and
borrows the captured context during the synchronous Character operation.


## Canonical completed-tick state contract (PHY-007.3)

`Horo/Physics/PhysicsStateSnapshot.h` owns the single versioned continuation format:
`PhysicsStateSnapshotVersion == 2` and the closed pinned solver grammar version 1.
The same canonical codec carries immutable construction recipes, complete body/joint
solver continuation, completed World policy/publication state, previous contact pairs
and undrained semantic event delivery. Native Jolt recorder bytes are never the durable
format. Save, same-topology rollback/rewind and Networking must retain or transport the
same `PhysicsStateSnapshot::Bytes()` payload held by its opaque lease; none defines a parallel body/solver DTO.

Compatibility binds actual solver/source/patch inputs, compiled compiler/STL/ABI/ISA
profile, verified executable/static Physics images, immutable World settings, content,
filter/surface semantics and constructor FP controls. Source metadata cannot authenticate
a receiving image or create capabilities. The real host binds verified static adapter
and Jolt addresses and retained image provenance before creating resources under Required
construction tracking. An unknown/different profile, dynamic ModuleLease, malformed or
out-of-budget input rejects before live mutation. This is not ADR-088 determinism or
cross-build migration clearance.

The build regenerates Physics compatibility facts when the configured compiler
recipes, source contents, or source inventory change, and when a generated fact
is missing. It records source membership as a build input so adding an older
file or removing one invalidates the result. An unchanged digest leaves the
generated header untouched.
In single-configuration Ninja builds, the two Physics source files and the
world-test helper that include this header carry its generation dependency.
The generator runs when those objects need the header.

Capture uses cold-prepared finite snapshot slots and caller/owner-admitted scratch.
Opaque immutable leases retain actual content, code, native record and resource owners;
foreign copies/drops never collect native resources. Owner retirement is explicit,
bounded and observable, with Drained only after real World/state/candidate leases have
settled. Native cold construction retains its existing arbitrary system-OOM policy;
the admitted retained-byte quota is not claimed to bound allocator bookkeeping, RSS or
cold transient process peak. Ordinary quota exhaustion is a typed failure, not a native
assertion.

The construction manifest retains the transitive analytic/compound shape DAG even when
intermediate logical handles retire, original constructor pose/FP/COM/frame witnesses,
current immutable mass/DOF/safety policy, exact inverse mass for allocated motion storage,
and exact Dynamic inverse inertia/rotation. Inactive reserved inertia is deliberately
omitted because the supported owner reapplies admitted mass/inertia before the next
dynamic solver access. Historical constructor velocity is deliberately omitted input
history; complete current native velocity, force/torque, sleep and last-applied policy
intent restore before a receiving step or event exposure. No private-offset access,
inverse tensor roundtrip, tolerance or guessed default reconstructs these values.
Current native restart supports the existing box/sphere/capsule/static-plane primitives
and analytic compounds. Unimplemented cooked geometry and nonempty Character state remain
typed unsupported; a format or capability must not fabricate their native realization.

Ordinary live restore remains exact retained-topology restore under one PhysicsWorld
identity. Preparation constructs only an unpublished native candidate under that same
owner. Complete validation/recapture and joined-owner fences precede no-fail publication,
so the result is either a complete restored tick or the previous World. This does not add
structural-history rollback (PHY-007.4).

`PhysicsWorld::PrepareStateResimulation` borrows the unpublished solver from that
same restore transaction. The caller retains one checkpoint and explicit ordered
frames, including empty ticks. The owner accepts at most 256 ticks per request and
enforces the caller's smaller tick budget and the world's command limits. A
private command queue and event projection run the ordinary fixed-step pipeline.
Only body velocity and wake commands are supported. Topology changes, other
producers and external callbacks require separate coordinated history.

The final tick, solver and event state publish once under the usual restore fence.
Cancellation or a bad frame releases the attempt without exposing intermediate
ticks. Diagnostic counters count one live publication. The command history is
borrowed for preparation and never transferred to the solver or checkpoint.
The caller owns scene-generation evidence and must pair it with the original
history. The snapshot format and network transport remain unchanged.

A cold receiving Scene may explicitly reconstruct
its private owner from the same typed manifest and authenticated content. Scene ownership
uses the full persistent UUID/generation/role/slot bijection, including compound body
roots; transient World/body/collider handles and process epochs are rebound locally.
Live filter/surface stale fences remain intact. Only process-local filter/mapping epochs
are excluded from durable semantic fingerprints; material/source revisions are retained.
Canonical wire row order is independent from semantic event callback order: validated
unique dense emission ordinals restore the original undrained delivery sequence and
preserve exit-before-enter behavior.

The existing Save session may select a generic owner-only cold preparation for the SAME
request before its original capture barrier. It retains request ownership through the
callback and rechecks actual generation/provenance, cancellation and retirement before
capture; workers receive only immutable copied canonical bytes. Archive-selected decoded
chunks have their own owned vector lifetime, which the Physics receipt retains until
canonical deep decode succeeds. After actual worker settlement the original 1481 producer,
context, participant registry and source leases enter Scene's existing aggregate restore.
The actual pending Physics target and its native preparation remain private. The final
Physics ValidateAndArm check runs at the last fallible point of the existing staged
transaction, immediately before its canonical BeginCommit; earlier phase checks do not
claim publication. The existing no-fail aggregate then transfers the Scene/native roots.
Empty pending Character peers may adopt only the actual restored Physics publication;
used, nonempty, ticked, foreign, stale or published peers reject before adoption.

### Editor Save profile and completed-tick readiness

Canonical Editor Save setup explicitly selects a captured Physics settings profile
before creating native resources when the caller has supplied no settings override.
The profile admits 1,024 bodies, 2,048 collider/shape records, 1,024 constraints,
4,096 contact pairs/in-flight pairs/events, 1,024 contact constraints, 8 MiB native
scratch and 16 MiB Scene-plan storage. Construction tracking is Required with
4,096 recipe nodes/roots, 16,384 edges, depth 128 and 16 MiB recipe storage.
Caller-selected immutable settings keep their original identity and limits;
ordinary unselected and Null settings retain their existing defaults.

These limits remain independent from the unchanged 256 MiB Runtime aggregate,
256 MiB per-capture-owner and 8 MiB actual Save-record ceilings. Admission charges
the real retained source and candidate capacities, not current occupancy. A larger
caller profile can therefore reject with its original quota error. The profile is
not a promise that every combination of maximum occupancy fits every byte ceiling.
The application binds actual process-static code before resource creation and
retains the same observable retirement handle until real owner collection drains.
Platforms without verified image evidence keep state capability unavailable.

A structural publication invalidates the event tick until a real paired fixed step
publishes a complete Physics/Character tick. Save owner preparation reports
`ready=false` during this gap, at tick zero or while native work remains outstanding.
The same admitted request stays pending without cold capture allocation, snapshot
capture or worker dispatch. The owner re-observes actual generation and provenance
at a later safe point. Cancellation, retirement, stale-evidence and owner-lane checks
still take precedence; readiness supplies no publication authority. Save never
advances simulation itself or fabricates a completed tick. Only a real complete
publication admits the existing capture barrier and canonical snapshot guard.
For a selected owner preparation, the quiescence timeout starts after that
preparation reports ready; the already-started barrier keeps its original deadline.
Legacy captures without owner preparation retain their immediate barrier request.

The existing Editor PIE namespace remains intentionally ephemeral and its cleanup policy
is unchanged. PHY-007.3 adds no persistent product namespace. Native same-binary two-process
codec tests and actual existing Save/archive-reader/1481 tests are separate evidence.
Networking's `NetworkModeServiceKind::Physics` is an owner-composition declaration, not a
Physics replication or transport capability. Existing bounded PacketBuffer leases can
carry the exact canonical bytes; neither that ownership proof nor the native rewind
primitive implies an absent Networking/rollback driver is implemented.
