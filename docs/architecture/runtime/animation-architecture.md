# Animation Architecture

## Purpose

This document defines Horo Engine's animation runtime. It specifies the skeletal
animation data model, animation clips, pose evaluation, animation graphs, blend
trees, inverse kinematics, root motion, retargeting, animation events, and the
integration between animation, physics, and rendering.

The goal is to provide a deterministic, data-oriented animation runtime that can
drive characters from simple loops to complex gameplay-responsive locomotion and
cinematics.

[ADR-061](../../adr/061-animation-ownership-update-order-and-clock.md) is the
single normative owner of pose ownership, animation clock domains, fixed-tick
order, root-motion timing, and physics/render handoff. This document owns the
broader animation subsystem model and summarizes that decision.

[Animation Asset Pipeline Contract](./animation-asset-pipeline-contract.md) is
the normative ANI-001.8 owner of animation authoring payloads, import settings,
typed dependencies, cooked representations, diagnostics, and the Animation/AST
boundary. The examples in this document describe semantic values only and are
not an alternate serialized format.

## Scope

Covered:

- skeleton asset format and pose representation
- animation clip asset format and compression
- animation sampling and evaluation
- pose storage, write-back, and skinning data flow
- animation graphs, blend trees, and state machines
- animation events and notifies
- inverse kinematics (IK)
- root motion
- retargeting
- GPU vs CPU skinning boundary
- integration with scene runtime, physics, and render extraction

Not covered:

- specific animation tools or DCC exporters (see [Asset Pipeline](./asset-pipeline.md))
- facial animation systems
- cloth or hair simulation
- ragdoll physics (see [Physics Architecture](./physics-architecture.md))

## Core Decisions

The `animation-core` build profile shares the product's portable animation
model, graph evaluation and source and cooked codecs. It runs clip sampling,
blend trees, state machines and codec tests independently of Scene activation,
the asset cook service and renderer backends. The product build covers those
integrations with their own fixtures.

- Animations are data assets. The runtime samples them; it does not author them.
- Poses are the primary runtime currency: animation outputs a pose, IK modifies
  it, physics may override parts of it, and skinning consumes it.
- Authoritative animation advances once per attempted fixed simulation tick.
  Presentation interpolates committed poses and editor preview uses isolated
  state; neither advances gameplay animation.
- Animation graphs are authored assets that compile into a runtime evaluation
  tree. They are not interpreted scripts.
- Root motion is explicit: animation stages the exact fixed-tick interval delta;
  gameplay selects consumption policy and the character controller owns final
  collision-aware movement.
- Cinematic skeletal tracks are owner-admitted per-joint contributions. Animation
  continues to own/evaluate the graph and composes Override/Blend before Physics'
  final per-joint authority; presentation overlays never feed simulation.
- Retargeting is a cook/import-time process where possible. Runtime retargeting
  is supported but more expensive.
- GPU skinning is the default for skinned meshes. CPU skinning is a fallback for
  debugging, low-end platforms, or custom deformation requirements.

## Skeleton

### Identity And Component Contract

`HoroEngine::AnimationSceneModel` owns the backend-neutral ANI-001.2 contract in
`Horo/Animation/AnimationIdentity.h`, `AnimationComponents.h` and
`AnimationErrors.h`. Consumers of component values, handle validation and
diagnostics can link this target without graph, clip, skeleton or skinning code.
`HoroEngine::AnimationApi` re-exports these headers and symbols for existing
Animation and Gameplay SDK consumers. Persistent
skeleton, clip, graph, and retarget identities wrap canonical Assets identities in
distinct C++ types. Stable component and joint identities do not depend on names,
entity slots, hierarchy positions, memory addresses, or load order.

Runtime instance and pose handles are process-local, non-owning, non-serializable,
and generation checked. An instance handle is fenced by runtime incarnation,
authored component, registry slot, and slot generation. A pose handle is also
fenced by its committed semantic generation; copying one does not retain recyclable
pose storage. Each typed registry admits at most `MaximumAnimationHandleSlots`
live or recyclable slots and rejects larger indexes before lookup. A
`PresentationPoseHandle` additionally fences the exact committed source pose to a
presentation-frame generation and frame-pool slot, so it cannot alias a replacement
pose or become later simulation input. Root-motion
requests carry the exact instance, attempted fixed tick,
and request generation, while successful tick commit separately owns durable
consumption deduplication.

The persistent authoring component declares exactly one clip or graph source, one
skeleton, an optional retarget profile, initial playback intent, and typed root-
motion policy. Its construction/validation is inert. The runtime component is an
immutable projection of the live instance, exact authored asset binding, explicit
evaluation domain/lifecycle state, and ordered previous/current committed poses.
It neither owns nor exposes mutable pose arrays, callbacks, jobs, leases, service
locators, concrete animation middleware, renderer state, or physics state.

Validation is bounded and allocation-free on success. It rejects reserved IDs,
contradictory source unions, unsupported contract versions, cross-runtime/component
handles, retired generations, asset-binding skew, and reversed committed-pose
generations before registry or pose access. Success proves value association only;
the Animation owner still proves residency and issues any immutable lease. Reload
publishes a compatible replacement at the owner safe point and retires old handles.
Scene unload and shutdown stop admission, cancel/join bounded work, revoke/drain
leases, and retire generations before pose storage, assets, and dependencies are
released. No fallback converts stale handles to a newly loaded instance.

A skeleton is an immutable validated hierarchy owned by `AnimationApi`. Candidate
assets are bounded before hierarchy work, then canonicalized with the
lexicographically least stable-identity topological order. Every parent therefore
precedes its children regardless of source container order, and disconnected roots
are retained in stable identity order. Duplicate identities, missing parents,
cycles, excessive depth/counts, malformed transforms, inconsistent inverse bind
matrices, non-reciprocal mirror pairs and sockets targeting absent joints fail with
stable typed results before publication.

Each joint has:

- stable typed identity and bounded advisory name
- optional stable parent identity (empty for a root)
- inverse bind matrix
- local-space reference transform
- typed retarget role, side and optional reciprocal mirror identity

```cpp
struct SkeletonJoint {
    JointId id;
    std::optional<JointId> parent;
    Mat4 inverseBindMatrix;
    Transform referenceLocalTransform;
    SkeletonRetargetRole retargetRole;
    SkeletonJointSide side;
    std::optional<JointId> mirror;
};

struct SkeletonAssetData {
    SkeletonId skeleton;
    std::vector<SkeletonJoint> joints;
    std::vector<SkeletonSocket> sockets;
};
```

Skeleton assets are shared. Multiple meshes and animation clips reference the
same skeleton. `SkeletonAsset::Create` is a synchronous load/cook/control-boundary
transaction and is not frame-hot. It owns only portable values and bounded dynamic
storage; it performs no I/O, service lookup, callback, job scheduling or backend
selection. Initial load and compatible reload use the same validator. A reload
candidate must preserve the persistent `SkeletonId`; cancellation and shutdown fail
closed without publishing partial state or replacing the last good snapshot.

Owner-lane gameplay queries resolve stable joint and socket IDs against the
exact current or previous committed pose. They return model-space matrices by
composing the validated joint ancestry and authored socket offset. Gameplay can
compose the result with the animated entity's world transform. A Scene socket
binding carries the exact entity and animation incarnation across ticks. Reload
or actor retirement invalidates the binding, and Scene cancellation or shutdown
rejects further queries. Queries allocate no storage on success and expose
neither mutable pose data nor an attachment entity's transform authority.

## Pose

`Horo/Animation/PoseStorage.h` is the ANI-001.5 owner of bounded local/model
pose memory. `PoseFrameArena::Create` runs only at a runtime control boundary and
preallocates structure-of-arrays storage for its complete pose and joint policy.
After creation, frame begin/reset, pose allocation, local mutation, dirty
propagation, hierarchy evaluation, lease acquisition/release, cancellation, and
shutdown perform no dynamic allocation or blocking I/O.

The arena is bound to one `AnimationRuntimeId`, persistent `SkeletonId`, and exact
`SkeletonAssetGeneration`. Mutation is owner-thread-only. Canonical skeleton order
provides parent-before-child evaluation, while a sorted stable-ID lookup keeps joint
identity separate from dense storage. A local edit marks exactly that joint and its
descendants dirty. Full evaluation visits every dirty joint once; partial evaluation
visits only requested joints and the ancestors required to make their cached model
matrices valid. Both paths have work bounded by the captured joint limit.

Each allocation returns a `PoseHandle` carrying the runtime/instance, recyclable
slot generation, and semantic pose generation. Beginning a strictly newer frame
retires every unleased slot without wrapping its generation. Old frame handles,
cross-runtime handles, non-monotonic frames, skeleton reload skew, malformed local
transforms, and exhausted capacity fail with stable typed results rather than
aliasing replacement storage.

`PoseReadLease` is move-only and exposes immutable contiguous local transforms plus
checked model-matrix lookup. A lease may be read and destroyed on a consumer thread,
but it pins the exact slot: owner mutation, reset, cancellation, and shutdown reject
while any lease remains. Shared internal control state makes a late lease destructor
safe if the arena facade has already been destroyed; it does not restore admission or
grant mutation authority. Cancellation retires uncommitted frame storage, and
idempotent shutdown closes all later admission after leases drain.

Rules:

- Local transforms are authoritative.
- Model-space matrices are computed once per pose generation on first access,
  then cached until a new candidate pose invalidates them.
- Mutable poses are owned only by Animation Runtime. Gameplay and physics receive
  generation-checked read-only leases; physics returns typed post-step overrides
  rather than writing pose arrays.
- Working poses use bounded instance/frame storage. Previous/current committed
  poses remain valid until presentation and render leases retire.
- Render extraction receives a frame-owned immutable pose/palette projection
  tagged with scene, instance, tick, and pose-generation identity.
- Arena statistics expose fixed capacity, current/peak usage, failed allocations,
  and active leases without allocating; hosts may project these into observability.

### Cinematic Pose Authority

[ADR-118](../../adr/118-animation-character-and-gameplay-authority-during-cinematics.md)
defines cinematic pose composition. A sequence player submits immutable generation-
checked contributions through the Animation adapter; it never receives mutable pose
storage. Activation validates stable skeleton/joint-mask identity, required/optional
claims, player priority/order, evaluation seam, finite weights and handoff policy.

For every attempted fixed tick, Animation evaluates the underlying graph first. It
then applies cinematic `Override` (weight 1 on declared AnimationDriven joints) or
`Blend` contributions in canonical ADR-117 player/joint order. The graph is not
suspended merely because its output is masked, so cursor/state/event progression
remains tied to actual simulation ticks. Cut or bounded blend handoff begins from the
last committed pose and cannot restore a stale pre-cinematic snapshot.

PhysicsDriven joints reject required cinematic ownership unless Physics/Animation
first perform an explicit safe-point authority transition. Existing `Blended` Physics
authority composes over the graph-plus-cinematic Animation-side candidate after the
step. A `PresentationOverlay` modifies only the immutable presentation pose and is
excluded from root motion, events, hit shapes, colliders and later fixed-tick input.

Gameplay animation-parameter commands targeting an exclusive cinematic claim return
`SuppressedByCinematic`; unclaimed parameters remain admitted and declared blend
parameters are owner-composed. Suppressed commands are not reported as success or
queued until release. Stop, scene/actor generation loss and authority change close
contribution admission before owner-safe-point handoff/lease retirement.

### Scene gameplay observations

The Scene animation owner exposes committed graph parameters, state lifecycle
events, and clip occurrences for an exact active entity and resident pose handle.
Each read copies a complete block into caller-owned storage. An action query
returns the copied fact for an exact request handle at the owner control boundary.
The Scene owner checks admission before consulting the graph. These reads preserve
stable occurrence identities, allocate no storage, and leave graph publication
and consumption unchanged. Reload and entity replacement retire old instance
identities. Shutdown and cancellation close Scene admission.
The host's Scene limits bound the per-graph clip occurrence storage reserved
during activation. The graph accounts for that storage in its instance budget.

## Animation Clip

A clip stores immutable sampled animation data for one exact skeleton publication.
`Horo/Animation/AnimationClip.h` is the ANI-001.6 owner of the portable clip,
directed traversal, and sampling contract. Persistent `AnimationClipId` remains
separate from the non-reusable `AnimationClipGeneration`; reload never makes an
old generation refer to replacement data.

```cpp
struct AnimationClipDescriptor {
    AnimationClipId id;
    AnimationClipGeneration generation;
    SkeletonId skeleton;
    SkeletonAssetGeneration skeletonGeneration;
    AnimationDeltaTime duration;
    AnimationSampleRate sampleRate;
    AnimationWrapMode wrapMode;
    AnimationClipKind kind;
    bool hasRootMotion;
    AnimationCompressionScheme compression;
    optional<AnimationReferencePoseBinding> referencePose;
};
```

`AnimationTime`, `AnimationTimeDelta`, and `AnimationDeltaTime` use signed 64-bit
nanosecond ticks. Clip-local sample positions are in the closed interval from zero
through duration; cursor phases are normalized by wrap mode. Sample rate is a
positive reduced `uint32/uint32` rational. Load/cook rejects non-canonical rates,
non-positive or excessive durations, overflow-prone metadata, and unsupported
typed values rather than converting through binary floating-point seconds.

Per-joint tracks use stable `JointId` and complete local-transform keys. Candidate
track and key containers are canonicalized by joint identity and exact key time at
the load/cook boundary. Duplicate tracks/times, missing joints, invalid transforms,
unknown interpolation, and bounded-count violations fail transactionally. Runtime
keys are already decoded portable values; compression metadata never exposes a
native codec or causes frame-hot I/O.

Track transforms contain:

- translation
- rotation (quaternion, shortest-path interpolation)
- scale

Compression options:

- `None` — full precision
- `Linear` — linear key reduction
- `Adaptive` — error-tolerant key reduction per joint

Additive clips are a separate clip kind, not a compression scheme. They bind one
stable `AnimationReferencePoseId` and immutable reference-pose generation. Sampling
requires that exact binding plus complete immutable reference and current base-pose
views. It computes the sampled reference-relative translation, rotation, and scale
delta and composes it onto the current base pose. Missing, stale, or size-skewed
reference input fails before any output write. A clip may be both additive and
compressed.

Cook-time compression may reduce precision based on the active cook profile.

### Compression Cook Contract

`Horo/Animation/AnimationCompression.h` owns ANI-001.7. Compression is an
Animation/Asset-Pipeline cook-boundary transaction over an already validated
`AnimationClipAsset` and its exact skeleton publication. The caller captures the
current clip and skeleton generations before admission. Cancellation or shutdown
rejects before reduction begins, and reload accepts a replacement only for the
same stable clip, skeleton, profile, scheme, and compression-contract domain. A
failure never replaces the last good immutable publication.

`Lossless`, `Balanced`, and `Aggressive` resolve to complete typed profiles with a
stable `AnimationCompressionProfileId`; no project setting, platform codec,
service locator, mutable global, or backend handle supplies an implicit fallback.
Every profile declares finite source/output-key and error-evaluation limits plus
finite translation, quaternion-angle, and scale thresholds. `Linear` performs one
canonical reduction pass. `Adaptive` deterministically subdivides each segment at
the intermediate key with the greatest normalized threshold error, retaining the
earliest key when errors tie. Step and cubic boundaries are retained because
replacing them with linear interpolation would change their semantics.
The immutable statistics report exact source/output/removed keys, maximum keys per
track, and performed error evaluations.

The compressed publication carries its exact contract version, profile, stable
clip and skeleton identities, immutable generations, and representation. Runtime
sampling must present that complete compatibility value; old generations fail as
stale and another profile or representation fails as unsupported. Before writing
caller-owned output, the wrapper proves the track and binary-search worst-case fit
the captured `AnimationDecompressionBudget`. Successful frame-hot sampling then
delegates to the immutable clip sampler and performs no allocation, blocking I/O,
callback, global lookup, or backend dispatch. Immutable publications may be read
concurrently while their owner-provided lifetime remains valid. The asset owner
closes admission, joins/cancels cook work, retires old publication leases, and only
then destroys clip and skeleton storage during unload or shutdown.

Migration: the ANI-001.6 `AnimationClipDescriptor::compression` field remains the
portable representation tag, but it is not sufficient proof that a cooked artifact
is compatible. Existing compressed artifacts must be recooked to publish the
ANI-001.7 compatibility value and statistics; runtimes must not synthesize missing
profile identity or generation evidence.

### Clip Sampling

`AnimationClipAsset::Sample` writes a complete local pose into caller-owned bounded
storage. Untracked absolute joints retain the exact skeleton reference pose captured
at clip publication. Step, linear, and zero-tangent cubic-Hermite interpolation are
selected by the left key; rotations use normalized shortest-path interpolation.
After successful `Create`, sampling performs no allocation, blocking, I/O, service
lookup, callback, or mutable global access and is safe on concurrent readers while
the immutable clip and caller views remain alive.

Behavior:

- `AnimationClipAsset::Traverse` accepts a canonical cursor and exact signed delta,
  then returns a complete candidate cursor, local sample time, direction, and
  boundary-crossing count without mutating player state
- `Once` clamps at the first reached endpoint and becomes terminal; a terminal
  cursor holds until its owner explicitly resets the player
- `Loop` keeps phase in `[0,duration)`; `PingPong` keeps phase in
  `[0,2*duration)` and reflects local sample direction at both endpoints
- `ClampForever` holds at an endpoint without becoming terminal and may later move
  away under an opposite signed delta
- reverse playback uses the same phase and crossing rules with a negative delta;
  it does not reverse simulation, physics, or irreversible side effects
- addition overflow, malformed phase, cancellation, shutdown, or a crossing count
  above the captured hard-bounded policy returns a typed failure with no partial
  cursor, event, root-motion, or pose output

Clip creation is a load/cook/control-boundary transaction. Cancellation and shutdown
are captured before work; reload requires the same persistent clip identity and
publishes only after complete validation. Sampling rechecks clip, skeleton, and
additive-reference generations. Asset owners retain the last good publication on
any validation failure and retire old immutable data only after their external
lease policy permits it.

## Animation Graph

An animation graph is a directed acyclic graph of nodes that produces a final
pose each frame.

```text
AnimationGraph
  +-- Output Pose
      +-- Blend Node
          +-- State Machine
          +-- IK Pass
          +-- Aim Offset
```

Graph assets compile to immutable `AnimationGraphProgram` tables consumed by a
runtime `AnimationGraphInstance`. The instance owns its
parameter block, pose working memory, player cursors, and the exact fractional
remainders produced by playback-rate multiplication and cursor accumulation.
Candidate cursors and remainders publish together only when their fixed tick
commits.

### Authoring Schema And Compiler (ANI-002.1)

`Horo/Animation/AnimationGraph.h` belongs solely to `HoroAnimationApi`, with
Foundation and Assets as its only public dependencies. `AnimationGraphData` is a
detached domain candidate, not a registry, file reader, or runtime instance.
Assets retains persistent `AssetId` authority; `AnimationGraphId` and `SkeletonId`
wrap those identities. Definitions, nodes, pins, parameters, and definition inputs
have distinct non-zero 64-bit stable IDs. Definition IDs are asset-local, node IDs
are definition-local, pin IDs are node-local, parameter IDs are asset-local, and
interface input IDs are definition-local. Vector positions and names are never
persisted identity. Names are bounded ASCII binding identifiers, not localized
editor labels.

The baseline compiler supports typed Clip, Blend, Parameter, Output, Input and Call
nodes; schema 4 / graph contract 1.2.0 additionally admits typed StateMachine
writers. Each node has exactly the compiler-owned pin-role shape. Clip and Call
produce a pose; Blend takes two poses and one float weight; Parameter reads its
exact declared scalar type; Input reads its definition's typed interface; Output
consumes one pose. The compiler does not sample clips, blend poses, consume
triggers, resolve skeleton publications, select a backend, or discover external
subgraphs. Blend trees, IK and other future nodes require their own
versioned semantic contract before admission; illustrative node lists below do
not imply that those runtime implementations exist.

Connections store stable source/destination endpoints and an explicit transport
type: pose, float, boolean, integer or trigger. Every input has exactly one source;
fan-out is allowed. Implicit coercion, duplicate destinations, missing endpoints,
unknown enum representations, contradictory roles, and non-finite or incorrectly
typed defaults fail. Trigger defaults are false; runtime consumption remains
ANI-002.3's responsibility. Each definition has exactly one pose sink, every node
contributes to that sink, and each declared interface has exactly one input node.
The entry definition has no external inputs. Calls reference definitions within
the same candidate and exactly match their stable input interfaces.

Compilation validates both the node DAG and the subgraph call DAG, including
unused definitions. Both self-recursion and indirect recursion fail. Stable-ID
ordering governs canonical parameters/definitions/pins and the lexicographically
least ready-node topological schedule. Compiled operands reference earlier local
instruction indexes and preserve their stable source definition, node and pin.
Instructions preserve destination pins, typed payloads, and dense parameter/call
indexes; the graph's sorted unique clip dependencies remain persistent IDs. Host
asset admission must report those dependencies plus the skeleton through Assets,
and the future runtime instance must resolve exact immutable generations before
evaluation. The entry occurrence plan includes a stable root-to-leaf call-node path, so two
calls to the same definition have distinct source and player identities. Each
occurrence contains typed working-slot accesses to the actual Clip/Blend/Parameter
writer. Input/Output/Call aliases preserve `outputProducer` across nested interfaces;
Call occurrences follow completion of every callee occurrence. The plan also carries
an optional clip player/binding index and an optional parameter-read index. Input/Output/Call nodes alias their exact interface/result pose; Clip and
Blend own separate pose slots. Parameter nodes allocate scalar slots of their
exact declared type and read the single canonical parameter block; no graph node
writes that block. This is a compiled access/allocation plan, not a runtime
parameter store or evaluator. Source mapping is independent of authoring vector
order. Failures use
stable `animation.graph.*` codes; graph-local diagnostic paths contain stable IDs,
never project paths or authoring content.

Compilation requires caller-pinned validated `SkeletonAsset` and `AnimationClipAsset`
snapshots plus the exact skeleton publication generation. The compiler rejects
missing, extra or duplicate clips, wrong skeleton IDs, stale skeleton generations,
and incompatible contract versions. The program copies the exact skeleton layout
and complete clip descriptors; it retains no borrowed dependency pointer/span.
Publication must recheck that the captured snapshot remains authoritative, and the
future runtime owner must pin those exact generations through use.

The compiled program owns immutable tables exposed through const spans. Instances
own all mutable parameter, player and pose state. Definition `callDepth` and
`evaluationInstructions` include repeated calls and let the future instance owner
preallocate a finite call stack and evaluation storage. The implementation ceiling
is 64 definitions, 4096 nodes, 16384 pins, 8192 connections, 256 parameters and 32
call levels; captured policy may reduce these values. Expanded work is capped at
65536 instructions for every definition, even when stored programs are small.
Stable call-path entries are additionally capped at 131072 across expanded maps;
instance plans admit at most 4096 pose slots, 4096 scalar slots, 4096 clip players
and 1048576 pose transforms. Policy can lower each ceiling, including to zero for
unused storage categories. `Memory()` reports exact typed-slot, pose-transform,
player, parameter and call-depth requirements before instance allocation.
Compile/migration work allocates only at load/tool boundaries, never reads files,
and checks a Foundation cancellation token during bounded loops and before
returning. Program accessors allocate nothing. ANI-002.2 implements the separately
prepared runtime owner described below.

#### Versioning And Migration

Historical version 2 introduced explicit connection transport types. The bounded version-1
migration input uses the same typed nodes and stable identities, with every
connection type set to `Unspecified`. `MigrateAnimationGraph` derives each edge's
type from its source pin, then runs complete current validation, including the
destination type. It never guesses coercions or repairs missing IDs. Schemas 1/2
carry graph contract 1.0.0; the pose parent owns schema 3 / contract 1.1.0, and
state nodes extend it in schema 4 / contract 1.2.0. `Compile` admits only the current
exact pair. Earlier pairs require explicit migration; unknown/mismatched pairs fail.
Schema 3 pose settings, additive reference identities/operands, masks and missing-joint
policies are retained exactly by schema-4 migration. Schemas 1/2 acquire only normalized,
unmasked, skeleton-reference completion and absolute-clip defaults; new pose policies
mislabeled as those legacy versions reject. No project version or unrelated module
format changes. Affected source-codec/in-memory authoring callers explicitly migrate
before compilation; the prepared runtime lifecycle remains the feature boundary.
The durable UTF-8 JSON codec lives in the dedicated
`HoroEngine::AnimationGraphSourceCodec` target; its JSON dependency stays private,
and `AnimationApi` continues to expose only Foundation/Assets usage requirements.
The [Graph Source Contract](./animation-graph-source-contract.md) defines canonical
field order, dependency projection, hostile-input ceilings and legacy migration.
No pre-existing graph format is grandfathered or claimed. AST graph cook/load
contributions remain subject to the dependency-content cache-key prerequisite;
authoring bytes and detached compiled tables do not claim packaged cook support.

The public change is additive: existing animation source/components and headers
retain their contracts and target dependencies. Consumers include the new owning
header through `HoroEngine::AnimationApi`; the ownership registry and dedicated
public consumer enforce those boundaries. The animation tests and public consumer
are included in Windows build/execution grouping; the consumer is registered
before CI suite finalization so Sonar coverage includes its executable. Future
graph instances consume the program
instead of building another string-based node model.

#### Replacement And Shutdown

The compiler is synchronous and publishes nothing. A replacement context requires
an exact stable graph identity, and detached candidates are returned only after
complete validation. A failed, cancelled or shutdown invocation cannot mutate a
previous program. The host retains the last good program and atomically commits a
successful candidate only when its dependency snapshot remains current. Admission
closure rejects new compiler calls; cancellation produces no callbacks or retained
worker task. Runtime generation retirement, instance reconciliation, and clip
publication binding belong to ANI-004.4/ANI-002.2 rather than this schema slice.

### Prepared Graph Instance (ANI-002.2)

`AnimationGraphInstance` belongs to `HoroEngine::AnimationRuntime`, downstream of
`HoroEngine::AnimationApi`. The host/control
owner prepares one instance using its generation-checked `AnimationInstanceHandle`
and exact pinned program, skeleton publication generation and clip snapshots.
There is no asset lookup, ambient registry activation, backend selection or scene
activation in this API; ANI-004.5 owns scene component activation. The instance
retains shared immutable dependencies rather than storing caller spans or raw
pointers. Skeleton generations are issued by the asset publication owner and must
be supplied with the actual pinned skeleton. The instance consumes the compiler's
completion-ordered occurrence/access plan; Call, Input and Output alias their
actual producer and do not introduce another interpreter schedule.

`Create` admits complete logical runtime storage (state, typed working slots,
parameter/player candidates and two committed pose buffers) and per-tick
instruction/joint/key-search work before allocation. The storage budget covers
instance-owned logical objects, excluding allocator overhead and independently
prepared immutable assets. Clip track/key policy is checked against actual pinned
assets; key-search work uses a conservative bit-width bound. Setup can allocate;
all evaluation, cancellation, failed admission and copied pose queries cannot.

The fixed-tick host calls `Evaluate` with an immutable typed parameter snapshot
and the unchanged fixed quantum. Omitted parameters use compiled defaults; stable
IDs determine overrides and duplicate, non-finite or mistyped values fail before
execution. Player-local signed rates are fixed-point millionths in [-16x, 16x];
zero holds and negative rates traverse clips in reverse. Simulation rate belongs
to fixed scheduling and is not multiplied here. Exact signed sub-tick residuals
are retained with each occurrence's independent clip cursor, including across
rate changes. Intermediate arithmetic and complete traversal budgets are checked.

The Scene owner captures all playing actors' parameters, rates and curve times
before any graph evaluates. Each actor owns a typed parameter buffer sized from
its admitted graph, charged to the same instance storage limit. Capture copies a
source's borrowed span immediately, so a source may reuse scratch storage for the
next actor. An oversized snapshot rejects the attempt before graph work begins.

Dedicated headless authority can select the process CPU job owner and a finite
join deadline. The fixed step partitions playing actors into stable contiguous
slot ranges, bounded by the CPU worker count. Each range exclusively stages its
graphs and their already allocated pose buffers. Workers consume frozen input
and job cancellation, with no Scene callbacks. The Scene retains its own
publication cancellation token, joins all submitted ranges, and publishes in
slot order after the scheduler fence. Failed submission or a missed deadline
cancels and drains accepted work before rollback can touch the same buffers.
Foundation job records allocate on this selected path. Serial evaluation keeps
its allocation-free contract. Rebuild users of the appended Scene runtime policy.

`Evaluate` stages privately. The enclosing tick owner calls `Commit` only after
all tick preflight succeeds, or `Abort` on failure. Pending cursors, residuals,
parameters and the final local pose publish together. Failed attempts publish no
new tick and leave both old poses readable. Cancellation is observed before work,
between bounded instructions and at the commit fence. The commit fence is the
linearization boundary: a later cancellation does not undo a committed tick.

### Typed gameplay parameters, triggers and authored curves

`GraphParameterInput` is the canonical typed parameter-block entry. Stable graph-local
IDs identify float, boolean, integer and trigger values. Each invocation copies its
admitted inputs before instruction execution; missing declarations, duplicate IDs,
non-finite values and variant/type mismatches return finite binding/malformed/type
diagnostics. Omitted scalar inputs retain compiled-default behavior. The graph
owns one preallocated command slot per declaration. `QueueParameter` replaces
the pending scalar value for that identity. Admitted gameplay scalar commands
take precedence over the fixed invocation input for the next committed tick.
Abort, cancellation at commit and failed evaluation retain the pending value
for retry. A successful commit consumes it. Scene admission uses the same
graph command path.

The owner calls `QueueTrigger` before evaluation. Repeated events coalesce within the
pending fixed tick. False invocation input cannot erase an accepted queued event.
Successful `Commit` consumes the queue only after the cancellation fence. Failed
evaluation, `Abort` and cancelled commit retain it for retry. Explicit true invocation
inputs are events for that invocation, not retained queue commands. Each next successful
tick reconstructs trigger values from false defaults and newly accepted events, so
gameplay output cannot remain latched. Queueing during a pending candidate, after
shutdown, from a foreign thread, against a missing identity or a scalar declaration
fails explicitly.

`AnimationParameterCurve` prepares version-1 authored data at a control boundary:
one float parameter identity and 1–4096 strictly ordered non-negative nanosecond keys
with finite values. Step and linear interpolation are explicit. Unknown versions or
interpolation, malformed keys, exceeded capacity and cancellation publish nothing.
The instance pins immutable curves, admits unique exact float bindings, and charges
logarithmic key-search work together with clip/joint work before runtime allocation.
`GraphEvaluationInput::curveTime` explicitly supplies authored timeline position
independently of clip cursors. Samples clamp at endpoints; linear interpolation uses
double intermediates. Curves apply after defaults; explicit scalar inputs take precedence.
No graph node mutates curves. Authoring hosts supply typed curve publications; the
existing graph-source codec remains unchanged and rejects undeclared serialized fields.

`CopyParameters` copies a complete immutable block in stable identity order into
caller-owned storage. Exact instance/slot/generation publication from `Commit` shares
the two-publication pose retention fence. Size, owner and stale/malformed handles fail
before any write. A trigger value describes that committed tick only, including in
historical snapshots. Failed reload preserves the queue/publications; successful reload
starts an empty queue and retires old-generation snapshots. Shutdown clears pending
events and rejects execution while historical blocks remain readable like poses.
Preparation may allocate. Queueing, evaluation, commit, abort, sampling, snapshot copy
and shutdown allocate nothing and perform no I/O.

Pose consumers use `CopyPose` into their own complete storage. No borrowed pose
pointer or consumer lease escapes. Exact previous/current handles identify the
last two committed poses; a third commit retires the oldest storage generation.
`Shutdown` closes execution and discards candidates while preserving committed
copied-query access until owner destruction. Destruction and all mutable operations
belong to the creating thread. Replacement is an explicit control transaction:
`Replace` prepares exact dependencies for the same graph and next non-wrapping
instance generation before retiring old state. Failed reload keeps the prior
instance usable; success retires every old instance/pose handle. External copies
of already copied pose values are unaffected.

Frame-hot APIs return finite typed outcomes instead of `Horo::Error`, whose owned
code/message strings allocate. `DescribeGraphInstanceFailure` projects the exact
registered diagnostic at a control/presentation boundary. Clip `TraversePrepared`
and `SamplePrepared` expose the same allocation-free status path; existing
`Traverse`/`Sample` remain diagnostic wrappers over these shared validators and
kernels. Their success behavior, codes and operation-specific messages are retained.
No Foundation diagnostic representation changes. ANI-002.5 extends the existing
compiler-owned Blend opcode into an ordered typed pose layer. Graph dependencies
define layer order; neither masks nor zero weights suspend underlying clip cursors.
Stable JointId masks compile once to dense tables, with an explicit default weight
for omitted mask entries. Unknown/duplicate joints and invalid weights fail before
publication. Finite layer Weight clamps to [0,1] and multiplies the mask; normalized
base/overlay weights sum to one for each joint. Quaternion interpolation uses the
shortest arc; translation/scale use double-intermediate convex interpolation.

Authored-track coverage is separate from completed pose values. PreserveBase keeps
the exact base for an absent overlay contribution; SkeletonReference retains the
legacy complete-pose sampling convention. Zero effective weight preserves the
base exactly. Coverage propagates with the actual contributing inputs through
layers and aliases; transform equality is never used to infer a missing joint.

AdditiveLocal applies `base * slerp(identity, inverse(reference) * sample, weight)`.
AdditiveParent applies `slerp(identity, sample * inverse(reference), weight) * base`.
Both use local translation differences and weighted reference scale ratios; they
are distinct rotation-delta spaces, not model-space hierarchy conversion. Every
additive Blend explicitly supplies ReferencePose; no reference is guessed. An
additive Clip declares its stable reference identity and requires explicit base
and reference operands, matching the exact pinned descriptor/reference generation.
It delegates to the existing clip sampler and preserves untracked base joints.

Composition writes only candidate storage. Non-finite/degenerate results fail the
entire attempt without publishing pose or cursor changes. Prepared instance storage
charges one coverage byte per working transform; admission charges dense sampling,
validation/composition and coverage work before Evaluate. All frame-hot loops are
bounded by the exact compiled skeleton and instruction limits and allocate nothing.
Replacement prepares fresh tables and storage before retiring prior handles; failed
reload retains the last good owner. Existing cancellation, Abort, copied queries
and idempotent Shutdown contracts apply to every new mode.

### Graph Parameters

Parameters are typed values exposed to gameplay:

```text
float speed
float direction
bool isAiming
int weaponSlot
```

Parameters are set by gameplay systems before graph evaluation. The graph does
not read raw input devices directly.

### Node Types

Core nodes:

| Node | Purpose |
|---|---|
| `Clip` | Sample a single animation clip. |
| `Blend` | Blend two poses by a float parameter. |
| `BlendTree` | Multi-directional blend by two axes (e.g., speed/direction). |
| `StateMachine` | Discrete states with transition rules and blend times. |
| `Layer` | Overlay an upper-body animation on a base pose. |
| `IK` | Modify a pose to reach a target. |
| `AimOffset` | Additive aim pose selected by pitch/yaw. |
| `Mirror` | Mirror a pose across a skeleton axis. |

Nodes produce poses; they do not allocate per evaluation. Memory is owned by the
graph instance.

### State Machine

A state machine node contains states and transitions.

ANI-002.4 implements these as a real schema-4 graph opcode consumed by the
prepared `AnimationGraphInstance`. The compiler emits control before guarded
children and pose completion afterward, with two lanes for independently entered
source/destination incarnations. Actual clip/subgraph players advance only in
active branches. Instance preparation admits complete state, latches, composed
and frozen poses, and event storage/work before allocation. Evaluation stages
them privately; successful tick Commit publishes clocks, cursors, poses,
parameters and lifecycle events together. Abort/cancellation/failure publishes
nothing. `CopyStateEvents` uses the same two-publication generation fence as
pose/parameter copies and performs no allocation or callbacks.

Priority ties use the lower stable transition ID. At most one new transition
starts per attempted tick; zero-duration and self transitions are supported.
Interruption uses the active rule's typed source/destination policy and requires
higher priority. It begins from the last committed composed pose through the
same pose-composition kernel used by the graph, with no alternate joint blend.
Exact state clocks retain fixed-point residuals; direct clip cycles derive from
their immutable wrap descriptors, while subgraphs may declare a bounded explicit
cycle. Nested re-entry retains non-reused entry generations. Details, migration,
event order and copied-query/reload/shutdown guarantees are defined in the
[state-machine migration guide](../../guides/animation-state-machine-migration.md)
and [graph source contract](./animation-graph-source-contract.md). Scene activation
and application composition remain ANI-004.5/#486.

- each state references a sub-graph or clip
- transitions have duration, curve, and trigger conditions
- trigger conditions should use hysteresis to avoid oscillation when a parameter
  hovers near a threshold
- transitions can be interrupted by higher-priority transitions
- state changes are deterministic given the same parameter inputs

Example states:

```text
Idle
  -> Walk (speed > 0.1)
Walk
  -> Run (speed > 3.0)
  -> Idle (speed < 0.1)
Run
  -> Walk (speed < 2.5)
```

## Blend Trees

A blend tree blends multiple clips based on up to two float parameters.

The implemented typed authoring, group namespace, marker fallback, transaction,
and migration contract is [Blend spaces and instance-scoped synchronization](animation-blend-tree-sync.md).

Common patterns:

- 1D blend by speed
- 2D directional blend by direction and speed
- freeform Cartesian blend

Interpolation rules:

- rotations use spherical linear interpolation (SLERP) or normalized lerp
- translations and scales use linear interpolation
- blend weights are normalized and clamped

## Action Playback and Animation Sequences

Typed gameplay actions, named slots, section/loop sequences, request queues,
interruption, masks, bounded envelopes and terminal result ownership follow
[Action playback, slots and animation sequences](animation-actions-and-sequences.md).
They use the existing graph instance's fixed tick and Commit boundary. Cinematic
sequence ownership and clip-notify dispatch remain separate contracts.

## Inverse Kinematics

IK nodes modify a pose after animation sampling.

Supported solvers:

| Solver | Use case |
|---|---|
| Two-bone IK | Elbow/knee bending for foot/hand placement. |
| CCD | Longer chains, less stable but simple. |
| FABRIK | Longer chains, more stable. |
| Look-at | Head/aim direction. |
| Foot-lock / foot-plant | Prevent foot sliding on slopes and stairs. |

IK inputs:

- target position/rotation in model or world space
- hint position for elbow/knee polarity
- weight and blend curve

IK is applied after graph sampling and before physics read. Physics therefore
sees the IK-modified pose for ragdoll initialization, hit-detection shapes, and
any other pose query.

## Root Motion

Root motion produces a transform delta for one authoritative fixed-tick player
interval from the animation clip's root joint.

`AnimationClipAsset::ExtractRootMotionPrepared` resolves one tracked skeleton
root for a flagged absolute clip. It reuses the directed clip traversal and
composes translation and rotation in the starting root's frame. Each directed
segment contributes its own endpoint displacement. Loop seams insert no jump
from the last key to the first, and PingPong turns compose the reverse segment.
The result includes the traversal cursor. Extraction uses caller-owned scratch
storage and does not commit the cursor or produce a movement request.

An authoritative graph instance can explicitly opt in to extraction for its
single skeleton root. The instance reserves storage for clip traversal, motion per
pose writer, and action travel when it is created. Normalized layers, blend trees,
and state transitions blend the directed deltas with their admitted weights.
Layer masks and coverage participate at the exact root joint. Synchronization
alignment and frozen poses contribute no travel. Action sections accumulate
weighted deltas in traversal order.

The fixed commit publishes the output delta beside its exact pose generation.
`CopyRootMotion` reads either resident publication without consuming it. An
aborted attempt leaves the last committed delta and cursor intact. The read
provides data for the movement owner and carries no movement authority.

An authoritative Scene host can opt into movement requests for components that
declare `RequestCharacterMovement`. The Scene adapter reads each fully staged
graph once and addresses the request to its exact entity, Animation instance,
simulation tick, and scheduler attempt. The movement owner may claim it once
before preparation and either report applied motion or reject it. An unclaimed
request reports an unavailable consumer. A claimed request without a response
fails preparation. The remainder runs from the applied pose to the requested
endpoint. Feedback joins the pose at the same commit fence, and
abort discards the request and every staged response.

When public Scene replication selects a root-motion Character, the authority
reads its committed collision-root position and heading through the same
scheduler tick used to capture the network snapshot. It expresses that pose in
the Scene parent's coordinate frame and keeps the authored local scale. The
replication field schema still determines which axes may be sent.
The receiving Scene publishes the replicated Character pose in its presentation
view during the existing replica commit. The Character collision root remains
local simulation state. A partial field update uses the last received
presentation pose as its base, and visual hierarchy traversal includes that pose
when rendering descendants.

Rules:

- root motion is optional per clip
- the authoritative delta is extracted once for the exact directed fixed-tick
  player interval; presentation and preview never produce consumable root motion
- gameplay chooses whether to consume the delta for character movement, while
  the controller owns collision-aware resolution and final transform authority
- networked games must replicate root motion parameters or resulting transforms,
  not raw animation time
- requests carry scene/instance/tick/generation identity; consumption becomes
  durable only at successful tick commit, an aborted attempt's lease and staged
  marker are discarded, and a retry may consume its newly staged equivalent
- stale, duplicate-after-commit, preview, and leaked aborted-attempt requests are
  rejected
- reverse playback can emit an inverse directed delta only when the clip/node and
  owner policy admit reverse traversal; it never reverses the physics world

## Retargeting

Retargeting maps animation data from a source skeleton to a target skeleton.

### Cook-Time Retargeting

When source and target skeletons are known at cook time, retargeting bakes a
new clip for the target skeleton. This is the preferred path for performance.

### Runtime Retargeting

Runtime retargeting uses a retargeting profile that maps joints by name or
retargeting bone type. It is supported for dynamic sources (e.g., gameplay
packages, user-generated content) but costs more per frame.

Retargeting rules:

- source pose is normalized to a reference pose
- rotations are transferred using retargeting bone type semantics
- translation retargeting scales by skeleton proportions
- root motion is recomputed for the target skeleton when the source and target
  have different proportions or root joint conventions; otherwise it may be
  reused directly. The retargeting profile declares which path to use.

## Animation Events

Animation events are named markers attached to a clip at a specific time.

```cpp
struct AnimationEvent {
    EventName name;
    AnimationTime time;
    std::optional<AnimationDeltaTime> duration;
    VariantMap payload;  // typed key-value map; see foundation type glossary
};
```

Example event types:

- `Footstep.Left` / `Footstep.Right` — authoritative locomotion presentation timing
- `WeaponSwing` — enable/disable hit box
- `ReloadComplete` — gameplay notification
- `SpawnProjectile` — fire event
- `Custom` — gameplay-defined

The animation system stages event occurrences during fixed-tick evaluation and
publishes them only after that tick commits. Consumers subscribe by typed event
identity. Events do not directly spawn gameplay objects; they enter bounded owner
queues for a later permitted boundary. Reverse and large-interval traversal follow
ADR-061's eligibility and atomic preflight rules.

When an application maps an occurrence to sound, the Audio adapter preserves the
animation player generation, event ID, traversal/loop ordinal, direction, and
committed tick/time under
[ADR-068](../../adr/068-music-transport-and-cross-system-ownership.md). Audio owns
mapping that committed timestamp to its current sample epoch and deduplicating the
stable occurrence. Presentation pose sampling, editor scrub, or a failed tick never
submits Audio work, and callback completion cannot change Animation's event cursor.

[ADR-091](../../adr/091-footstep-and-locomotion-event-ownership.md) specializes
footstep ownership. Animation publishes the typed committed marker occurrence but
does not query a surface or call Audio/VFX. After tick commit, an application-owned
adapter correlates it with the exact same-tick Character surface snapshot and
deduplicates one semantic request. Character never synthesizes missing footstep
timing, and stale/missing support evidence suppresses presentation.

## Skinning

Skinning transforms mesh vertices by joint matrices.

`Horo/Animation/SkeletalMeshSkinning.h` is the backend-neutral ANI-001.4
asset boundary. A `SkeletalMeshId` identifies the persistent mesh independently
of a resident vertex buffer. Each immutable publication binds to one exact
`SkeletonId`, skeleton contract version, and non-reusable
`SkeletonAssetGeneration`; an older generation fails closed instead of silently
remapping to a reloaded hierarchy.

Vertices and section palettes use stable mesh-local `SkinningJointId` values.
The binding owns an explicit one-to-one remap to stable skeleton `JointId`
values, so neither names nor dense hierarchy positions become identity. Load or
cook validation sorts remaps, LODs, sections, palettes, and influences into one
canonical form. Influences must be finite and positive, are normalized in
double precision, and are ordered by descending normalized weight with stable
joint identity as the tie-breaker. Sections form a complete non-overlapping
vertex partition and every influence must belong to its section palette.

All LOD, vertex, section, remap, palette, and influence counts are bounded by a
captured policy and immutable hard ceilings. Validation is transactional at a
load, cook, or owner control boundary: cancellation, shutdown, version skew,
reload identity mismatch, stale skeleton generation, or malformed input
publishes no partial replacement. A successful `SkeletalMeshSkinningAsset`
owns its canonical snapshot independently of candidate and skeleton object
lifetimes. Animation runtime storage, pose palettes, renderer resources, and
backend-native handles remain outside this contract.

### GPU Skinning

Default path. The animation system uploads:

- joint matrices palette (model-space transform × inverse bind matrix)
- per-vertex joint indices and weights

The renderer consumes this in the vertex shader. Joint palette updates happen
once per skinned mesh instance per frame.

### CPU Skinning

Fallback path. The animation system computes deformed vertices on the CPU and
uploads the resulting vertex buffer. Used for:

- platforms without viable GPU compute
- debugging
- custom deformation not expressible in vertex shaders

CPU skinning must be explicitly enabled per mesh and is slower.

## Integration

### Scene Runtime

Skinned meshes and animation graph components live in the scene runtime. During
scene conversion:

- skeleton references are resolved
- clips are loaded or referenced
- graph instances are created
- skinned mesh render instances are registered

### Update Order

The authoritative non-AI path follows ADR-061 inside every attempted fixed tick.
This remains distinct from ADR-022's AI phase graph, but both paths are fixed-tick
contracts. Catch-up evaluates animation separately for every attempted tick; one
render-frame pose is never reused as the authoritative input to several physics
steps.

```text
Attempted Fixed Tick
  Gameplay/AI/Nav and owner-admitted cinematic inputs stage parameters, movement,
  desired heading and kinematic-platform targets
  Animation evaluates candidate pose, eligible IK, events, and root-motion delta
  Physics freezes Character query/support/platform-motion evidence
  Character applies platform carry and resolves desired movement plus root motion
  Physics applies staged commands, steps once and publishes body/pose overrides
  Character finalizes support and its authoritative collision-root transform
  Animation composes admitted overrides and finalizes candidate pose
  Tick commit publishes Physics, Character/transforms, player state, events, and poses

After FixedUpdate
  Presentation interpolates committed poses and applies presentation-only overlays
  Render extraction reads the immutable frame pose and joint palette
```

Simulation-affecting IK runs before controller/physics consumption. Post-physics
or presentation IK cannot feed same-tick root motion, movement, or colliders.
Interpolated cinematic overlays apply only to the render/preview snapshot after
movement authority resolves. Only owner-admitted non-interpolated fixed-tick inputs
participate in movement-producing evaluation.

The Character controller moves before Physics and performs only support/transform
finalization after Physics; it never performs a hidden second move. Platform carry,
capsule up/heading, root rotation and visual orientation ownership follow
[ADR-089](../../adr/089-character-controller-ownership-implementation-and-update-order.md)
and [Character Controller Architecture](./character-controller-architecture.md).

### Render Extraction

The renderer receives:

- transform
- mesh asset
- material
- frame-owned immutable joint palette snapshot/lease
- bounds

Bounds for skinned meshes must account for pose extents. Conservative bounds may
be used when exact pose bounds are too expensive.

### Physics

Physics reads pose for ragdoll initialization or hit-detection shapes. Physics
never writes Animation Runtime storage. Ragdoll or procedural physics publishes a
typed post-step override for the exact scene, instance, skeleton, tick, joint map,
and pose generation. Animation validates and composes it under explicit
`AnimationDriven`, `PhysicsDriven`, or `Blended` authority, then publishes the
committed pose. Animation-to-physics handoff is explicit and generation-checked.

## Asset Formats

The following JSON fragments are illustrative projections of typed Animation
values. They are not canonical files, do not assign persistent identity, and do
not define import or cooked bytes. ANI-001.8 owns those contracts in
[Animation Asset Pipeline Contract](./animation-asset-pipeline-contract.md).

### Skeleton Asset

```json
{
  "schemaVersion": 1,
  "assetType": "skeleton",
  "joints": [
    {
      "name": "Hips",
      "parent": -1,
      "inverseBindMatrix": [...],
      "defaultTranslation": [0, 1, 0]
    }
  ]
}
```

### Animation Clip Asset

```json
{
  "schemaVersion": 1,
  "assetType": "animation_clip",
  "skeleton": "skeleton_humanoid_001",
  "duration": { "numerator": 1, "denominator": 1 },
  "sampleRate": { "numerator": 30, "denominator": 1 },
  "wrapMode": "Loop",
  "hasRootMotion": true,
  "tracks": [
    {
      "joint": "Hips",
      "translationKeys": [...],
      "rotationKeys": [...],
      "scaleKeys": [...]
    }
  ],
  "events": [
    {
      "name": "Footstep.Left",
      "time": { "numerator": 1, "denominator": 4 }
    }
  ]
}
```

The rational objects above are illustrative schema values in seconds and samples
per second. ANI-001.6 owns their final field widths and normalization rules.
Durations use `AnimationDeltaTime`; cursors and event positions use
`AnimationTime`. Decoders reject zero denominators, overflow, non-canonical
fractions, and values outside the clip's declared duration instead of converting
through binary floating point.

### Animation Graph Asset

```json
{
  "schemaVersion": 1,
  "assetType": "animation_graph",
  "skeleton": "skeleton_humanoid_001",
  "parameters": [
    { "name": "speed", "type": "float", "default": 0.0 }
  ],
  "nodes": [...],
  "outputNode": "..."
}
```

## Diagnostics And Validation

- Skeleton mismatch between clip and mesh produces errors at import time.
- Graph cycles are rejected at compile time.
- Missing clips or parameters are reported with asset paths.
- IK targets outside reachable range degrade gracefully rather than exploding.
- Root motion clips used without root joint metadata produce warnings.

## Testing Requirements

- Unit tests for pose hierarchy updates and matrix multiplication.
- Sampling tests for loop/ping-pong wrap modes.
- Fixed-tick determinism tests across different render cadences and catch-up grouping.
- Pause, single-step, simulation-rate, reverse, and large-interval budget tests.
- Blend tree tests verifying normalized weights and rotation correctness.
- IK solver tests for known configurations.
- Retargeting tests comparing source and target poses.
- Visual regression tests for skinned mesh playback.
- Root-motion duplicate/stale request and physics-override authority tests.
- Cinematic per-joint Override/Blend/PresentationOverlay, continuing underlying graph,
  entry/exit handoff, PhysicsDriven conflict and typed gameplay-parameter suppression.
- Preview/play isolation, stale pose lease, reload, scene replacement, and shutdown tests.
- Performance tests for joint palette upload and GPU skinning throughput.

## Related Documents

- [Animation Editor UI Reference](../../../mock-studio/designs.md#architecture-runtime-animation-editor): clip timeline, state machine, blend tree, events, and skeleton preview panel.

- [Rendering Architecture](./rendering-architecture.md): skinned mesh render
  extraction and joint palette binding.
- [Cinematic Sequencer Architecture](./cinematic-sequencer-architecture.md): timeline,
  tracks, clock authority, and evaluation phase integration.
- [ADR-118: Animation, Character and Gameplay Authority During Cinematics](../../adr/118-animation-character-and-gameplay-authority-during-cinematics.md)
- [Physics Architecture](./physics-architecture.md): ragdoll, hit detection, and
  animation/physics handoff.
- [Asset Pipeline](./asset-pipeline.md): clip import, compression, and cook.
- [Animation Asset Pipeline Contract](./animation-asset-pipeline-contract.md):
  canonical authoring payload, import settings, dependency, cook, diagnostic,
  and migration ownership.
- [Advanced Rendering Architecture](./advanced-rendering-architecture.md):
  meshlets, GPU-driven rendering, and virtual geometry boundaries.
