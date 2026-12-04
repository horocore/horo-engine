# Gameplay Module Boundary

## Purpose

This document defines the native gameplay module boundary: project-owned C++ module loading, binary ownership, registration, capability exposure, services, hot reload, and diagnostics.

## Project Module

The Editor project registry has its own build target under
`src/editor/gameplay/`. The registry supplies native and script registrations,
replication metadata and save bindings. Play owns session execution and save
manager controls.
The Play session and save retirement each have a target beside the registry.
Retirement tests can build with the Play host contract and registry without
bringing the session controller or the graphical Editor into their build.

```text
MyGame/
  source/gameplay/
    GameModule.cpp
  CMakeLists.txt
```

The project consumes the exported gameplay SDK package. Project scaffolding must
not compile the engine with `add_subdirectory()`:

```cmake
find_package(HoroEngineGameplay CONFIG REQUIRED)
horo_add_gameplay_module(HoroGameGameplay
    MODULE_ID game.my_game
    SOURCES ${HORO_GAMEPLAY_SOURCES}
    INPUTS ${PROJECT_OWNED_TRANSITIVE_INPUTS}
)
```

`HoroEngineGameplay` exports `HoroEngine::GameplayApi`, the annotation code
generator, module helper, and exact SDK/toolchain metadata. Consumer configure
rejects a mismatched compiler family/version, target OS/architecture, generator
platform/toolset, C++ standard, or ABI-affecting runtime contract. Module load
then validates the exact SDK fingerprint before any project factory executes.

The build input cache and test service read the same fingerprint through
`HoroEngine::GameplayBuildFingerprint`. This target contains only the identity
function. Existing SDK callers can still include `GameModule.h` and link
`HoroEngine::GameplayApi`. Native artifact validation continues to link the
descriptor and factory contracts.

`INPUTS` is the explicit dependency boundary for project-owned inputs outside
`source/`, `include/`, and `cmake/`. Every path is canonicalized inside the
project root; traversal and symlink escape are rejected. The helper writes the
resolved input manifest consumed by freshness checks.

## Binary Boundary

Native modules are created and destroyed through exported entry points, not by
letting the host `delete` an object allocated by the module:

```cpp
struct GameModuleDescriptor {
    GameModuleId moduleId;
    uint32_t sdkBoundaryVersion;
    BuildFingerprint buildFingerprint;
};

class IGameModule {
public:
    virtual ~IGameModule() = default;

    virtual Result<void> Register(GameRegistrationContext&) = 0;
    virtual Result<void> Start(GameRuntimeContext&) = 0;
    virtual void Stop(GameRuntimeContext&) = 0;
};

extern "C" HORO_GAME_EXPORT const GameModuleDescriptor* GetGameModuleDescriptor();
extern "C" HORO_GAME_EXPORT IGameModule* CreateGameModule();
extern "C" HORO_GAME_EXPORT void DestroyGameModule(IGameModule*) noexcept;
```

The C++ virtual interface crosses the module boundary only within one compatible
SDK/build generation. It is not a stable long-term plugin ABI. Native modules
must be rebuilt when the SDK boundary version, compiler family, standard
library, or incompatible build settings change.

The exported names are stable for one SDK generation. A module is loaded only
when its SDK boundary version and build fingerprint are compatible with the
host. The host reads `GetGameModuleDescriptor()` before creating the module
object; incompatible descriptors fail before gameplay code is started. The
pointer returned from `CreateGameModule()` is valid only until
`DestroyGameModule()` returns. The host must not retain module object
references, callbacks, function pointers, type-erased deleters, or service
objects after destruction.

Module-allocated memory is released by the module. Host-allocated memory is
released by the host. Registries copy descriptor data they need after
`Register()` returns and do not retain references, `std::string_view` values,
spans, callbacks, or containers that point into temporary module-owned storage
unless the descriptor explicitly declares a module-owned lifetime that is shorter
than module unload.

Hot reload follows the same boundary: the host stops the module, drains or
invalidates module-owned callbacks and jobs, destroys the module object through
`DestroyGameModule()`, unloads the dynamic library only after no module-owned
code can be called, and then creates a fresh module instance from the replacement
library.

Lifecycle order is:

```text
LoadLibrary
  -> GetGameModuleDescriptor
  -> GetGameplayDescriptorBundle
  -> validate manifest identity, complete registrations, diagnostics, and lifecycle callbacks
  -> CreateGameModule
  -> Register components, systems, services, game-owned asset types, and native replication bindings
  -> Register explicitly durable behavior-instance, module-global, service and session state
  -> freeze every registration transaction
  -> create project services in provider-first order
  -> Start
  -> request cancellation
  -> Stop
  -> stop and destroy project services in reverse order
  -> release game-owned asset processing bindings
  -> DestroyGameModule
  -> UnloadLibrary
```

If `Register()` fails, `Start()` is not called and the module object is
destroyed. If `Start()` fails, the host calls `Stop()` before destruction.
`Stop()` must be safe after partial startup, idempotent for module-owned
services, and must not throw.

The idiomatic startup pattern is staged acquisition with registered cleanup. A
module records each successfully acquired startup resource in a module-owned
startup scope before acquiring the next resource. Failed `Start()` unwinds only
the resources that were actually acquired, then `Stop()` observes an already
safe partially-started state. The concrete helper type for startup scopes is
defined by the SDK, but gameplay code should not implement cleanup by guessing
which line of `Start()` failed.

## Registration

Game registration may contribute:

- component descriptors and serialization adapters
- scene conversion adapters for game-owned component payloads
- gameplay systems and their phase/access descriptors
- game service descriptors and factories
- input actions and default bindings
- asset type handlers owned by the game
- project settings descriptors
- console or diagnostic commands approved for runtime use
- Network-owned replication schemas, typed serializers, and gameplay owner safe-point bindings

Registration does not mutate an active scene or start background work.
Duplicate IDs and incompatible descriptors fail module startup.

Registration receives only descriptor registries and diagnostics:

```cpp
struct GameRegistrationContext {
    GameModuleId moduleId;
    ComponentRegistry& components;
    SceneConversionRegistry& sceneConversion;
    SystemRegistry& systems;
    GameServiceRegistry& services;
    InputActionRegistry& inputActions;
    AssetTypeRegistry& assetTypes;
    ReplicationRegistrationRegistry& replication;
    PersistenceRegistrationRegistry& persistence;
    SettingsRegistry& settings;
    RuntimeCommandRegistry& commands;
    RuntimeDiagnostics& diagnostics;
};
```

`GameRegistrationContext` does not expose active scenes, jobs, assets, editor
state, renderer backends, or global service lookup. Descriptor registration is
declarative and is frozen before scene activation. Registries validate stable
IDs, schema versions, dependency references, and descriptor compatibility before
`Start()` is called.

The replication registry resolves its owner against these same component,
generated behavior, and service registrations during freeze. It does not create
a parallel component registry. Project modules see only Horo's replication
descriptor/serializer contracts; transport and backend headers remain outside
the gameplay SDK boundary.

`HoroGameplayTypeIdentity` owns the stable component and behavior type IDs,
their namespace validation, and `Horo/Gameplay/BehaviorInstanceId.h` for
attachment identity. Scene cell schema descriptors need only the type IDs.
`HoroGameplayAuthoringModel` owns `Horo/Gameplay/SerializedComponent.h`
for the opaque envelope and bounded payload validation, with the type ID
available through that include. Scene and Prefab data use the envelope to
retain authored bytes independently of provider registration.
`Horo/Gameplay/ComponentInspectionStatus.h`, owned by the authoring target,
provides the compatibility classification used by editor inspection.
Code that creates descriptors or registers them includes `Component.h` or
`ComponentRegistry.h` directly. Both headers continue to expose their existing
types. Callers that create provider snapshots for Prefab inspection include the
corresponding Asset or Gameplay registry header directly. The generated Gameplay
authoring header consumer and Scene source payload compile probe cover the
boundary. Existing payload formats, validation limits, and inspection results
are preserved.

Scene and Prefab code includes `Horo/Gameplay/BehaviorComponent.h` for
persistent attachments. Consumers of field values alone include
`Horo/Gameplay/BehaviorField.h`, and registration or Inspector code that
reads a complete schema includes `Horo/Gameplay/BehaviorDescriptor.h`.
`Horo/Gameplay/BehaviorTypes.h` continues to expose those types together.
`Horo/Gameplay/GameplayInputAction.h` exposes semantic tick input to hosts.
`Horo/Gameplay/Behavior.h` still exposes the same input and authoring types to
existing behavior implementations.

Game-owned IDs use the `game.<project_or_module>.*` namespace. Engine-owned IDs
use `engine.*`. Duplicate IDs across all loaded engine and game descriptors fail
registration; registration never selects one conflicting descriptor by load
order.

### Game-Owned Asset Types

`GameAssetTypeRegistry` is the project gameplay boundary for asset types whose
schema and processing behavior belong to the game. It is a host-owned
registration transaction and is frozen before `IGameModule::Start`. Project code
contributes a copied `GameAssetTypeDescriptor` plus exact-SDK-generation import,
serialization, and cook callbacks; the engine asset core does not link project
code or retain a native project object layout.

Every type uses a stable `game.<module>.<asset_type>` identity. A descriptor owns
one non-zero current schema version, bounded lowercase source extensions,
explicit canonical `AssetCookTargetId` values from the shared Foundation
contract, and rendering-neutral editor metadata. The editor
metadata contains a display name, category, icon role, and stable typed field
descriptors. It does not expose ImGui, editor services, renderer handles, or
localized host UI callbacks to gameplay code.

Authored data is stored in `SerializedGameAsset`:

```cpp
struct SerializedGameAsset {
    GameAssetTypeId typeId;
    uint32_t schemaVersion;
    GameAssetPayloadEncoding encoding;
    std::vector<std::byte> payload;
};
```

The envelope and bytes are host-owned and remain valid without the module. The
callbacks operate only through bounded borrowed inputs and return owned bytes:

- import accepts a descriptor-declared source extension and must return the
  registered type and current schema;
- serialization converts generic editor payload into the registered type's
  current persistent envelope;
- cook accepts only a current envelope and descriptor-declared target and returns
  bounded cooked bytes;
- callback exceptions, wrong type/schema output, oversized output, and unsupported
  extensions or targets become typed errors without replacing authored data.

When the descriptor is absent, `Inspect` reports `MissingDescriptor` without
invoking code or mutating bytes. `DescribeForEditor` returns a read-only generic
model containing the stable type ID, schema version, payload size, and missing-
type semantic fallback. The editor host resolves
`GameAssetEditorFallback::MissingDescriptor` through the
`workspace.game_asset.category.missing` localization key; gameplay code does not
own fallback copy. Inspection results and editor models own descriptor and field
snapshots, so they remain valid after registry replacement or project close.
When compatible code returns, the same envelope resolves to
the restored descriptor. Older or newer schemas remain read-only and retain
their exact bytes until an explicit migration contract is available. Import,
serialization, and cook fail with `gameplay.asset_handler_unavailable` while the
handler is missing; silent fallback cooking is forbidden.

The registry retains module-owned callback addresses only while the owning
`LoadedGameModule` and dynamic library are alive. The host destroys the asset
registry before destroying the module or unloading the library. Quiescing active
work before replacement is owned by the native reload transaction.

Manual `Register()` code is for native/static non-behavior descriptors that
cannot be discovered from project assets or annotated source. Object-attached
behaviors are never manually registered in project code. Native behaviors
declared with `HORO_BEHAVIOR`, script-authored behaviors, and visual graphs are
registered only by the build/script discovery pipeline after scanning their
project inputs.

Generated behavior descriptor registration still commits through the same
internal validation rules before `Start()` is called, but the public
`GameRegistrationContext` does not expose `BehaviorRegistry`. Discovery owns
finding behavior sources; the host owns accepting or rejecting the generated
behavior descriptors.

Generated behavior descriptors are delivered to the host as a build artifact,
not through project-authored registration code:

```cpp
struct GeneratedGameplayDescriptorBundle {
    uint32_t schemaVersion;
    uint32_t sdkBoundaryVersion;
    GameModuleId moduleId;
    BuildFingerprint buildFingerprint;
    DescriptorSetRevision descriptorRevision;
    std::span<const BehaviorDescriptorMetadata> behaviors;
    std::span<const BehaviorFactoryBinding> nativeFactoryBindings;
    std::span<const BehaviorFieldMigrationDescriptor> behaviorMigrations;
    std::span<const GeneratedDescriptorDiagnostic> diagnostics;
    GameModuleLifecycleCallbacks lifecycle;
};
```

The host accepts the bundle only when its module ID, fingerprint, descriptor
revision, schema, and SDK boundary match the validated artifact manifest and
module descriptor. It validates those fields, bounded counts, factory/type-ID
pairings, diagnostics, and lifecycle callbacks before invoking project code.
The bundle is a complete descriptor snapshot for that
fingerprint and descriptor revision; partial behavior bundles are not accepted.
Incremental builds may regenerate only changed files internally, but the
artifact handed to the host represents the full current generated behavior set.
The bundle is validated in the same registration transaction as native/static
descriptors. Duplicate IDs, schema conflicts, invalid schedule dependencies,
stale generated output, or descriptor diagnostics reject the bundle before
runtime scene activation.

The built-in annotation scanner treats malformed, duplicate, oversized, and
otherwise invalid annotations as build failures, so it never publishes a bundle
containing diagnostics. The diagnostics span remains part of the boundary for
other generators that can produce an inspectable complete snapshot alongside
non-fatal diagnostics; the host validates and rejects any populated span before
activation.

Generated behavior bundles are metadata snapshots plus module-owned factory
bindings. Metadata such as type IDs, fields, dependencies, phase access,
schedule nodes, and migrations is copied into host registries during validation.
Native factories are resolved from the loaded module through
`BehaviorFactoryBinding` records and are invalidated before `Stop()`,
`DestroyGameModule()`, or dynamic-library unload. The host must not keep factory
function pointers, deleters, spans, or string views into module memory after the
module lifetime ends.

When a new complete bundle omits a previously known behavior ID, the generated
descriptor is withdrawn at the next reload safe point. Scene data that still
references the removed ID is preserved as an unknown behavior payload and cannot
activate until a compatible descriptor returns or an explicit editor migration
updates the reference.

Examples of non-behavior descriptors live in
[Gameplay Runtime Integration](./gameplay-runtime-integration.md). This boundary
document only defines when registration happens, which capabilities it receives,
and which ownership rules it must obey.

Script-discovered behavior registration is generated from assets:

```text
assets/scripts/DoorController.horo_script
assets/scripts/DoorController.horo_script.meta
  -> ScriptBehaviorScanner
  -> generated BehaviorDescriptor {
         typeId = stable ID from sidecar
         authoring = fields/dependencies from script declaration
         factory/runner = scripting runtime binding
     }
  -> BehaviorRegistry
```

Annotated native behavior registration follows the same generated path:

```text
src/gameplay/DoorControllerBehavior.cpp
  -> NativeBehaviorScanner
  -> generated BehaviorDescriptorMetadata {
         typeId = stable ID from HORO_BEHAVIOR
         authoring = display fields/dependencies from HORO_BEHAVIOR
         phases = [ phase descriptors from HORO_BEHAVIOR ]
     }
  -> generated BehaviorFactoryBinding {
         typeId = stable ID from HORO_BEHAVIOR
         factory = MakeBehaviorFactory<DoorControllerBehavior>
     }
  -> BehaviorRegistry
```

## Capability Context

```cpp
struct GameRuntimeContext {
    SceneRuntimeAccess& scenes;
    AssetAccess& assets;
    JobSubmission& jobs;
    RuntimeConfiguration& configuration;
    RuntimeDiagnostics& diagnostics;
};
```

The context exposes narrow capabilities. It does not expose `Application`,
`EditorLayer`, renderer backend objects, global service lookup, or unrestricted
platform APIs.

Capability objects declare whether they are main-thread only, runtime-thread
only, or thread-safe. Game jobs must not capture non-thread-safe capabilities or
scene access objects unless the capability explicitly provides a thread-safe
snapshot or command queue. Background work returns results through declared job
continuations and synchronization points rather than mutating runtime scenes
directly.

Platform access is mediated through approved SDK wrappers. Gameplay modules do
not call unrestricted filesystem, thread, clock, locale, process, or platform
certification APIs directly. See
[Platform Abstraction](../foundation/platform-abstraction.md) for path,
directory, atomic file, and platform-service contracts.

### Cinematic Control Outcomes

[ADR-118](../../adr/118-animation-character-and-gameplay-authority-during-cinematics.md)
requires gameplay modules to submit ordinary typed animation-parameter, movement,
heading, stance and action commands even while a cinematic runs. The receiving owner
resolves each channel against the tick's immutable authority claims and returns
`AcceptedGameplay`, `AcceptedForOwnerBlend`, `SuppressedByCinematic`,
`StaleAuthority` or `AuthorityDenied` as appropriate.

Modules do not poll a global cinematic flag, write poses/transforms directly or queue
suppressed edge actions until a sequence stops. Unclaimed channels and unrelated
simulation continue when fixed ticks run. Whole-game pause attempts no Gameplay,
Animation, Character or Physics tick; collision-aware cinematic movement instead
uses scoped control transfer while simulation remains active.

### Cinematic Playback Capability

[ADR-122](../../adr/122-cinematic-trigger-sources-and-capability-policy.md)
forbids gameplay modules and scripts from discovering `CinematicRuntimeService` or
constructing players. A module that declares and receives
`cinematic.playback.start` gets a narrow `ICinematicPlaybackCapability` in its runtime
context. Requests are scoped to the caller principal, runtime session, world role,
allowed sequence/effect set and owner authority; knowing an asset ID is not a grant.

The same typed application admission serves native/script gameplay, cooked scene
autoplay and committed gameplay-event adapters in development and packaged profiles.
A client capability cannot acquire server-owned Character/gameplay/Physics/pause
authority. Module/script unload and grant revocation close admission and generation-
fence late preparation/start results. Denial returns a typed result and creates no
player, lease, event, Audio/VFX request or partial effect.

### VFX Gameplay Payload Capability

[ADR-123](../../adr/123-vfx-cpu-stage-order-determinism-and-gameplay-coupling.md)
keeps CPU particle storage and stage execution inside `VfxWorld`. Gameplay modules and
scripts can submit only declared schema/range-checked `GameplayInput` parameters before
the VFX tick cutoff and consume bounded `GameplayOutput` occurrences or effect-level
aggregate snapshots after VFX commit at their owner boundary. They never receive a
mutable SoA span, particle slot/index, stage callback or arbitrary force/collision
kernel hook.

Private/render channel access, wrong-stage writes, stale scene/emitter/schema identity,
nonfinite values and output-capacity failure return typed results with zero mutation.
GPU readback and Null/visual output cannot drive authoritative gameplay. A behavior
needing particle-derived gameplay declares a CPU-mandatory compiled unit and admits
its worst-case work/output capacity.

[ADR-128](../../adr/128-vfx-spawn-event-mapping-pooling-and-budget-enforcement.md)
places event-to-effect choice in an application-owned cooked
`GameplayVfxBindingTable`. Ordinary modules/scripts receive a capability scoped to
declared semantic event IDs or typed effect tags; they do not discover internal
emitters, inspect the binding table or gain spawn authority merely by knowing an asset
or tag ID. The application adapter resolves one immutable binding generation and
submits bounded requests carrying stable occurrence/layer identity.

The binding fixes payload schema, ownership/request class, finite fan-out, compatible
quality variants and overload policy. Load rejects duplicate semantic ownership,
unbounded mappings or required behavior paired with cosmetic delay/eviction. Queue,
pool and budget denials return typed correlated results; gameplay cannot block, grow a
pool or bypass the reserved required capacity.

## Services

A game module may create project- or runtime-scoped services through explicit
owned factories. Every service declares:

- owner scope
- dependencies
- thread affinity
- startup and shutdown
- scene replacement behavior
- observability category

Services cannot hide lifetime in static initialization.
Service descriptors and factories are registered during `Register()` through
`GameRegistrationContext::services`. The host creates project-scoped service
instances before module `Start()` and creates scene-scoped instances during
scene activation. Providers start before dependants, and shutdown first requests
the runtime generation's cancellation token before stopping dependants in reverse
order. Project-scoped
services outlive scene-scoped systems and behaviors that depend on them;
scene-scoped services are created before dependent scene instances and destroyed
after dependent behaviors, systems, and jobs are drained.

## Canonical Runtime Persistence

SDK boundary 8 introduced both `GameRegistrationContext::events` and
`GameRegistrationContext::persistence`; boundary-7 event-only and persistence-only
layouts require a rebuild and are rejected before activation. Registration
copies inert canonical metadata and exact-generation runtime sources; freeze
resolves behavior/service ownership before `Start` and invokes no state callback.
The host explicitly calls `LoadedGameModule::AcquirePersistence` and registers the
pinned adapter through `SaveParticipationClient`. Acquired adapters and restore
receipts prevent module retirement; reload closes new acquisition first.
Authoring fields and native reload snapshots do not register durable state.
See [migration guidance](../../guides/gameplay-persistence-migration.md) for the
required native-module rebuild and the SaveApi/GameplayRuntime header boundaries.

Gameplay modules contribute runtime-save state only through the subsystem-owned
`CanonicalStateParticipantDescriptor` and `ICanonicalStateAdapter` contract in
[ADR-114](../../adr/114-canonical-runtime-world-persistence-boundary.md). The
descriptor is inert metadata declaring stable participant/schema identity, scope,
required policy, dependencies, bounds and owned field/type IDs. Host composition
binds the adapter and rejects duplicate semantic ownership.

A component or service does not gain persistence authority from reflection, a
serialized authoring field or trivially-copyable layout. Its owning gameplay adapter
captures stable semantic values/references at the aggregate save safe point and
prepares detached restore state for one no-fail publication. Pointers, behavior/service
instances, callbacks, jobs, queues, native handles and module-local indices are never
durable payloads. Unknown or incompatible required adapters fail before live mutation.

One semantic field belongs to one participant. A gameplay service and ECS component
cannot both save authoritative copies. Account/profile values remain outside runtime
slots, and client modules cannot persist replicated server state as local authority.

## Native Hot Reload

Data, scene, shader, and asset hot reload follow their owning subsystem
contracts.

Native gameplay code reload, when enabled in development:

- occurs only at the owner-thread fixed-tick safe point
- captures bounded behavior-instance state by stable instance and type ID
- revokes the old generation's cancellation token before calling
  `IGameModule::PrepareReload`
- requires that callback to close callback/job admission, join owned work, and
  return a bounded module snapshot; the default is restart-required
- stops behaviors, services, and the module before destroying its registries and
  unloading its shadow library
- closes exact-generation runtime admission before checking retirement, then
  refuses retirement while any external behavior or system runtime still holds
  a lease; destroying the public module wrapper alone cannot unload code
  referenced by one of those runtimes, and no new runtime can join a closing
  generation
- loads and validates the replacement only after the old generation is gone
- calls `IGameModule::RestoreReload`, recreates behavior instances against the
  unchanged runtime scene, and restores compatible state

The project module build publishes `.horo/local/gameplay_module.json` only after
the complete dynamic library and generated descriptor bundle succeed. The
manifest contains the absolute local artifact path, module ID, exact host SDK
fingerprint, and descriptor revision. It is machine-local build evidence and is
never scene or source identity.

The editor loads each candidate from a unique shadow copy. It validates the
manifest, SDK fingerprint, exported module descriptor, and complete descriptor
revision before changing the active registry. Native and script descriptors are
then committed into one frozen registry transaction. A duplicate ID across the
two sources rejects the candidate rather than selecting by load order.

During Play, an artifact-manifest transition is recorded without loading a
candidate. At the next fixed-tick boundary, the editor executes one explicit
`Begin -> Retire -> TryActivate -> Commit` transaction. `Begin` takes cleanup
ownership of a preserved native artifact and clones the exact in-memory last-good
Lua program generation, including its watcher baseline. `Retire` captures behavior
and module state and proves old-generation quiescence before any code is unloaded.
Candidate activation never rereads mutable Lua source from disk. Candidate failure
uses `Rollback` to shadow-load the preserved native artifact and reinstall cloned
Lua programs, restoring module and behavior state against the unchanged runtime
scene. The rollback artifact is removed by transaction ownership after commit,
successful rollback, or any early exit. The authoring document is never part of
this transaction.

If any unload precondition cannot be proven, the cancellation token remains
revoked and the transaction enters `Degraded`. The generation is quarantined for
the remainder of the workspace session: source watching, registry refresh, further
reload attempts, and new Play admission are blocked with an explicit process-restart
diagnostic. This prevents overlap with an incompletely retired native generation.

Shipping builds do not load unsigned replacement gameplay code.

Hot-reload preservation is an implementation/session migration and does not
implicitly register a durable canonical participant, schema or compatibility promise.

### Host Wrapper Construction And Admission

Hosts that only exchange Gameplay capability bindings, query tests, or
persistence declarations can link `HoroEngine::GameplaySceneContracts` and
include `BehaviorRuntimeServiceBindings.h`, `GameplayQueryTests.h`, or
`GameplayPersistenceDeclaration.h` directly. `BehaviorRuntime.h` and
`GameModuleHost.h` continue to provide their existing types to callers.

`LoadedGameModule` construction requires a non-aggregate `ConstructionKey` whose
constructor is private to `GameModuleHost`, together with the host-private
validated state. This permits `std::make_unique` to allocate the complete rollback
wrapper before any factory runs while preserving host-only construction authority.
The constructor is publicly declared solely for that standard allocation helper;
callers continue to obtain candidates through the host's validated `Load` or
`LoadShadowCopy` paths. The owning public-header target remains
`HoroGameplayModuleHost`; existing load consumers need no migration. The dedicated
public-header consumer verifies that the key cannot be default-constructed or
aggregate-initialized by external callers.

Retirement and finalization retain non-const member signatures because read-only
module views do not carry lifecycle mutation authority. Their shared implementation
state does not make those operations observationally const.

Retirement requests and reload admission close both Physics and Navigation grants
before checking runtime leases. A busy generation remains retained for native
callback teardown, but previously retained navigation contexts cannot submit new
work or deliver stale pending results during that interval.

## Errors And Diagnostics

Game registration, startup, and scene construction return typed errors with
game-namespaced stable codes. Unhandled exceptions are caught at the module
boundary and converted to fatal module errors.

Gameplay errors use the shared `Result<T>` and `Error` model from
[Error And Diagnostics](../foundation/error-and-diagnostics.md). Branching uses
stable `ErrorCode` values, not developer-facing messages. Game-owned codes are
namespaced by project or module:

```text
game.<project>.module.incompatible_sdk
game.<project>.module.missing
game.<project>.registration.duplicate_component
game.<project>.registration.incompatible_system_access
game.<project>.component.unsupported_schema
game.<project>.component.unknown_descriptor
game.<project>.behavior.unknown_type
game.<project>.behavior.lifecycle_failed
game.<project>.scene.reference_unloaded
game.<project>.scene.reference_stale
game.<project>.dependency.missing
game.<project>.build.failed
game.<project>.script.compile_failed
game.<project>.script.reload_incompatible
game.<project>.visual_script.invalid_graph
game.<project>.startup.service_dependency_missing
game.<project>.hot_reload.unsafe_unload
```

Host adapters may map these codes to CLI exit status, MCP error responses, or
editor dialogs, but the gameplay module does not branch on localized text.
Diagnostics may include bounded metadata such as component type ID, system ID,
schema version, module ID, or phase. They must not include secrets, raw source
files, unbounded serialized component payloads, or environment dumps.

Log and metric categories use a project namespace:

```text
game.<project>.gameplay
game.<project>.ai
game.<project>.save
```

## Related Documents

- [Gameplay Module Overview](./gameplay-module.md)
- [Gameplay Behavior Authoring](./gameplay-behavior-authoring.md)
- [Gameplay Runtime Integration](./gameplay-runtime-integration.md)
- [Horo Package System](../packages/package-system.md): imported game library modules
- [Build System](../delivery/build-system.md)
- [Ownership And Resource Lifetime](../foundation/ownership-and-resource-lifetime.md)
- [ADR-114](../../adr/114-canonical-runtime-world-persistence-boundary.md): canonical
  runtime-state adapters and single semantic ownership.
- [ADR-118](../../adr/118-animation-character-and-gameplay-authority-during-cinematics.md):
  cinematic control claims, typed gameplay suppression and owner-preserving pose/
  movement integration.

## Owned load-attempt migration (PKG-001.12)

`GameModuleHost::Load` and `LoadShadowCopy` return one canonical
`GameModuleLoadCandidate`. An early error owns no initialized module; a returned
candidate owns its native module even if its diagnostic reports failed Register
or Start. Check the diagnostic before publishing and retain the owner until
`TryRetire` succeeds. The former error-only result could discard a busy failed
owner and run Stop/destroy/unload on the worker releasing its final callback.
This host C++ source migration changes no GameRuntimeContext or generated module
export layout, so it does not change the module SDK ABI epoch or fingerprint.

Scene hosts that need generated decision metadata before world preparation may
use the prepared image owner. It pins the exact validated image and metadata
without constructing the module, binding platform scopes or opening executable
decision admission. Activation consumes that owner after the paired Scene
scopes exist. It binds the same image, registers and starts once, and opens the
existing decision generation to factories only after successful startup.
Abandonment, cancellation and startup failure revoke that generation before
publication. Ordinary Load and LoadShadowCopy retain their portable one-call
entry points and share these implementation stages.

Package roles use their package retirement authority. Application/editor callers
instead inject an application-owned `GameModuleRetirementQueue`, reserving bounded
storage before factories. Every successful or failed owner transfers exactly once.
Drain/Close preserve typed causes and retain busy owners; foreign-thread calls
reject before mutable queue access. Reservations also have owner-lane lifetimes.
The last application owner must retain the drain handle until Close succeeds;
queue destruction while busy is an explicit fatal lifetime violation, following
`BackendServiceRegistry::QuarantineForRestart`, never normal cancellation.

Ordinary retirement revokes admission, Physics and Navigation and requests project-service
cancellation, waits for exact runtime leases, then calls Stop and destroys on the
owner lane. It does not invoke PrepareReload or require a valid state snapshot.
Impl retains project services, runtimeContext and the guarded Physics and Navigation contexts.
The Physics context owns a revocable generation capability rather than a raw world
pointer, so applications revoke it before retiring the world. No optional future
borrowed-context ownership channel is introduced.

GameplayBuildService now calls ValidateArtifact: the same native export,
fingerprint and generated-descriptor validation runs without factories or runtime
activation. Native application composition, editor discovery/rollback, cinematic
fixtures and the public SDK consumer explicitly handle owned candidate results.

Editor worker shutdown first withdraws screens, then shuts down shader work and
cancels/joins the existing JobSystem; it retries native Close after that join.
No new shutdown timeout or unbounded polling loop is introduced. The standalone
CLI composition exposes no external module/event lease borrowing: its synchronous
GameplayWorldComposition shutdown destroys its BehaviorRuntime owners before
closing the injected queue. A remaining generation lease at that final process
boundary violates the module ownership contract and takes the documented fatal
final-owner path explicitly. General headless application roots may retain their
injected queue after a typed busy Close and drain it when external callbacks finish.

## Navigation SDK Record Retirement

`GameplayNavigationContext` is bound by the module host to a private independent
code-image lease before native startup. A native SDK call can instantiate
shared-record or cancellation-state deleter code in that image. Logical module
retirement therefore revokes navigation admission and delivery before module
callbacks stop, while retained opaque records/handles pin the code required for
late destruction. The lease does not retain the module instance or reference the
context, so it cannot form an instance/context ownership cycle.

The host continues canonical publication and `DrainRetired` until the coordinator
is quiescent; a cancelled published result alone does not prove the worker
partition has retired. Only then may borrowed navigation services be destroyed.
Mapped native code may outlive logical retirement while revoked handles remain
retained. A host-created shadow artifact is removed by its code-image owner only
after the final library lease unloads, including partial startup failure and
Windows mapped-file behavior. No provider/Scene pointer or native library lease
is exposed to scripts.
