# Scene Runtime Architecture

`QueueTrackedStructuralCommands` provides a retainable immutable receipt for one
complete Scene transaction. Prefab Runtime uses this dedicated evidence without
consuming global host operation notifications. Receipts preserve the original
pre-publication error or the committed group identities through service shutdown.
Scene makes committed receipts visible after installing the new aggregate and
before calling post-publication hooks. Hook faults remain distinct host errors
and do not reverse committed topology. `DestroyGroup` validates complete resource-group membership,
exact generations and cancellation, then retires reverse topology atomically.
Cook-projected reference interfaces and inherited spawn lineage are immutable
Scene-owned group metadata; Scene resolves interfaces after complete reservation
and rechecks external compatibility before aggregate publication. None of these
contracts adds a dependency from Scene to Prefab or Gameplay Runtime.

## Purpose

This document defines the runtime scene model, ECS ownership, entity and
component identity, system scheduling, scene transitions, authoring conversion,
serialization boundaries, and runtime references.

## Core Decisions

`HoroEngine::RuntimeSceneDefinition` owns the detached immutable definition,
its validation and the built-in component schema. Codecs can link this target
without entity storage, frame scheduling, render data or save infrastructure.
The definition and authored Scene source link `HoroEngine::AnimationSceneModel`
for typed animation values and their validation. Animation asset evaluation and
runtime activation are composed separately.
`HoroEngine::RuntimeSceneCore` owns entity storage, structural commands and
borrowed scene views. It exposes the definition headers through its dependency
on the definition target. Consumers such as audio extraction
can link this target without pulling in Save storage or Scene service publication.
Camera resolution and light extraction also use Core for scene reads.
`HoroEngine::RuntimeSceneService` owns queued activation, aggregate publication,
retirement, and ordinary or activated child instances. Callers that construct
`RuntimeSceneService` or open Scene instances link this target. It uses the
synchronous restore publication contract from `HoroEngine::SaveSceneContracts`,
so an attached restore owner can still commit all prepared roots together.
Core uses the durable identities and participant contracts from the same
target. Consumers of canonical archive metadata and reference encodings link
`HoroEngine::SaveCanonicalData` directly or through `HoroEngine::Runtime`.
`HoroEngine::RuntimeScene` owns the saved-scene baseline and content adapters and
continues to expose the service, Core, and their existing headers. Persistence
compositions and callers of the archive adapters link it explicitly.
Consumers that only carry live entity references include `EntityIdentity.h`
from `HoroEngine::SceneIdentity`. `RuntimeScene.h` still exposes those types to
existing runtime consumers.

- Editor documents and runtime scenes are separate models.
- `RuntimeSceneDefinition` is the immutable handoff into runtime construction.
- One scene runtime owns its registry, systems, physics bindings, and
  scene-scoped resources.
- Entities use generation-checked runtime identities.
- Structural ECS changes occur at explicit synchronization points.
- System order is declared and validated; it is not determined by event order.
- Persistent files store stable logical IDs, never runtime addresses or handles.
- Scene transitions are transactional and generation-aware.

`SceneComponents.h` remains the aggregate include for authored component values.
Consumers of only authored camera values link `HoroEngine::SceneCameraContract`
and include `CameraComponent.h`. Consumers of lights, triggers, and audio
components link `HoroEngine::SceneComponentValues` and include
`LightComponent.h`, `TriggerVolumeComponent.h`, or `AudioSceneComponents.h`
directly. `HoroSceneAuthoring` exposes the aggregate and owns Navigation scene
component validation. The Scene source
model uses `HoroSceneAuthoring` to decode authored values independently of
`HoroRuntimeScene`. `HoroNavigationSceneModel` supplies types and validation
used by Scene components. Consumers of Navigation definition files link
`HoroNavigationAuthoringModel`. Consumers of navmesh data, baking and backend
contracts link `HoroNavigationApi` explicitly. Scene canvas references use
`HoroUiSceneContracts` for the stable IDs and canonical text codec shared with
Runtime UI. `HoroSceneAuthoring`
and `HoroRuntimeScene` expose that contract to scene consumers. Consumers that
run or inspect the UI service link `HoroRuntimeUi` explicitly. Source schema
versions and representations stay the same.

The `scene-source` profile builds authored Scene serialization, Prefab
authoring, conversion to detached Scene definitions, and the cooked definition
codec. The full product uses the same target definitions. Conversion and cook
link `HoroEngine::RuntimeSceneDefinition` and accept the same definition as the
live host. The profile runs without Scene publication, Save storage, native
Physics, or renderer targets. Run the existing conversion and Prefab expansion
suites with `python3 scripts/dev.py test --module scene-source --suite HoroSceneRuntimeConversionTests --suite HoroPrefabSceneExpansionTests`.

`HoroSceneModel` owns the property binding registry and uses component identities
from `HoroGameplayAuthoringModel`. Consumers of the registry link `HoroSceneModel`.
Consumers that generate meshes link `HoroPrimitiveMesh`.

`HoroRuntimeScene` uses `HoroGameplaySceneContracts` for gameplay service
identities and persistence installation, and `HoroAISceneModel` for authored
agent values and validation. Module SDK consumers still link `HoroGameplayApi`,
which exports the gameplay scene contracts along with gameplay module,
replication and native AI registration.

## Implemented SCN-001 Baseline

The implemented SCN-001 baseline is the backend-neutral
`HoroEngine::RuntimeScene` target. With AST-001B it depends on Foundation,
Runtime, and the backend-neutral Assets API; it does not depend on editor
documents, renderer backends, physics, or GUI types.

The baseline deliberately stops short of a complete ECS. It provides:

- immutable, validated `RuntimeSceneDefinition` values
- owner-thread `RuntimeScene` storage and allocation-free borrowed views
- `EntityRef { SceneRuntimeId, EntityId }` stale-reference validation
- transactional activation, replacement, unload, and structural command batches
- deferred `Create(RuntimeEntityCreateInfo)` and `Destroy(EntityRef)`
- editor preview extraction from the active runtime scene.

Every create command supplies the complete initial transform, optional existing
parent, optional authored identity, primitive descriptor, and initial typed
component set. Component add/remove, reparent, system scheduling, and parallel
iteration remain future ECS work.

Scene activation and structural batches commit only during
`CommitDeferredLifecycleChanges`. A candidate is prepared without touching the
active scene; a failed preparation or structural batch preserves the active
scene. Only one preparation, transition, or structural batch may be pending at
a time.

`RuntimeScene` is neither copyable nor movable. One published runtime identity
therefore has exactly one owner. Structural slots, the free list, and authored
lookup index live in private `RuntimeSceneStorage`. A structural transaction
copies only this identity-free storage into a private candidate, validates the
whole command batch, and publishes it with one owner-thread swap. The candidate
cannot escape through the public API and never carries `SceneRuntimeId`.

Each published storage has a monotonically increasing structural revision.
`RuntimeSceneView` captures that revision; a successful non-empty mutation makes
older views stale, while an empty batch or failed mutation preserves both the
revision and existing views. Scene replacement creates a new runtime identity,
so every `EntityRef` from the replaced scene is rejected even if slot and
generation values coincide.

A Scene allocates one small liveness observation at cold construction. Borrowed
views retain only a weak observation and copied identity values, never Scene or
component storage. Before any storage read, the view checks its owner thread,
observation lifetime and captured structural revision. Destruction revokes the
observation before subsystem/storage teardown; reused owner addresses cannot
make an old view current. `View` and view queries allocate nothing. Copied runtime,
definition and preparation identities remain inspectable after retirement.
`SameIncarnation` compares the captured weak owner identity across structural
revisions. A caller must also have a current view to access storage.
This C++ value-layout change requires the paired native gameplay boundary22 /
`gameplay-sdk22` fingerprint. Rebuild hosts, native modules and consumers together;
the canonical module loader rejects SDK21 before activation.

`HoroEngine::RuntimeSceneCore` exposes the read contract through
`RuntimeSceneView.h`, including borrowed entity, asset and baseline evidence.
Code that reads a component payload includes `RuntimeSceneDefinition.h` at
the point of use. Scene owners and structural command producers use
`RuntimeScene.h`, which also provides the read declarations for existing
callers. Runtime asset pins use `AssetPayloadLease.h` from
`HoroEngine::AssetRuntime`. The mutable cache stays in `AssetPayloadCache.h`.

Host integrations implement activation through `SceneActivationParticipant.h`
and group or baseline transactions through `SceneStructuralParticipant.h`.
These headers expose the existing participant and candidate contracts without
the Scene writer, command buffer, or service. The owning target and virtual
contract versions stay the same. Include `RuntimeSceneDefinition.h` separately
when a participant needs to inspect authored component data.

Entity generations start at one. Destroyed slots are reused in deterministic
LIFO order after incrementing the generation. A slot at the configured maximum
generation is retired permanently; generations never wrap and therefore cannot
make an ancient reference valid again.

Initial construction consumes the immutable definition's existing schema and
unique-ID proof, so inserting into fresh private storage does not rescan prior
authored IDs. Definitions with parent references build a temporary load-time
identity index to resolve parents independently of declaration order; flat
construction needs no extra parent index. Dynamic structural creation still
validates schema, parent generations and duplicate authored IDs before insertion.
No view lookup, entity identity, generation or publication contract changes.

The steady-state path with no pending transition or structural batch performs no
scene-owned heap allocation. Definition building, candidate preparation,
activation, and structural mutation are load/mutation paths and may allocate.

## Implemented AST-001B Asset Resolution

`RuntimeSceneDefinition` carries a canonical AssetId-sorted set of required
`SceneAssetDependency { AssetId, expected AssetTypeId }` values.
`SceneDefinitionBuilder::RequireAsset` deduplicates identical requirements and
rejects one identity requested with conflicting types. The definition is an
in-memory typed handoff, not a serialized schema, and therefore carries no
format version or migration policy.

All three Scene preparation queue entry points borrow `const RuntimeSceneDefinition&`
for their synchronous admission call. An asset-bearing operation copies the complete
immutable definition into its detached private preparation inside the existing
allocation-error boundary; it retains no reference to the caller. Validation still
precedes owned allocation, and publication-check/aggregate-restore ownership keeps
its existing transfer, rollback and retirement rules. The private dependency-entry
vector uses a fallible empty count constructor so checked-library bookkeeping can
unwind through that same preparation boundary.

This avoids an allocating MSVC checked-vector move of the definition before the
queue method can catch allocation failure. It preserves entity aggregate layouts,
activation publication timing and the original asset discovery last-good transaction. Lvalue and rvalue callers
remain source-compatible; an rvalue definition is no longer consumed at admission.
Exact pointer-to-member signatures for the three queue methods must use
`const RuntimeSceneDefinition&` instead of a value parameter, and dependent binaries
must be rebuilt. The original exhaustive Scene discovery allocation regression is
retained without narrowing its failure window or excluding checked-library work.

Definitions and builders now transfer one private unique storage owner. Empty
builder construction and definition/builder moves remain allocation-free and
`noexcept`, including checked MSVC libraries; no vector object is moved through
`Result<RuntimeSceneDefinition>`. This preserves the saved-scene decode handoff's
nothrow result-transfer requirement. Copies still detach all authored storage;
copy assignment prepares that detached copy before replacing the destination.
Moved-from definition views are empty, and moved-from builders remain reusable.

The first authored mutation or `Build` materializes cold storage with fallible
empty-vector constructors. `Add`, `RequireAsset` and `RequireTriggerVolume`
borrow const input and copy it into owned storage. Geometric capacity growth
prepares and copies existing authored values before swapping the completed
buffer, avoiding checked element moves inside `noexcept`. This adds one cold
storage allocation per materialized owner; no frame-path allocation or throughput
claim is introduced. Existing Scene discovery allocation sweeps remain intact,
and the scene discovery suite is mandatory in Windows CI.

The private parent, navigation, physics and AI validation indexes use ordered storage in checked MSVC builds:
that library's hash-vector constructor allocates an iterator proxy inside
`noexcept`. Ordered construction lets allocation failure reach the same Scene
preparation error boundary. Other profiles retain hash lookup; checked lookup is
logarithmic and no throughput claim is made. Authored order, duplicate rejection,
parent resolution and publication decisions are unchanged.

This is an in-memory C++ ABI change, not a wire/schema migration. Rebuild clients
and update exact pointer-to-member types for the three builder mutation methods
from value parameters to const references. Rvalue inputs are no longer consumed
by those mutation calls. Scene admission, source decoding and cell/prefab
production continue to build detached definitions before publication.

`RuntimeComponentSet` keeps its aggregate fields and layout. Its four empty
component buffers use fallible count construction so checked-library allocation
failures during slot construction reach the preparation rollback boundary.
Default construction can therefore throw `std::bad_alloc`; callers requiring
construction under memory pressure must retain their allocation-error boundary.
The exhaustive discovery rollback sweep and a component-construction fault sweep
cover this behavior.

Publication swaps the already prepared active and pending aggregate buffers.
The pending slot temporarily retains the retired aggregate through restore
completion observers, then releases it in the existing reverse-owner order.
The transfer adapter only borrows that slot, so no checked-vector construction
or extra heap allocation occurs inside the no-fail publication cutoff.

The cold resolved-asset handoff now borrows an rvalue buffer through private
preparation calls and swaps it into fallibly constructed Scene storage. This
avoids checked-vector moves inside `noexcept`. The public `RuntimeScene`
constructor consequently takes an rvalue vector reference; callers that retained
an lvalue buffer must make an explicit detached copy and pass that copy with
`std::move`. `CreateResolved` transfers its prepared buffer, while `CloneActive`
explicitly copies the active buffer within its allocation-error boundary. Rebuild
clients for this C++ ABI change; payload and serialized schemas are unchanged.

`RuntimeSceneService::QueuePreparation` is the single activation admission path.
The former public prepare/candidate activation pair does not exist. Assetless
definitions remain valid for editor preview and headless use. Asset-bearing
definitions require an injected `AssetRegistry` and `AssetLoadService`.

Preparation pins one immutable registry snapshot, validates every required ID
and expected type before I/O, and submits bounded asynchronous loads. The
default limits are 1,024 dependencies, eight concurrent requests, and one GiB
of logical resident bytes per candidate. Limits are explicit and configurable.
The byte budget includes reused and newly loaded payloads exactly once per
candidate. It is not a process-global memory budget; old and replacement scenes
may temporarily coexist at the lifecycle boundary.

Budget accounting is incremental. After each reused payload or completed load,
the running total is checked before more work is admitted. An over-budget,
empty, missing, mistyped, cancelled, or provider-failed dependency cancels the
remaining preparation and preserves the active scene. Provider errors keep
their original error code and gain scene/asset diagnostic context.

Published registry state is immutable. Workers use only the `AssetRecord` and
revision captured by `AssetLoadService`; they never query mutable registry
state. At the owner-thread safe point, the service compares the captured
revision with the authoritative registry revision. A stale candidate is
dropped, even when every worker completed successfully.

An assetless Scene captures the configured registry revision when staged, so
later cell attachments can use the active Scene's admission evidence. A Scene
service with no configured registry uses the empty registry revision.

An active scene pins immutable payload leases. A replacement at the same
registry revision reuses each matching AssetId/type payload independently;
dependency input ordering has no meaning. Reused bytes still count toward the
candidate logical budget, but shared physical storage is not duplicated.
`RuntimeSceneView::FindAsset` provides allocation-free typed ID/type/byte access.

`QueuePreparation`, `QueueUnload`, structural commands, lifecycle phases, and
`Shutdown` are owner-thread operations. Cross-thread callers require a future
host command queue. A second operation is deliberately reject-and-retry with
`scene.operation.in_progress`; AST-001B does not add an unbounded transition
queue. Unload requests cooperative cancellation and drops the candidate without
waiting on the owner thread; shutdown cancels and joins owned preparation
handles before service destruction. Runtime identities are monotonically
assigned only after a complete candidate is built; failed preparations do not
consume an identity.

## Runtime Scene Cell Payload Production

`HoroEngine::SceneCellPayload` owns the Scene-side CoreEcs semantic baseline and
host-composed admission seam. It depends on `RuntimeScene` and `WorldStreaming`;
neither of those targets depends on the integration target or on each other.
`RuntimeSceneCellPayload` owns one immutable, complete `RuntimeSceneDefinition`
plus its durable partition/cell/Scene identity and exact non-zero source revision.
It contains no editor document, source path, prefab resolver, runtime handle or
live residency generation. This is an in-memory provider handoff; it introduces
no binary schema or migration and does not modify ADR-023's canonical container.

`CookRuntimeSceneCellPayload` accepts the complete offline-expanded typed cell
snapshot and the captured expected publication. The supplied immutable partition
must contain that exact cell. Entity IDs, authored order, hierarchy and supported
component data are preserved. Missing external parents fail Scene validation;
the cooker cannot silently detach a child or reinterpret its transform. Project
component and behavior schemas must be declared explicitly at their exact
versions; opaque bytes are preserved without runtime schema conversion. Stable
behavior instance IDs must be unique across the cell baseline. Existing Scene
validation owns all other component and cross-component invariants.

Mandatory entity, dependency and retained-byte ceilings reject complete oversized
inputs before ownership copying where feasible. The retained-byte metric includes
entity/dependency records and their nested vector elements, type names, field names,
strings and opaque bytes, including dependencies projected by the Scene builder.
It is a host storage estimate, not a wire size, allocator peak, or live streaming
reservation. Validation scratch and allocator overhead remain separate. A valid
empty cell produces an empty definition. Cooperative cancellation is checked
between copying units and immediately before output publication. Failure publishes
no payload and changes no source or runtime state.

`QueueRuntimeSceneCellPayload` copies the source-free definition into the existing
`RuntimeSceneService` detached aggregate preparation. It accepts an exact runtime
fence separately from cooked content and retains a shared lease to the explicit
host `SceneCellPayloadAuthority`. The host authority owns current content revisions,
partition/cell fencing, reservations and the required provider barrier. Its pure,
bounded predicate runs at admission and again immediately before aggregate
publication through an owned `ScenePublicationCheck`; cancellation is checked at
both points. Invalid or superseded evidence prevents publication and preserves the
active Scene. Deferred failure is reported through `TakeOperationError`.

The Scene service owns pending storage, asset requests, cancellation, replacement,
unload and shutdown exactly as for other immutable definitions. The publication
check retires on immediate failure, pending cancellation, deferred failure or
successful commit; it owns no provider resources. This seam prepares/replaces one
cell Scene domain. A host must not use it to replace an unrelated aggregate Scene
or claim multi-cell merge support. Already published cell eviction and aggregate
World Streaming activation remain under their existing owner transactions.

### Runtime data-layer membership and filtering

`RuntimeSceneCellLayers` (WST-004.8) transfers one complete cell baseline and owns
only canonical stable entity/layer edges plus exact layer classification references.
Membership and manifest flags are source-revisioned cook facts; mounted owner tokens
and layer states remain runtime input. Encoding validates complete topology,
canonical references and mandatory count/storage ceilings before transfer.

`FilterRuntimeSceneCellLayers` joins complete target-policy and layer-state snapshots.
Unconditional entities survive; a multi-layer entity survives exactly once when any
member layer is target-included and Activated. Other states cannot activate content.
Selection preserves authored order and passes the existing Scene builder, so removing
a required parent/reference fails rather than rewriting it. Complete baseline asset
requirements remain conservative, including opaque gameplay requirements.

`QueueRuntimeSceneCellLayers` uses the existing detached Scene preparation path and
retains an owned copy of exact content, owner, policy and every layer-state fence.
The shared explicit host authority checks all evidence plus current cell fencing and
provider/reservation readiness at admission and safe-point commit. Replacement,
failure, cancellation, unload and shutdown keep ordinary Scene transaction semantics.
Neither encoding nor filtering owns live state or changes ADR-023 wire formats.
See [migration details](../../guides/runtime-scene-cell-layers-migration.md).

## Independent Cell Baseline Ownership (WST-005.6)

`QueueRuntimeSceneCellAttachment` attaches independent flattened baselines to the
existing canonical `RuntimeSceneService`. It uses the backend-neutral
`SceneCommandBuffer::AttachBaseline` structural contract; RuntimeScene does not
depend on WorldStreaming. The SceneCellPayload integration owns the full durable
partition/cell identity, epoch/generation fence, cancellation observers and shared
host authority. Only the existing Scene safe point publishes ownership.

The host supplies the complete prepared canonical artifact closure in dependency
order. Envelope identity/type/hash validation and the current catalog check precede
publication. Asset loading, provider readiness and live reservations remain with
their existing owners; this operation performs no asset I/O or backend discovery.
Each baseline retains immutable integration identity evidence (partition, cell and
mounted epoch for CoreEcs) independently from its terminal readiness authority.
Replacement and retirement compare that exact owner as well as the content revision;
a valid foreign-cell authority cannot retire another cell with the same source ID.
Each baseline owns generation-qualified entity slots and shares immutable artifact
allocations through named leases. Empty cells also own records and resource pins.
`FindBaseline`, `FindRuntimeSceneCellAttachment` and entity `groupAssets` expose
borrowed ownership evidence. The immutable identity lease contains no service,
callback, I/O or native ownership.

Baseline Scene IDs and authored object IDs must be unique in the final canonical
world. Admission requires positive aggregate ceilings for baseline records,
entities and named resource pins. Replacement names the exact old source revision
and requires a newer revision; an ordinary attach requires absence. Retirement
names the exact published revision. Ordinary entity destruction cannot bypass
baseline ownership. A foreign child depending on an attached hierarchy blocks
retirement without partial removal. An eviction is a new fenced owner operation,
not cancellation of already-published state.

The structural storage candidate contains all hierarchy, Physics reference fixups,
resource pins and ownership metadata. Native structural owners prepare and validate
before the final cell predicate/catalog/cancellation check. Their no-fail publish
and the Scene storage transfer preserve the canonical runtime domain and every
unrelated resident EntityRef. Retired pins remain alive through owner retirement
and after-publication notifications. Failure destroys only unpublished state.
`CancelRuntimeSceneCellOperation`/`CancelPendingBaseline` cancel only the exact
queued runtime/content/residency attempt, including its generation;
foreign/mixed batches are preserved. Whole-world replacement, unload and idempotent
shutdown retain existing aggregate owner ordering and release all cell ownership.

This is an additive contract: callers using the existing one-domain
`QueueRuntimeSceneCellPayload` retain its explicit replacement semantics. Hosts
integrating multiple cells migrate to the attachment seam and stop creating one
Scene service per cell. All C++ consumers rebuild against the extended header;
there is no serialized schema change or native backend API change.

## Model Boundary

```text
SceneDocument
    |
    | validate and convert
    v
RuntimeSceneDefinition
    |
    | instantiate
    v
SceneRuntime
    +-- Registry
    +-- Systems
    +-- PhysicsWorld
    +-- ResourceLeases
```

`SceneDocument` may contain editor metadata, incomplete drafts, selection hints,
and authoring conveniences. Runtime modules do not parse it directly.

`RuntimeSceneDefinition` contains validated, typed, backend-neutral data needed
to instantiate a runtime scene.

## Physics Shape Boundary

[ADR-085](../../adr/085-physics-shape-authoring-cook-and-runtime-boundary.md)
requires scene conversion to resolve every collider to an exact published Physics
shape artifact and stable material/subshape bindings before activation. Runtime
scene data carries Horo identities, expected artifact digests and body-motion
intent, never source paths, raw geometry or solver-native handles.

Scene preparation acquires immutable shape leases. Activation fails atomically
when a required artifact is absent, incompatible or exceeds limits; Runtime does
not import, cook or invent a fallback collider. Reload prepares candidate leases
off to the side and commits body shape swaps only at the Physics pre-step safe
point. Retired leases remain alive until scene, query and in-flight Physics readers
have drained.

[ADR-086](../../adr/086-collision-layer-profile-and-query-channel-policy.md)
also requires scene conversion to resolve each collider's stable project
`CollisionProfileId` against the exact locked collision-schema fingerprint.
Candidate preparation acquires one immutable filter-schema generation and compiles
private runtime/native tables; scene data never stores display names, bit positions
or solver object layers. Missing or stale profile/channel IDs block activation
rather than using the project's authoring default.

[ADR-087](../../adr/087-scene-to-physics-ownership-and-conversion.md) defines the
owning conversion and activation transaction. Scene Model carries explicit typed
rigid-body, collider and constraint intent; Physics alone validates semantics and
builds a canonical `PhysicsScenePlan` plus detached world candidate. A collider
never infers a body from hierarchy/render data, and a constraint never binds a
runtime entity handle or creates a missing endpoint.

The host injects Physics through the generic scene activation-participant seam;
RuntimeScene does not interpret solver semantics or discover services. The one
`RuntimeSceneService::QueuePreparation` candidate owns detached ECS storage and
all participant candidates. At `CommitDeferredLifecycleChanges`, ECS, resource
leases, Physics world and the private generation-scoped binding table publish as a
single no-fail bundle. Any earlier failure/cancellation destroys only candidate
state, consumes no public identities and preserves the prior active scene/world.

[ADR-144](../../adr/144-destruction-ownership-authority-state-and-runtime-geometry-boundary.md)
uses the same aggregate seam for destruction. Scene data carries only stable
destructible/fracture-asset/policy binding intent. The scene-scoped Destruction owner
commits canonical health, semantic phase and chunk/support membership; Physics and
Render prepare pre-cooked chunk representations privately. RuntimeScene exposes the
new semantic revision, entity/component set, intact/chunk visibility and required
bodies only through one complete activation root. Core 1.0 never generates missing
mesh topology or collision during scene activation.

[ADR-146](../../adr/146-destruction-runtime-activation-physics-cleanup-and-rollback.md)
specializes that seam for intact-to-chunk transitions and cleanup. One transition ticket
closes the exact semantic snapshot, ECS batch, Physics/Render receipts, leases and peak
reservation. Participant-private publication remains unreachable through ordinary
Scene/Physics/Render queries; `CommitDeferredLifecycleChanges` is the sole public
visibility and rollback boundary. Pre-commit failure preserves the old root, while
post-commit restore, dormancy or recovery requires a new revisioned aggregate
transaction. RuntimeScene never infers fracture from a body or rewinds native handles.

## Navigation Authoring And Runtime Boundary

[ADR-105](../../adr/105-navigation-asset-and-scene-ownership-boundary.md)
requires `SceneDocument` to store typed navigation intent only. Stable Scene
object/component/contribution IDs identify explicit surface, geometry-source,
modifier, grounded-link and dynamic-obstacle declarations that reference a tracked
`NavigationDefinition` AssetId. Components never serialize generated triangles,
polygons, adjacency, tiles, provider refs/blobs or runtime topology handles.

The application bake operation captures one immutable, revision-consistent view of
the Scene intent and exact accepted geometry artifacts. That
`NavigationBakeInputSnapshot` is derived operation state, not a Scene revision or
asset. Asset Pipeline publishes its validated `GroundedNavMeshArtifact`; generated
data never modifies document dirty state, undo history or source serialization.

Scene conversion resolves each required definition/profile/scope to an exact
published artifact identity and expected digest. Navigation prepares a detached
generation-scoped topology candidate through the activation-participant seam. The
candidate publishes atomically with the Scene; missing, stale, corrupt or
unsupported required navigation rejects activation and preserves the old Scene.
An explicitly optional capability may activate with typed `NoNavigationData`, but
neither required nor optional policy authorizes runtime bake, source I/O or a fake
path. Dynamic obstacle/carving state is runtime-owned transient overlay state and
cannot write back into the Scene or cooked base.

[ADR-107](../../adr/107-navigation-query-consistency-and-snapshot-ownership.md)
binds one `NavigationWorldId` and combined query-snapshot root to the exact active
`SceneRuntimeId`. Scene unload/replacement closes old navigation admission and
requests cancellation before commit, then publishes a never-reused world
incarnation with the new Scene. Old read leases may keep provider bytes safe while
workers finish, but their results are `InvalidWorld`/cancelled and cannot apply to
the replacement. `CommitDeferredLifecycleChanges` makes prepared Scene/cell
topology visible before the following owner-thread `NavIntentCommit`; workers never
publish into Scene components.

## Runtime UI Scope Boundary

[ADR-073](../../adr/073-runtime-ui-ownership-scope-and-update-order.md) makes
`RuntimeUiService` an application/game-runtime service rather than a SceneRuntime
subsystem. A scene may declare scene-scoped UI documents and stable scene/object/
component bindings, but the resulting UI elements are not ECS entities and the UI
tree does not live in component pools.

Scene UI preparation may accompany a scene candidate. Activation waits for the
exact `SceneRuntimeId` generation and publishes before that scene's first eligible
Runtime UI VariableUpdate/extraction. Bindings and world anchors are immutable
generation-tagged snapshots; UI never retains component-pool pointers or performs
world queries during layout/rendering.

[ADR-079](../../adr/079-runtime-ui-binding-provider-schema-identity-and-lifetime.md)
requires each scene binding provider instance to name the exact `SceneRuntimeId`
generation. It activates with the scene/UI barrier, publishes immutable typed
snapshots, and enters revocation before scene storage teardown. Unload closes new
reads/writes, cancels pending commands and drains old UI/snapshot/callback leases;
late provider work cannot publish into a replacement scene generation.

Scene unload closes its UI scope and input admission, cancels/joins pending UI
work, publishes removal for attached views, waits for UI/render/resource leases,
then releases scene UI state. Game-instance and persistent player UI survive scene
replacement; viewport replacement does not transfer or destroy foreign semantic
ownership. Late completions and stale references fail by generation.

## Runtime Identity

```cpp
struct EntityId {
    uint32_t index;
    uint32_t generation;
};
```

Runtime entity IDs are valid only within their owning `SceneRuntimeId`.
Cross-scene references include both identities or use stable logical scene
object IDs resolved during instantiation.

Serialization uses stable IDs:

```text
scene_id
object_id
component_id where required
asset_id
```

Generation counters prevent stale entity references from aliasing newly created
entities.

## Registry Ownership

The scene runtime owns:

- entity allocation and destruction
- component pools
- structural command buffer
- registered systems and execution schedule
- scene-local event queues
- runtime reference resolution

Component pools own component values. A component must not delete a resource
owned by physics, renderer, assets, or another service. Such relationships use
typed handles or explicit leases.

## Component Contract

Components are typed state carriers. They:

- have clear copy/move behavior
- avoid hidden thread synchronization
- do not invoke GUI or transport services
- do not own system scheduling
- declare authoring-schema and runtime persistence participation metadata
- use stable asset and entity references

Components do not self-serialize arbitrary memory for runtime saves. Under
[ADR-114](../../adr/114-canonical-runtime-world-persistence-boundary.md), exactly one
subsystem-owned canonical adapter owns each durable semantic field. Reflection and
component storage support authoring/runtime access but do not grant persistence
authority.

Polymorphic gameplay behavior is owned through explicit behavior components
registered by the gameplay module boundary, not hidden in arbitrary component
constructors or destructors. A behavior component stores stable behavior type ID
and serialized fields; runtime behavior instances are created during scene
activation and are driven by declared scene phases.

## Structural Changes

The SCN-001 baseline records entity creation and destruction in an owner-thread command
buffer:

```cpp
class SceneCommandBuffer {
public:
    DeferredEntity Create(RuntimeEntityCreateInfo initialState);
    void Destroy(EntityRef entity);
};
```

The runtime applies the full batch transactionally at
`CommitDeferredLifecycleChanges`. A create token resolves to an `EntityRef`
only through a successful `StructuralCommitResult`. References to another
deferred entity in the same batch are not supported in the baseline.

Component add/remove, reparent, and direct system-owned component writes require
the later ECS access/scheduling contract. They are not silently emulated by the
baseline storage API.

An explicit replica host can bind the Scene service to its Runtime scheduler
before that Scene starts, including during travel on the scheduler's owner
lane. It can then commit an admitted local transform batch
synchronously with the live `CommitDeferredLifecycleChanges` evidence and
exact active Scene revision. The complete batch passes through the same Scene
candidate validation, final cancellation check, and atomic publication as
queued structural work. The capability carries neither mutable Scene storage
nor permission to create, destroy, or reparent entities. Existing Scene service
callers keep the queued contract. Rebuild native Scene consumers for the
additive scheduler binding.

## System Contract

```cpp
struct SystemDescriptor {
    SystemId id;
    SystemPhase phase;
    ComponentAccessSet reads;
    ComponentAccessSet writes;
    std::vector<SystemId> after;
    std::vector<SystemId> before;
};
```

Phases include:

- `PrePhysics`
- `Physics`
- `PostPhysics`
- `Gameplay`
- `Presentation`
- `RenderExtraction`

The scheduler validates cycles, duplicate ownership, and incompatible parallel
access. A stable order is produced for equal dependencies.

Initial implementations may execute systems serially. The access contract still
exists so future parallelism does not require redesigning system ownership.

Within a fixed tick,
[ADR-061](../../adr/061-animation-ownership-update-order-and-clock.md) requires
gameplay parameter commit before animation pre-physics evaluation, root-motion
request admission before Character platform/query movement, Physics next,
Character support/transform finalization without a second move, and typed
post-Physics pose override/finalization before tick publication. ADR-089 owns the
Character-specific details. These are dependencies within the existing phase graph,
not new `RuntimePhase` values.

## Runtime Save And Restore Integration

[Runtime persistence](./save-game-and-persistence.md) is coordinated by an
application/session-owned service, not a service retaining a replaceable scene
reference. Capture hands workers an owned immutable, revision-consistent snapshot;
live ECS pools are not held frozen after the lifecycle safe point. ADR-114 assigns the
core Scene adapter only persistent entity existence, authored/spawn identity,
tombstones, hierarchy/reference remaps and explicitly owned core fields. Gameplay,
Physics/Character and Persistent World adapters retain their own canonical semantics;
Scene never reflects over their component memory.

Slot restore resolves a compatible cooked authoring base, composes stable-ID keyed
overrides/spawns/tombstones and prepares a private bundle of Scene, gameplay, slot
player and persistent world state through the existing QueuePreparation admission
seam. It never edits SceneDocument or cooked assets. CommitDeferredLifecycleChanges
publishes all prepared roots without fallible work or intermediate observers. Its
scene candidate cannot auto-activate while the composite bundle gate is pending;
account settings/achievements remain outside that transaction. This composite commit
is an implementation requirement beyond SCN-001, not a second public activation path.
Old scene/participant resources retire asynchronously with their leases preserved.

[ADR-092](../../adr/092-character-controller-determinism-and-state-composition.md)
requires the Character provider snapshot to share the exact committed tick, scene/
structural revision, origin, determinism fingerprint and paired Physics checkpoint.
Restore resolves all stable support/controller bindings inside the detached aggregate
candidate; a standalone, partial or mixed-generation Character restore cannot enter
the publication gate.

## Runtime Scene Definition

The definition contains:

- schema version and scene identity
- entity definitions and stable object IDs
- typed component payloads
- asset dependencies
- primitive descriptors for built-in procedural meshes and shapes
- scene references
- required engine capabilities
- initial settings and spawn data

Conversion resolves authoring defaults, primitive descriptors, and imported
asset references. It emits diagnostics. Instantiation does not accept arbitrary
string property bags for built-in component behavior.

Prefab references placed in the authoring document are expanded before the
runtime scene is built. Runtime modules see only the expanded objects, never raw
prefab paths or mutable Prefab state. Conversion is a pure bounded transformation
over immutable scene-document and resolver snapshots. It stages every authored and
expanded entity in one detached builder and publishes only after all required
placements resolve; missing, corrupt, cyclic, conflicting, stale or over-budget
content rejects the complete candidate and leaves the active definition unchanged.
The editor may retain a repairable broken-instance projection keyed by the authored
`ScenePrefabInstance`, but that projection is not runtime-valid. See [Prefab
Architecture](./prefab-architecture.md).

The current backend-neutral `RuntimeSceneDefinition` accepts the typed runtime component
set and behavior data only. Expansion still preserves opaque prefab payloads in the
authoring candidate, but conversion rejects a required instance containing a payload with
no registered runtime projection; it must remain repairable in the editor rather than be
silently dropped from the runtime definition.

[ADR-096](../../adr/096-prefab-external-reference-and-binding-slot-contract.md)
requires prefab-local references to resolve inside the complete expanded candidate
and forbids prefab source from retaining scene IDs, `EntityRef`, pointers, paths or
name queries to external scene objects. Static prefab instance bindings live in the
containing `SceneDocument`, keyed by stable typed slot ID and stable scene target.
Conversion resolves required/optional bindings against one immutable document
snapshot before publishing `RuntimeSceneDefinition`.

Runtime binding tables contain scene-qualified generation-checked references and
do not own target lifetime. A missing required, duplicate, stale or incompatible
binding rejects activation; omitted optional bindings become typed `Unbound`.
Target destruction after activation makes access unavailable without retargeting a
reused entity slot. Scene reload rebuilds the table as part of its detached
candidate and never carries raw addresses from the previous runtime generation.

## Load State Machine

```text
Unloaded
  -> Preparing
  -> Activating
  -> Active
  -> Unloading
  -> Unloaded

Active -> PreparingReload -> ActivatingReload -> Active
```

Preparation may validate, load assets, and build CPU-side state on workers.
Activation occurs on the runtime owner thread and either commits a complete
scene or leaves the previous state active.

## Transactional Activation

Loading a replacement scene builds a candidate runtime. It becomes active only
after:

- definition validation succeeds
- required assets and capabilities are available
- any requested Physics determinism tier/fingerprint/evidence is qualified under
  [ADR-088](../../adr/088-physics-determinism-capability-and-support-tiers.md)
- systems initialize successfully
- physics and render bindings are ready
- startup hooks succeed

Failure destroys the candidate and preserves the previous active scene where
the operation contract allows it.

## Reload

Reload strategy is explicit per state category:

| State | Default behavior |
|---|---|
| Definition-owned component data | Replace from new definition |
| Runtime transient state | Recreate |
| Explicitly preservable state | Transfer through typed policy |
| Asset handles | Re-resolve or retain valid lease |
| Physics state | Rebuild unless preservation contract exists |

Reload does not copy arbitrary component memory by type name. Preservation uses
typed adapters and stable object IDs. Development hot-reload/restart preservation is
not automatically a durable ADR-114 participant or save-schema promise.

## Scene References

Scene references are logical and cycle-validated. The runtime defines whether a
reference is:

- embedded
- streamed
- activated as a subscene
- used only as a spawn/template source

Reference loading participates in the parent task group and cancellation tree.
An unloaded parent cannot receive a late child activation.

Embedded child instances enter the normal Scene structural transaction from
a prepared child definition and verified dependency leases. The exact live
parent, authored occurrence, child definition, source publication and
cancellation guard that transaction. A replacement must present the
current published child operation and source revision. Only one resident embedded occurrence
of a child definition can occupy a parent; the same definition can be
embedded by another parent. Cancelling an operation resolves its receipt
without affecting another attempt or a published child. Parent retirement
removes the complete child attachment with the parent runtime.

Streamed child instances use the same tracked Scene transaction for a cooked
cell baseline. The host supplies the current streaming fence, verified artifact
leases and required-provider authority. The attachment records the authored
occurrence separately from the partition, cell and mounted epoch. Replacement
or eviction requires the exact published occurrence and current streaming
authority. Parent cancellation ends pending publication; replacing or retiring
the parent discards all its attached children. Streamed admission neither
selects residency nor mounts a partition.

Cold startup can admit one verified Streamed baseline for the Scene service's
exact next runtime. The service applies the ordinary baseline topology and
resource checks to the private root before preparing activation participants.
This route admits assetless Core ECS with optional camera, light and procedural
mesh data. Structural callbacks for a live Scene remain on the live path.
The host supplies a current streaming reservation, the complete catalog
fence and cancellation. The final root publication gate rechecks that evidence
after activation participants validate. Observers receive a tracked aggregate
receipt. Only a published receipt authorizes the host to expose Active cell
residency. Prepare failure, cancellation or stale admission releases the private
root and its cell together. Save restore continues to use its own private
candidate authority.

The mounted World startup owner loads the selected committed cell through its
planner and holds the scheduler's activation reservation while the private root
receipt is pending. Reconciliation checks the published runtime, structural
revision and exact cell occurrence before completing scheduler activation and
exposing the cell's canonical anchors. Rejection retires the same reservation.
Closing the mount cancels its pending Scene predicate before releasing the
planner, scheduler or residency ledger.

Activated instances use a separate, one-use RuntimeSceneService and entity
domain. The canonical parent reserves the child's runtime identity from its
monotonic cursor and supplies the existing asset authorities. An explicitly
composed host supplies the immutable child definition, its current publication
check, and any independent subsystem adapters. One pending operation advances
at the parent's normal lifecycle safe point. Replacement publishes the validated
new child before retiring the old one. Parent cancellation closes discovery of
the child immediately and retires it at the safe point. Parent replacement,
unload and shutdown cancel pending children and shut down resident children
before the retiring parent's subsystem owners. This boundary currently admits
direct children only. Authoring, nested dependency loading, and aggregation
into a parent's renderer or subsystem simulation require explicit host
composition.

Scene source schema 7 stores a nonempty `hierarchyOverrides` list on each
edited prefab placement. It can coexist with direct Activated child scenes.
The writer keeps the earliest applicable schema when no placement has child
edits. Readers reject hierarchy edits in earlier schemas.

Each row names one non-root local child and an unsigned 64-bit sibling order
key. An addition stores its parent, display name and local transform. A move
stores the old and new parent. A removal stores the old parent. The writer
orders rows by child identity. Expansion orders siblings by order key and
then local identity. An unedited sibling uses its local identity as its key.
The containing placement supplies the instance and asset identities.

Expansion applies these edits to a detached copy of the outer hierarchy
before resolving value and component overrides. Nested placement identities
remain reserved. If a parent changes, a target disappears or an added identity
collides, the scene retains the authored rows and reports the failed placement.
No incomplete hierarchy enters the shared source cache or the runtime scene.
An empty replacement clears the placement's hierarchy edits. Reverting all
overrides restores both topology and values in a single history operation.

Scene source schema 6 represents a direct Activated occurrence as
`childScenes` with a nonzero `instanceId`, stable `sourceAsset`, and explicit
`"mode": "activated"`. Each parent document has unique occurrence IDs. Two
occurrences may select the same asset. Documents without children or hierarchy overrides retain their
existing encoding. The opt-in child-aware decoder preserves the whole list
and rejects other modes. Canonical cook resolves each child from the same
pinned Scene asset inventory and prepares leaf output before its callers.
The current direct-child contract rejects missing assets, wrong types,
self references, nested references and cycles before cook publication.
Each cooked v6 occurrence stores its exact stable child definition, revision
and full payload digest in canonical occurrence order. Child input commitments
enter the parent's cook key and output dependency inventory. Legacy cooked
formats retain their existing bytes. The installed and release catalogs
require the exact child leaf bytes in the captured generation.

The Editor preserves authoring references in the document, external reload,
save and autosave recovery. The old source reader still rejects child-bearing
documents. The workspace previews the parent entities. Installed Editor Play
matches the workspace source path and canonical authored digest against the
exact committed Scene generation. Its initial Activated route admits assetless
Core ECS leaf Scenes. The parent owns their independent runtime IDs and
prepares their private worlds before any parent publication callbacks. The
parent and child set become visible in the same aggregate transfer.
Stale content, cancellation and unsupported child adapters preserve the
previous aggregate. Save and Restore require independent child capture and are
unavailable for this Play scope.

## Editor Interaction

The editor session owns `SceneDocument`, history, selection, and dirty state.
Document commands produce a new document revision. Runtime preview or play
sessions consume converted definitions.

Runtime notifications may update editor presentation through the explicit
engine-to-editor bridge. They do not mutate the authoring document unless an
editor command explicitly applies a change.

In the SCN-001 baseline each committed editor document revision is converted to a new
definition and fully reactivated. Gizmo drag state is an editor-owned render
overlay; cancel removes the overlay and commit first updates the document. The
new transform becomes authoritative only when the replacement scene reaches the
lifecycle commit boundary, so the viewport observes it on the following frame.

Render extraction and picking finish against the old active scene before a
replacement commit. Picking results carry their source `SceneRuntimeId` and are
discarded when that ID no longer matches the active runtime. Editor selection is
owned as logical `SceneObjectId`: it resolves to the replacement scene when the
object remains and is cleared when the authored object was deleted. Editor state
does not retain an old runtime's `EntityRef`.

## Replication Ownership Boundary

[ADR-099](../../adr/099-replication-ownership-authority-and-compatibility.md)
keeps canonical component/gameplay values and mutation safe points in Scene and
their declaring systems. `NetworkRuntime` may invoke a registered capture adapter
with a validated read-only owner-thread view at the network capture safe point; it
never scans component memory or infers wire fields from ECS layout.

[ADR-175](../../adr/175-replication-dirty-state-capture-and-copy-strategy.md)
requires that safe point to follow the complete simulation and structural commit.
NetworkRuntime copies each admitted declared state once into a private bounded candidate
and publishes it only after complete validation. Dirty notifications are lossy,
idempotent scheduling hints; they carry no values and cannot replace canonical owner
state, revision reconciliation or comparison with the prior immutable snapshot.

Received replication is a bounded typed apply command carrying scene/entity,
authority, object and schema generations. Scene revalidates them at the owner safe
point and invokes the declaring owner's apply adapter. The adapter commits one
valid mutation or fails without partial visibility; NetworkRuntime cannot write a
component pool directly. Scene reload/destruction changes generation/authority
epoch so late records cannot target reused entity slots.

Standalone, authority-server, autonomous-client and simulated-client roles are
explicit host/world capabilities. Entity locality, possession, input device and
same-process listen-server composition never grant Scene write authority.

## Data Bus Relationship

System-to-system behavior inside one deterministic tick uses direct scheduling,
typed queues, or declared runtime services. It does not depend on unordered
process event delivery.

After committed lifecycle changes, the runtime may publish:

- `SceneLoadedEvent`
- `SceneReloadedEvent`
- `SceneUnloadedEvent`
- `SceneRuntimeFailedEvent`

Payloads remain bounded and identify the authoritative runtime state to query.

## Serialization

Authoring serialization, cooked runtime scene serialization, and in-memory ECS
layout are separate formats.

Persisted authored scenes and cooked runtime scenes will each own an independent
semantic format version `{ major, minor, patch }`. Major changes are
incompatible, minor changes require an explicit compatible-reader or migration
rule, and patch changes do not alter the serialized shape. The in-memory
`RuntimeSceneDefinition` is deliberately not assigned that version; conversion
produces the current typed contract after the owning serialized format has been
validated or migrated.

Runtime binary formats are:

- versioned
- bounds checked
- endian and alignment explicit
- validated before allocation
- independent from C++ object memory layout

## Testing

Required tests cover:

- stale entity generation rejection
- component ownership and destruction
- deferred structural changes during iteration
- deterministic system order and cycle rejection
- document-to-runtime conversion diagnostics
- transactional load and failed activation rollback
- reload preservation policies
- nested reference cancellation and cycle detection
- scene unload with jobs, physics, and render leases
- binary format corruption and version behavior
- destruction binding conversion and aggregate semantic/entity/render/Physics chunk
  publication with no runtime geometry fallback
- destruction transition-ticket isolation, pre-commit rollback, post-commit compensating
  transactions and dormancy cleanup with no partial query visibility

## Related Documents

- [Runtime Lifecycle](./runtime-lifecycle.md)
- [Built-In Scene Primitives](./built-in-scene-primitives.md)
- [Project Model](../editor/project-model.md)
- [Asset Pipeline](./asset-pipeline.md)
- [Prefab Architecture](./prefab-architecture.md)
- [Physics Architecture](./physics-architecture.md)
- [Rendering Architecture](./rendering-architecture.md)
- [Editor Document Model](../editor/editor-document-model.md)
- [Save Game And Persistence](./save-game-and-persistence.md)
- [Destruction And Fracture](./destruction-and-fracture-architecture.md)
- [ADR-114](../../adr/114-canonical-runtime-world-persistence-boundary.md): canonical
  state classification, Scene base/override composition and adapter ownership.
