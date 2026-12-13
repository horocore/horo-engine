# Gameplay Runtime Integration

## Animation command and observation grant

Native gameplay builds can request the `Animation` SDK component through
`find_package(HoroEngineGameplay CONFIG REQUIRED COMPONENTS Animation)` and
link `HoroEngine::GameplayAnimationApi`. The interface exposes portable Graph
command and observation values through `GameplayAnimationContext`. Existing
runtime includes continue to provide the same Graph types. The SDK component
exports no Scene integration or Graph runtime target.

The host factory accepts an explicit module principal and Scene incarnation
after host policy allows animation. The grant uses the caller's module
cancellation token and weakly references the Scene owner. Actor generations
fence commands and queries across reloads. Parameter, trigger and action
requests go through the existing Graph owner. Parameter, state, event, socket
and root motion observations copy committed values while Character retains
the authority to consume movement.

The headless authority composition supplies the configured Scene animation
owner when it starts a selected native gameplay module. The module loader
issues a grant using the actual project-service generation token before calling
`Start`. Reload and retirement cancel that token before module teardown.
Behavior callbacks in the registered module namespace receive the same grant
through `BehaviorContext::AnimationContext` during simulation-capable phases.
The native SDK boundary advances to 32 because the module context and behavior
backend layout changed.

Editor Play issues animation grants from the frozen project behavior registry
after the active Scene publishes. Each grant is keyed by the exact registered
behavior type. The behavior runtime revokes those grants before unloading a
generation and Editor Play creates fresh grants when it restores a replacement
registry. Headless Lua receives its grant from the selected script module's
authority Scene composition.

An admitted Lua behavior receives `ctx.animation` for its own entity during
simulation callbacks. A stored table or function from an earlier callback
returns `nil, "animation.callback.expired"`. An action handle can be stored
and used through a fresh callback's animation table. Lua can pass a positive
integer or decimal string for stable IDs, and receives stable IDs as decimal
strings. Lua booleans, integers and floating-point numbers map to the matching
Graph parameter types.

Use `set_parameter(id, value)`, `trigger(id)`, `queue_action(id, section, policy)`,
`action(handle)`, `cancel_action(handle, cut)` and `release_action(handle)` for
commands and action observations. Both `section` and `policy` are optional.
The action policy accepts `"queue"` (the default), `"if_idle"` or `"interrupt"`.
The Graph owner applies the action's authored interruption rules.
`snapshot()` reports playback state, pose availability and optional committed
root motion. `socket(id)` reads a 16-value model-space matrix in column-major
order. `parameters(count)` copies the complete parameter block and requires
the declared count. The
`state_events(capacity)` and `clip_events(capacity)` calls copy complete
occurrence blocks with a caller-supplied capacity. These reads use the latest
committed pose. A failed operation returns `nil` and a stable error code.
Copy buffers and Lua output count against the VM memory budget.

## Cooked prefab creation and retirement

The explicitly selected production `GameplayWorldComposition` may grant
`GameplayPrefabContext` independently from Physics. Its service-backed factory
binds the real `RuntimeSceneService`, immutable `PrefabTemplateProvider` and frozen
Gameplay registry. `BehaviorRuntime` queues callback mutations through that same
Scene service, and its structural participant runs creation/retirement hooks only
after aggregate publication. Native fixed callbacks receive retained revocable
clients with Scene-owned inherited creation lineage. No mutable Scene storage,
source parser or direct allocator is exposed. Explicit complete typed override
intent uses the shared runtime-safe baseline/delta core. Source-free typed
initialization, references, exact grant/lifetime requirements and HPFB v3
migration are defined in the [prefab capability guide](../../guides/gameplay-prefab-spawn-migration.md).

`HoroNetworkProductHost` owns this application composition in `apps/horo-engine/composition/network` and
links `HoroPrefabRuntime` explicitly to construct and retain the spawn service.
This host edge grants no Prefab dependency to Network runtime or Physics
integration. Module descriptors remain inert; the host supplies the provider,
Scene service and independent permission before activating gameplay.

## Behavior host factory bindings

`BehaviorRuntimeServiceBindings` is an inert Gameplay-owned host value containing
explicit Physics, Navigation, Character and Runtime UI holders. Both context-bearing
`BehaviorRuntime::Create` factories consume this value; they validate the exact Scene
and preserve independent runtime child derivation, error precedence and revocation.
The value selects no backend, discovers no service and grants no authority by itself.
`RuntimeSceneService` creation accepts the prefab scope as a separate argument because
only that owner supplies structural transaction authority. A bare `RuntimeScene`
factory cannot accept prefab scope. The three-argument bare-Scene convenience factory
continues to construct the explicit withheld Physics context.

This replaces positional service arguments in the host Runtime API, avoiding two
competing activation contracts. Header ownership remains `HoroGameplayRuntime`;
there is no reverse dependency on `GameModuleHost` service aggregates. Callers and
binary/source migration scope are recorded in the
[Runtime UI capability migration](../../guides/gameplay-runtime-ui-capability-migration.md#host-behavior-factory-migration).

## Purpose

This document defines how project-owned gameplay modules integrate with runtime systems: game-owned assets, input actions, scheduled systems, scene/play lifecycle, game-owned component persistence, and deferred runtime extension points.

### Physics execution context (PHY-006.5)

The application world owner binds the existing `PhysicsQueryEventCapability` through
`GameplayPhysicsContext`; this holder owns admission/revocation, not another query
or event interface. The holder borrows the explicit world only during creation and
retains no world/Scene pointer. Acquisition validates the exact module principal,
Scene runtime ID and activation generation. Permission is trusted resolved host
policy, not a module claim, namespace guess or global discovery result.

`GameRuntimeContext::physics` is injected before native module `Start`.
`BehaviorRuntime` injects that same binding into native/script behavior contexts.
Unavailable hosts inject an inert holder reporting `gameplay.physics.unavailable`;
denied modules receive no Physics client and report `gameplay.physics.permission_denied`.
Disabled selections fail before code activation. Retirement closes the shared
cancellation fence before behavior/module callbacks, then releases registry and
module/script state. World failure independently invalidates Physics admission
before the host shuts down gameplay or releases world storage. Retained clients
return revoked/stale errors and cannot bind a replacement generation.

The production headless consumer is `GameplayWorldComposition`, invoked by
`HeadlessNetworkServices` from `horo-engine --run-network-product`. Explicit native
artifact/revision or script/source-sidecar selection and permission are supplied by
the host-local invocation. Scene and Physics services share one generation-owned
candidate record, paired at factory construction; equal Scene IDs never share
storage or retarget old clients. The normal runtime host remains the scheduler.
No arbitrary authored-project loading or network trust admission is implied.

The editor retains its explicit Null Physics selection and core-only play clone.
It receives unavailable behavior/module contexts, not solver activation or fallback.
The application boundary is reusable by a future graphical world composition.

`GameplayApi` remains Physics-header/solver-free. `GameplayPhysicsIntegration` owns
the opt-in public context header and depends on the existing Physics target.
Runtime, ModuleHost and Lua use that target privately for injection/retirement;
this link does not select or construct a solver. The build-tree gameplay SDK
exports Physics only through its explicitly requested `Physics` component,
including the private static-link closure and staged target-owned headers.
Boundary 9 changes `GameRuntimeContext` and the behavior backend vtable: all native
modules must rebuild with the matching sdk9 fingerprint. See
[migration and consumer contract](../../guides/gameplay-physics-capability-migration.md).

### Runtime UI execution context (RUI-006.7)

The application owns `RuntimeUiService` and its canonical `UiSceneReconciliation`
registry. It explicitly issues a `RuntimeUiClient` for an exact module, Scene
activation generation, UI instance and canvas, with independent permissions and
an explicit bounded writable-provider inventory. `GameModuleHostOptions` carries
this binding in `GameModuleRuntimeServices`; the legacy Physics constructor only
forwards to those same options. No module descriptor registers a service or selects
an input/renderer backend.

`GameplayRuntime`, `GameplayModuleHost` and `GameplayLua` privately depend on
`RuntimeUi` to derive and revoke their own scopes and translate closed typed
values. `GameplayApi` only forward-declares the client. Runtime UI has no reverse
Gameplay dependency. Native `GameRuntimeContext::runtimeUi` and behavior access
refer to the same host-issued authority; the host retains a separate authoritative
child even if module code resets its exposed shared holder. Retirement revokes
before callbacks and releases holders before image unload. Public derivation inherits immutable parent
cancellation and accepts no caller token or callback; only the application issues
the root cancellation fence. Provider callbacks,
renderer/input handles, mutable Scene pointers and VM pointers never become
retained client state. Queued commands recheck revocation before canonical owner
publication or consumer dispatch.

The optional build-tree SDK `RuntimeUi` component exports the existing canonical
Runtime UI target and its static-link dependencies, including text shaping and
Unicode support. This larger opt-in closure follows the existing target boundary;
it selects no renderer or input backend. The default Gameplay SDK remains narrow.
Standalone boundary13 changes native context layout and the behavior backend
vtable, requiring all native modules and fingerprints to rebuild together. It is
independent of other unpublished capability layouts; combining layouts requires
a new boundary15 or later, rather than selecting the largest prior number. The
[capability migration guide](../../guides/gameplay-runtime-ui-capability-migration.md) records callers, Lua transport and rollback.

## Game-Owned Asset Types

Game modules may register asset types for source assets owned by the project:

```cpp
struct GameAssetTypeDescriptor {
    GameAssetTypeId typeId;
    uint32_t schemaVersion;
    std::vector<std::string> sourceExtensions;
    std::vector<AssetCookTargetId> cookTargets;
    GameAssetEditorRepresentation editor;
};

struct GameAssetHandlerBinding {
    void* userData;
    ImportCallback importAsset;
    SerializeCallback serializeAsset;
    CookCallback cookAsset;
};
```

The gameplay boundary validates and freezes these exact-generation callbacks
without adding a dependency from the engine asset core to project code. Authored
bytes use the host-owned `SerializedGameAsset` envelope described by
[Gameplay Module Boundary](./gameplay-module-boundary.md). Import and serialization
must return the registered type and current schema. Cook accepts only a current
envelope and declared target. Game importers and cookers are deterministic
functions over their bounded inputs and do not mutate scenes or editor state.

Editor asset browsers use the descriptor's authoring metadata to show
game-owned asset types, icons, validation diagnostics, and typed fields.
When code is missing or schema-skewed, the generic editor projection is read-only
and retains the opaque bytes, stable type identity, schema version, and payload
size. Missing-code presentation is a semantic fallback resolved by the editor
host through `workspace.game_asset.category.missing`; no gameplay-facing model
contains hard-coded host copy. Inspection descriptors and editor field lists are
owned snapshots that remain valid after registry replacement or project close.
The projection does not synthesize a replacement payload or silently select
another handler.
Runtime code accesses loaded assets through `AssetAccess` handles or leases, not
raw file paths. Asset loads may be asynchronous through the asset system's task
contract; gameplay jobs request work through approved asset APIs instead of
spawning ad hoc import or load threads.

Hot reload of game-owned assets follows the Asset Pipeline contract. Stable
logical asset IDs survive recook and reload. Runtime asset handles either retain
a valid lease to the old asset until a synchronization point or re-resolve to the
new revision through a typed invalidation event. A module unload invalidates
runtime loaders and callbacks owned by that module before the dynamic library is
unloaded.

## Input Actions

Game modules register semantic input actions and default bindings through
`InputActionRegistry`. Bindings are data, not hardcoded polling:

```cpp
struct ActionDescriptor {
    ActionId id;
    ActionValueType valueType;
    InputContextId context;
    std::span<const InputBinding> defaultBindings;
    InputConsumptionPolicy consumption;
};
```

The input system resolves device bindings, context priority, conflict
diagnostics, and rebinding UI from descriptors. Duplicate action IDs fail
registration. Binding conflicts are reported through the input configuration
validator; the gameplay module does not resolve conflicts by observing raw
device state.

Behaviors consume input from an immutable, tick-assigned gameplay input view in
`BehaviorContext`. Fixed-step behavior sees the input frame assigned to that
simulation tick. Presentation update may read presentation-safe held values for
camera or visual response, but edge-triggered gameplay actions are consumed only
through fixed-step policy. Behavior code does not read live platform input or GUI
input directly.

`InputConsumptionPolicy` declares how transitions behave when one input frame
maps to several simulation ticks or when gameplay contexts overlap:

- `PerAssignedTick`: a transition is visible only to the fixed tick it was
  assigned to
- `BufferedUntilConsumed`: a transition remains available until one eligible
  consumer consumes it or a declared timeout expires
- `HeldOnly`: only current held value is exposed; no edge transition is emitted
- `BroadcastReadOnly`: multiple consumers may read the value but none consumes it

Context priority is resolved before gameplay receives an input frame. GUI,
editor tool, modal, and gameplay contexts do not race for the same raw device
transition. If two gameplay consumers observe the same action, behavior depends
on the action's policy and declared gameplay routing; it is not determined by
callback order.

## Gameplay Systems

Game systems follow [Scene Runtime](../runtime/scene-runtime.md):

- declare phase and component access
- use fixed update for deterministic simulation
- use presentation phases for interpolation and visual state
- buffer structural ECS changes
- do not depend on data-bus event ordering inside one tick

Systems may publish committed low-frequency lifecycle notifications through
approved process event types. Per-entity or per-contact tick traffic remains in
scene-owned buffers and direct runtime APIs.

System scheduling is descriptor-driven:

```cpp
struct GameplaySystemDescriptor {
    GameplaySystemId id;
    GameplaySystemPhase phase;
    GameplayThreadAffinity affinity;
    GameplayComponentAccessSet access;
    std::vector<GameplaySystemId> after;
    std::vector<GameplaySystemId> before;
    std::vector<GameplayServiceId> requiredServices;
    std::vector<GameplayCapabilityId> requiredCapabilities;
};
```

Runtime phases are shared with Scene Runtime:

- `PrePhysics`: deterministic fixed-step preparation before physics
- `Physics`: physics-owned fixed-step simulation
- `PostPhysics`: deterministic fixed-step reads of physics results
- `Gameplay`: deterministic fixed-step gameplay simulation
- `Presentation`: variable-rate interpolation and visual-only state
- `RenderExtraction`: variable-rate render snapshot extraction

Fixed-step phases must not depend on render frame rate. Presentation and
render-extraction phases must not mutate simulation-authoritative state.
`reads` and `writes` declare component access for validation, ordering, and
future parallel execution. Structural entity/component changes are buffered and
committed only at synchronization points owned by Scene Runtime.

## System Instance Ownership

System registration binds a descriptor to module-owned logic:

```cpp
struct GameplaySystemRegistration {
    GameplaySystemDescriptor descriptor;
    GameplaySystemFactoryBinding factory;
};
```

Runtime-created system instances are scene-generation scoped. The host owns the runtime
handle that schedules a system, but the module owns the code and any
module-allocated state behind that system. All module-owned system instances,
callbacks, queued continuations, and jobs are destroyed or invalidated before
`Stop()` returns and before the dynamic library is unloaded.

Every behavior and system runtime created from a native registry acquires an
exact-generation lease. The lease pins the module implementation, registries,
factory functions, and dynamic library even if the public loaded-module wrapper
is released. Native reload retirement is restart-required while any such external
runtime remains alive; normal play-session quiescence destroys its runtime before
asking the module to prepare for unload.

System callbacks are invalid after module stop. A scene cannot keep a callable,
vtable pointer, function pointer, or type-erased deleter that points into an
unloaded game module.

## Scene And Play Lifecycle

Runtime scene activation creates system and behavior instances after all
required descriptors, assets, and services are available. Scene unload calls
behavior disable/destroy hooks and destroys scene-scoped systems before releasing
component pools and module-owned scene resources. The host guarantees this order
for normal scene unload, play-session stop, failed reload unwind, and module
stop.

Scene transitions are requested through scene/runtime use cases exposed by
`SceneRuntimeAccess`, not by directly replacing host state. A behavior may
request a transition, spawn, or additive scene operation only through the
declared command or request API. The runtime decides when the request commits and
which active scene, if any, remains valid during failure.

Additive scenes are separate `SceneRuntime` instances with distinct
`SceneRuntimeId` values, registries, behavior instances, and scene-scoped
services. A registered gameplay system is scoped to one runtime scene generation.
Cross-scene references use stable logical IDs or explicit runtime reference
handles and must be resolved before use:

```cpp
struct RuntimeEntityRef {
    SceneRuntimeId scene;
    EntityId entity;
};

Result<EntityId> ResolveEntityRef(SceneRuntimeAccess&, RuntimeEntityRef);
```

Resolution is generation-checked and scene-aware. If the target scene unloaded,
the entity generation no longer matches, or the reference is outside the
caller's allowed scene set, resolution returns a typed error. Behavior code may
cache `RuntimeEntityRef`, but must not cache a resolved `EntityId` across scene
unload or scene replacement.

Play-in-editor creates a runtime scene from a converted snapshot of the
authoring document. Runtime behavior mutates only the play-session scene, not
the authoring `SceneDocument`. Stopping play runs behavior shutdown, destroys the
runtime scene, releases module-owned play-session resources, and leaves the
authoring document at its pre-play revision unless an explicit editor command
imports a runtime result. `OnDisable()` and `OnDestroy()` are guaranteed during
normal PIE stop and other controlled scene shutdown paths. Forced process
termination, crash, or OS kill provides no gameplay callback guarantee; the OS
reclaims process resources. Host-level emergency shutdown still invalidates
module callbacks and releases owned host resources where the platform permits,
but behavior authors must not rely on `OnDestroy()` for durable persistence.

Behavior callback exceptions are contained at the runtime boundary. A throwing
`OnCreate()` still schedules `OnDestroy()` before the factory instance is released;
a throwing `OnEnable()` schedules both `OnDisable()` and `OnDestroy()`. Each cleanup
callback is attempted independently, the factory destroy binding always runs, and
activation returns a typed factory failure when activation or cleanup throws.

The editor play-session controller uses the following explicit state machine:

```text
Idle -> Starting -> Playing <-> Paused -> Stopping -> Idle
                       |
                     Failed
```

Play focuses a persistent Game document tab and renders the first valid active
runtime camera. Pause stops fixed simulation while presentation remains active.
Step consumes exactly one fixed tick while paused. Stop completes behavior
disable/destroy and runtime-scene destruction before restoring the previous
authoring document tab. A missing camera, stale prepared preview, unavailable
behavior descriptor, or gameplay source diagnostic prevents activation and is
presented in the Game tab.

## Game-Owned Components

Each serializable game component has:

- stable type ID
- schema version
- typed authoring/runtime representation
- validation
- conversion or construction adapter
- deterministic serialization
- explicit upgrade support for persistent content formats

C++ type names, RTTI names, addresses, and compiler-specific layout are not
persistent identity.

Save-game serialization is not defined by this document. When a save system
persists game-owned component or service state, it must use stable component
IDs, schema versions, and explicit upgrade paths rather than C++ layout
identity.

Game modules participate through the explicit `GameRegistrationContext::persistence`
registry and host-acquired generation-pinned adapters. That contract is separate from scene
authoring serialization. `BehaviorComponent.fields` are authoring/default data;
runtime behavior instance state is included in a save snapshot only if the
behavior or service declares a stable save payload and schema version. Save data
uses the same stable component/behavior IDs and upgrade rules as persistent
content, but it is not allowed to serialize raw C++ object memory, function
pointers, entity runtime addresses, or module allocator ownership.

Freeze resolves declared behavior/service owners without calling their sources.
Module-global and session records use the same inert canonical descriptor and
runtime-only source. Explicit host composition binds each accepted declaration
to `SaveParticipationClient`; archive work receives detached owned bytes and
restore joins the aggregate staged transaction. Missing adapters and mismatched
module/schema versions fail before live publication under the exact compatibility
policy described in the gameplay persistence migration guide.

## Replication Registration

Native gameplay modules contribute replication through the host-owned
`ReplicationRegistrationRegistry` in their open `GameRegistrationContext`.
Each contribution names an already registered component, generated behavior, or
gameplay service; carries one Network-owned schema and exact typed serializers;
and declares its owner-thread capture/apply phases plus component access. This is
an integration over the canonical component, behavior, and service registries,
not a second gameplay type registry.

Freeze resolves every owner and accessed component, rejects presentation/render
capture, non-owner affinity, foreign module schemas, duplicate schema ownership,
and incomplete serializer coverage, then publishes one immutable Network schema
and serializer generation. Consumers acquire a `GameplayReplicationLease`.
That lease pins the exact native module generation, its adapters, descriptor
snapshot, and code image; reload closes lease admission and becomes
restart-required while any prior replication lease remains alive.

Gameplay modules include only the backend-neutral replication declarations from
`Horo::Network`. They never depend on transport, socket, session backend, or host
headers. Behavior code does not infer network authority from local process state
or mutate replicated state outside declared simulation phases.

The optional host-owned `GameplayReplicationAdmissionPolicy` retains the complete
canonical `NetworkReplicationInventory`, finite bounds and a resolved server/client
operation. Unknown or invalid completeness and editor/cook operations cannot admit
runtime activation. `GameModuleHostOptions` applies this policy after registration
freeze and before project service factories or module Start. A rejected attempt
still returns its partial native owner and original diagnostic for ordered
retirement. The loader's assessment lease is temporary, so its Impl never pins
itself. Frozen empty registries are recognized only through their documented exact
Gameplay error; other acquisition failures propagate.

`GameplayWorldComposition` pins the actual accepted native/Lua descriptor and codec
generation through behavior shutdown. It releases that lease before native
retirement, allowing the normal owner-lane queue to drain. Lua declarations use
the same policy before behavior callbacks. The headless product supplies an owned
complete project inventory even when no module was selected; its actual world
request resolves server/client operation. Standalone and other intentionally
non-network host constructors retain absent-policy semantics. This additive host
C++ layout requires rebuilding consumers of `GameModuleHostOptions` and the
non-installed application composition headers; native SDK contexts and fingerprint
remain unchanged. Editor/cook integration is separate and remains required for
full canonical descriptor capability acceptance.

### Script descriptor generation

Lua behavior compilation translates the source `replication` table into the same
`GameplayReplicationRegistration` used by native modules, then calls its shared
`Register`/`Freeze` validation path. The JSON sidecar owns both the nonzero unsigned
`replicationSchemaId` and `replicationModuleId`, alongside `behaviorTypeId`. The
module must own that behavior namespace. Moving or renaming the source and sidecar
preserves every identity. An optional source `schema_id` is an assertion and must
match the sidecar. Source fields retain issued numeric IDs across rename/reorder;
removed IDs remain in `tombstones` and cannot be reused.
Behavior and replication declaration reads inspect raw table storage; authored
`__index` and `__len` metamethods do not supply metadata or execute during validation.
Existing behavior string-metadata coercion remains protected by the Lua compiler
budget; replication metadata keeps its strict scalar types.

For example, the sidecar adds `"replicationSchemaId": 42` and
`"replicationModuleId": "game.my_game"`, while the source declares:

```lua
replication = {
    major = 1, minor = 0, minimum_minor = 0, maximum_minor = 0,
    capture_phase = "gameplay", apply_phase = "pre_physics",
    fields = {
        { id = 7, value_type = 1, codec = 2, kind = "number",
          introduced_major = 1, introduced_minor = 0,
          condition = "owner_only", requirement = "required",
          maximum_bytes = 8, maximum_elements = 1 }
    },
    tombstones = {}
}
```

The initial generated adapter supports exact `boolean`, `integer`, `unsigned`,
and `number` scalar codecs. Each owner-issued value-type/codec pair has one exact
kind and bounds. Optional fields require a typed `default`, encoded and validated
through that codec. Conditions are `always`, `initial_only`, `owner_only`,
`skip_owner`, or `simulated_only`; write authority remains server-only. Unsupported
keywords, sparse arrays, missing identities, conflicting codec declarations,
and invalid bounds fail compilation rather than activating a partial descriptor.
The generated schedule uses owner-thread simulation safe points with no implicit
component access. Capture/apply implementations remain explicit owner adapters;
metadata does not automatically replicate Lua globals or behavior fields.

`ReplicationDeclaration` exposes generated typed metadata for explicit host
composition. `AcquireReplication` pins an immutable schema/codec generation without
retaining a Lua VM or script callable. Runtime consumers use numeric `FieldId` and
owned `ReplicationRuntimeValue` payloads, never field-name lookup or reflection.
Descriptor generation runs only during compilation. These additive accessors keep
existing non-replicated scripts and native registration callers unchanged; callers
using the old four-argument `Compile` continue to compile non-replicated programs.

Compatible reload validates both behavior and replication before replacing either.
Schema/owner changes, major-version changes, incompatible field evolution, existing
codec changes, or safe-point changes require restart. Compatible optional minor
additions use the Network replacement validator. Old leases retain their complete
previous generation. Compile, missing-source, missing-sidecar, or reload errors
include source context and preserve the current program, registry, and revision.
`ReloadFiles` provides that transaction directly; the editor's existing candidate
compile/replacement path enforces the same contract.

## Deferred Runtime Extension Points

Save-game, memory budgeting, and advanced platform integration are separate
runtime contracts, but gameplay module contracts must leave room for them.

Memory budget participation is required for production and console targets.
Development-only targets may run without enforced budgets, but allocations must
still be attributable when tracking is enabled. The concrete allocator and
budget API belongs to a future memory-system contract and must align with
[Ownership And Resource Lifetime](../foundation/ownership-and-resource-lifetime.md)
and [Observability Performance](../observability/observability-performance.md).
This document requires that module-owned long-lived allocations, asset caches,
behavior instances, services, and job scratch buffers are attributable to a
project/module category. A module may use a custom allocator only when it
reports budget ownership and obeys the binary-boundary allocation rules above.

## Related Documents

- [Gameplay Module Overview](./gameplay-module.md)
- [Gameplay Module Boundary](./gameplay-module-boundary.md)
- [Gameplay Behavior Authoring](./gameplay-behavior-authoring.md)
- [Scene Runtime](../runtime/scene-runtime.md)
- [Runtime Lifecycle](../runtime/runtime-lifecycle.md)
- [Asset Pipeline](../runtime/asset-pipeline.md)
- [Input Architecture](../runtime/input-architecture.md)
- [Horo Package System](../packages/package-system.md): library-provided services and game-owned asset types

## Character Execution Scope (SDK12)

The current standalone Character layout appends `GameRuntimeContext::character`
and `BehaviorContext::Backend::CharacterContext`. Explicit `GameModuleRuntimeServices`
and non-default `GameModuleHostOptions` compose anchors without executing a
registration callback. Loaded module, behavior runtime and script incarnation
receive separate descendant grants; unload/reload closes those grants before
callbacks and before queued command closure. Character and Physics retain all
world, controller and tick ownership. The earlier SDK9 Physics migration remains
historical context; this layout requires the exact SDK12 fingerprint.

See the [owning Character scope contract](../runtime/character-controller-architecture.md#gameplay-runtime-scope-and-revocation)
and [migration/affected callers](../../guides/gameplay-character-capability-migration.md).

## SDK21 AI and Runtime UI composition

The combined native boundary preserves merged SDK20 `GameRuntimeContext` fields
in Physics/Navigation/AI/Character order and appends Runtime UI. The inert AI
registration registry remains in `GameRegistrationContext`; host runtime services
preserve Physics/Character/Navigation/AI and append UI. SDK21 and its exact
fingerprint identify this new layout; SDK19 and SDK20 cannot be loaded as it.
AI task retirement and UI revocation both use authoritative host holders before
module callbacks or image unload. Neither exposed context assignment can replace
those holders. AI diagnostics retain immutable host-owned snapshots.

`BehaviorRuntimeServiceBindings` remains the host factory's inert four-service
value (Physics, Navigation, Character, UI), with SceneService-only prefab admission
separate. AI script capabilities remain in their existing explicit bridge rather
than creating an ambient service or expanding this binding value. Header ownership
and SDK optional component export sets retain their existing target owners.
