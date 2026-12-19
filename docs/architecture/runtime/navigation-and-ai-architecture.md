# Navigation And AI Architecture

## Purpose

This document defines grounded navigation (NavMesh), pathfinding, tactical environment queries, and AI subsystems
for Horo Engine. It covers navigation mesh generation, runtime pathfinding,
dynamic obstacle avoidance, AI perception, behavior integration, crowd
simulation, fixed-tick simulation phase ordering, network authority roles,
and project-configured simulation budget profiles.

## Target Ownership And Architecture Boundaries

`HoroEngine::AI` owns portable decision compilation and execution, task
lifecycle, blackboards, and query and perception contracts. Its engine
dependencies are `HoroEngine::Foundation` and `HoroEngine::AISceneModel`.
Scene activation, save, physics sight and navigation adapters link to the core
from separate integration targets. The `ai-core` build profile configures the
portable targets, their tests and their public-header consumers.

`HoroEngine::AISceneModel` exposes the inert Scene budgets through
`AITaskSchedulerSettings.h` and `QueryResultCacheLimits.h`. Editor Play
inspection and other settings readers can use those values with only the Scene
model. Existing scheduler and query schema headers still expose the same types.
Scheduler policy validation and query execution remain in the AI implementation
and its integration targets.

`HoroEngine::NavigationSceneModel` owns identities, errors, authored profiles,
areas, links and source geometry. Scene validation and Scene source use this
model independently of Navigation definition files and the runtime provider.
`HoroEngine::NavigationAuthoringModel` owns definition validation, authored
record codecs and bake limits. It re-exports the Scene model for existing
authoring callers. The Editor navigation document links this full authoring
target. `HoroEngine::NavigationApi` continues to expose both sets of headers
and symbols to existing SDK consumers.

Run the portable value and validation tests with
`python3 scripts/dev.py test --module navigation-scene-model`.

The `navigation-runtime` build profile exercises authored data, neutral
NavMesh codecs, bake jobs, agent coordination, crowd management, and
reservations using the portable providers. Native-provider and Scene/Character
integration tests run in the product build.

The arrows show compile/link dependencies. Runtime dispatch uses injected interfaces.

```text
NavigationRuntime -------> NavigationApi -------> NavigationAuthoringModel
NavigationAuthoringModel -> NavigationSceneModel <- SceneAuthoring
NavigationRuntime -------> NavigationBakeJobs --> NavigationApi
NavigationRecastDetour ---> NavigationApi
NavigationNull ----------> NavigationApi

Game / Server host ------> NavigationRuntime + selected runtime provider
Cook / Bake host --------> selected mesh builder + Asset Pipeline

Host creates provider(s), then injects typed interfaces into coordinators.
NavigationRuntime never links or includes a concrete provider.
```

| Target | Direct Horo dependencies | Private vendor dependency | Public-header owner |
|---|---|---|---|
| `HoroEngine::NavigationSceneModel` | `Foundation` | None | Identities, diagnostics, authored areas, profiles, links and source geometry |
| `HoroEngine::NavigationAuthoringModel` | `Foundation`, `NavigationSceneModel` | None | Authored definition, record codecs, settings errors and bake limits |
| `HoroEngine::NavigationApi` | `Foundation`, `NavigationAuthoringModel` | None | Neutral types, requests, handles, provider interfaces |
| `HoroEngine::NavigationBakeJobs` | `Foundation`, `NavigationAuthoringModel`, `NavigationApi` (private) | None | `NavigationBakeJobs.h` |
| `HoroEngine::NavigationRuntime` | `NavigationApi`, `NavigationBakeJobs` | None | `NavigationCoordinator.h`, `NavigationDynamicRegistry.h` |
| `HoroEngine::NavigationRecastDetour` | `NavigationApi` | Selected Recast/Detour components only | Horo-only `Backends/RecastDetourProvider.h` factory/descriptor |
| `HoroEngine::NavigationNull` | `NavigationApi`, `Foundation` | None | Horo-only `Backends/NullProvider.h` factory/descriptor |

`SceneMath` is a Foundation-owned contract (`Horo/Math/SceneMath.h`), not a separate
CMake target. These dependencies provide `WorldCoordinate64`, `Vec3`, `Aabb`, and
`Quaternion`; navigation does not invent another math library. Asset, world-streaming,
and scene adapters are composed by the host; they do not add reverse dependencies
from these navigation targets to application, Gameplay, Rendering, or GUI.

The application-level `HoroEngine::NavigationBakeContracts` exposes commands,
status and immutable publication values to clients. Import
`NavigationBakeCommandTypes.h` to submit or observe a command and
`NavigationBakePublication.h` to inspect its retained output. The bake service
and automation keep their existing public headers, which re-export the values
they use. The tracked cook-generation value is now owned by
`HoroEngine::AssetCookResultTypes`. `HoroEngine::AssetCore` re-exports it for
cook callers.

### Default Provider And Module Profile

[ADR-104](../../adr/104-default-navigation-provider-and-recast-detour-adoption.md)
selects `recastnavigation/recastnavigation` commit
`9f4ce64458dfae86e1239c525ddc219c4e9e06f1` as the first production
grounded NavMesh provider. Detour is the required real runtime query/topology
baseline. Recast is required only in bake/cook compositions. DetourTileCache is
the optional `DynamicTileCarving` capability and DetourCrowd is the optional
`DetourLocalAvoidance` capability; neither is implied by selecting real pathfinding.
DebugUtils, RecastDemo and examples are absent from product targets/packages.

The exact commit, private 64-bit poly-reference build and other locked native
options form the provider fingerprint. Public and durable identity remains Horo-
owned; a provider pin or option change invalidates matching derived caches and
requires the ADR-104 upgrade/recook/qualification process.

### NavigationApi: Consumer Contracts

`include/Horo/Navigation/` contains neutral queries/paths, build settings, immutable
`NavMeshData` views, obstacle descriptions, navigation identities, typed
`NavigationErrorCode` / `Result<T>` results, and `CrowdAgentConfig` / `CrowdAgentHandle`.
Crowd types belong here because gameplay consumers need them to request agent creation
and movement. Scheduler queues, logical agent storage, and vendor crowd state do not.

`NavMeshData` is the version-one immutable cooked grounded-surface contract. Its
fixed header declares the exact neutral format, little-endian byte order, compression,
profile identity/build geometry/digest, global-origin coordinate frame, metric tile grid, table counts, encoded
and decoded byte sizes, and payload checksum before any decoded-table allocation.
Project limits may lower but never exceed compiled ceilings. Every tile has one stable
`(x, z, layer)` key, finite bounds, contiguous vertex/polygon/adjacency/link/provenance
ranges and its own checksum, so a streaming adapter can validate and address a tile
without accepting neighboring tiles. Complete artifact publication additionally requires
strictly ordered unique keys and an exact gap-free partition of every declared table.

Portable vertices, polygons, adjacency, traversal areas, off-mesh links and source
provenance remain the semantic authority. Optional provider payload bytes occupy a
separate opaque byte table with independent fingerprint, format version, endian,
compression, decoded-size bound and checksum metadata. A provider receives those bytes
only on an exact compatibility match; mismatch is a typed cooked-version failure and
absence is distinct from corruption. Provider payloads can always be discarded without
changing portable topology meaning.

Validated authored links retain their stable `NavigationLinkId` in the neutral
tile record. HNT3 encodes that identity with an explicit scope flag and keeps
the current HNT1 and HNT2 byte layout for tiles without authored link identities.
The decoder accepts all three formats and leaves legacy and generated link
identities invalid. The validated link fingerprint uses a new domain for this
record shape. A bake path that attaches validated links must include that
fingerprint in the affected tile dependency closure before reading its cache.
Project capture retains enabled link rows by exact Scene, authored generation
and profile, with both endpoints transformed through the saved Scene hierarchy.
The bake worker checks the retained source before requiring candidate-topology
projection and Physics clearance. Missing evidence leaves the prior publication
available and exits before cache lookup or tile build.
The cooked radius is bounded by both authored connection radii and the measured
free radius in every admitted direction.

An explicitly traversal-aware Recast consumer can query tile-local authored
links within a joined tile closure. The join rebases both polygon indices and
rejects duplicate link identities across the closure. The corridor carries the
exact link identity and ordered
endpoints. Entrance and exit waypoints name the same portal and remain distinct
even if they coincide with another waypoint. Shared polygon edges and ordinary
funnel output keep their existing representations. Consumers rebuild for the
additive request/result fields. Scene hosts can enable this query mode once
their topology-scoped link and action authority is composed.

Separate provider capabilities use narrow Horo-owned contracts (`NavigationBackend.h`
and `NavigationMeshBuilder.h`):

- `INavigationQueryBackend`: bounded spatial queries over pinned immutable topology.
- `INavigationTopologyBackend`: staged tile installation/removal and obstacle carving;
  produces a candidate topology without mutating data being queried.
- `INavigationCrowdBackend`: optional bounded crowd/avoidance batch computation.
- `INavigationMeshBuilder`: offline/background bake from owned geometry and settings.

There is no monolithic `INavigationBackend` combining all four lifecycles. A provider
may implement several capabilities, but hosts inject only those required by the use case.
Missing required capabilities fail composition; optional capabilities return `Unsupported`.
A runtime-only server composes query/topology and optionally crowd, without the builder.

### NavigationRuntime: Policy, State, And Scheduling

`src/runtime/navigation/runtime/` owns `NavigationCoordinator`, logical obstacle/agent
state, query admission/cache policy, hierarchical search policy, and
`CrowdSimulationCoordinator`. It schedules Foundation jobs and publishes validated
results at the owning simulation phase. It never discovers concrete providers, registers
itself through a global singleton, performs vendor carving, or chooses cell residency.

`NavigationWorldLifecycle` is the host-facing per-Scene publication authority. The host
stages a fully initialized provider record tagged with the exact Scene incarnation, Scene
generation, navigation world, and topology generation. `CommitAtSafePoint` performs the
only publication swap and leaves the previous world unchanged on stale identity or bounded
retirement-capacity failure. Pause closes admission without cancelling the unchanged world;
replacement, unload, and shutdown atomically revoke admission and request cooperative
cancellation. Worker-visible read leases pin immutable records after logical revocation,
so provider storage is reclaimed only after the final lease drains. Lifecycle mutation and
lease acquisition are owner-thread operations; acquired leases and cancellation tokens may
cross workers. Shutdown never blocks a frame thread waiting for those workers.

`NavigationDynamicRegistry` is the provider-neutral owner-thread authority for Scene-scoped
obstacle and semantic modifier contributions. A contribution carries a stable logical
identity plus exact Scene/world, owner-generation, source-revision, shape, layer, priority,
and fixed-tick evidence. Registration, replacement, and removal are value-only staged
commands; `CommitAtSafePoint` is the only normal publication path, while
`ReplaceSceneAtSafePoint` clears the old Scene publication and advances slot generations.
Duplicate identities, stale owner/source revisions, old handles, excessive update rates,
and profile-bound counts fail deterministically without changing the active publication.
Snapshots copy the bounded active records into immutable storage that query and avoidance
jobs may retain without a Scene or provider lifetime lease; their exact Scene binding and
registry revision remain the currentness fence for later result publication.

`NavigationRuntimeQueues` is the prepared transport boundary around that lifetime authority.
It owns separate power-of-two command, query, and completion rings with explicit capacities
and one aggregate storage ceiling. Publication is bounded, nonblocking and allocation-free;
the record moves only after a producer owns a slot, so full, contended, invalid, and closed
outcomes leave caller ownership intact. Query records carry their world lease, request
cancellation, and operation context by value. Completion records carry exact Scene, world,
topology, request-handle, and admission-order fences. No queue executes provider work or
callbacks. Shutdown closes command/query admission, joins producers and provider jobs under
the host shutdown policy, closes completion publication, and drains terminal candidates on
the owner before destroying Scene or provider storage.

`DynamicObstacleOverlay` records logical Horo obstacle changes; the topology backend
owns concrete carving and private tile-cache mutation. The crowd coordinator selects
agents, stable ordering, budgets, and target ticks; the crowd backend owns provider-specific
avoidance state and kernels. Typed snapshots/commands cross this boundary, never `dt*`
pointers. Navigation requests velocities; character locomotion owns transform/physics writes.

### NavigationRecastDetour: Private Execution

`src/runtime/navigation/backends/recast_detour/` owns all `rc*` / `dt*` objects,
including mesh/query instances, tile caches, crowd instances, and build scratch. It
translates Horo values and typed errors at the interface boundary. Query instances/scratch
are exclusively leased per job; mutable crowd/tile-cache instances have one writer and
are never concurrently queried while being mutated.

The initial `HoroEngine::NavigationRecastDetour` implementation accepts a bounded,
borrowed Horo polygon-topology descriptor at composition, validates and copies it
transactionally, and prepares a fixed pool of Detour query objects and scratch. Calls
beyond the declared lease count return `AdmissionRejected` without waiting. Exact world
and topology generations are checked before native work; malformed topology, allocation
failure, cancellation, and stale requests remain typed Horo failures. The descriptor is
an activation seam, not the durable NavMesh artifact schema owned by NAV-002.7.

The cooked Detour factory admits a bounded canonical tile closure in one exact
scope, surface, and agent profile. It checks the
encoded build geometry against the immutable definition and copies the authored
area/filter registry. Admission validates that native grid quantization and
shared-edge neighbors can preserve the cooked data. Exact opposed perimeter
edges between adjacent tiles in the same layer are joined. Other tile boundaries
remain disconnected, and ambiguous edges, off-mesh links, and unrepresentable
topology receive typed errors. The host still
selects the provider and supplies the complete admitted closure and resource
limits.

An authoritative headless product can select this provider with
`--navigation recast-detour` alongside a committed `cooked:<Scene AssetId>`
selection. The host keeps the full Scene UUID for tile admission and reads the
registered Navigation definition and project runtime policy from the local
workspace before it builds the Scene. The cooked artifact must have that exact
project policy. A missing
surface, foreign scope, unsupported topology, or unavailable provider rejects
startup. The paired client of a listen server retains its ordinary presentation
Scene. This path installs logical registration and retirement along with the
provider world. Character movement and gameplay query publication require their
own host composition.

Editor Play can opt into the same provider with `--play-navigation-scene <Scene AssetId>`
alongside `--project`, `--cooked-root`, and `--cook-target`. The application
compares the active Play projection with that committed Scene before using its
full UUID for Navigation admission. Unsaved runtime differences, missing committed
content, and unsupported topology fail Play preparation. The Play session
owns the world through shutdown and a later Play session prepares a new
world. This option applies to Play only.

Private runtime and build source groups are separate. A runtime-only provider composition
excludes Recast voxelization/build objects and their private link dependencies; enabling
the bake capability adds them for tools. Runtime topology/crowd support retains only its
required Detour components. This is an implementation gate, not reliance on linker dead
stripping to hide an always-linked builder.

The host activates inert provider descriptors or calls Horo-only factories and injects
owned query/topology/crowd interfaces into the coordinator. Selection happens before scene
activation. Stop admission, cancel/drain outstanding work under ADR-010, release snapshots,
then destroy providers before unloading their module; no callback or lease may outlive it.

The selected Recast provider also exposes an `INavigationMeshBuilder` implementation for
one synchronous, already-admitted tile invocation. The builder owns no scheduler, cache,
artifact publication or source lifetime. It runs the pinned walkability-filter, compact-
heightfield, region, contour and polygon stages against one borrowed canonical partition,
then returns an owned provider-neutral tile result. A successful result is explicitly
`Built` or `Empty`; typed capacity failure never mutates caller-owned or neighboring tile
state. Provider log categories are reduced to bounded neutral warning counts, and output
statistics contain no native Recast types or timing-dependent values.

Recast tile builds own separate contexts, intermediate data and allocator domains.
Each Detour query job exclusively leases one `dtNavMeshQuery` and scratch/node
pool against a pinned immutable mesh snapshot. Mutable native topology,
`dtTileCache` and `dtCrowd` instances have one owner/writer per batch. The provider
creates no thread pool; all admission and execution use Foundation JobSystem.

### NavigationNull: Feature Absent, Not Fake Navigation

`src/runtime/navigation/backends/null/` implements neutral capability absence.

| Operation | Null result |
|---|---|
| Path, projection/nearest-point, or navigation raycast | `NoNavigationData` |
| Build, install/carve topology, or create/update crowd agent | `Unsupported` |

Null never reports a successful straight-line route or pretends to evaluate geometry.
The same coordinator admits requests and publishes terminal results at the same scheduled
phase as a real provider; a cheap internal result does not invoke a caller inline. Cancellation,
capacity, stale-handle, and shutdown validation are shared. Tests needing successful paths or
scripted delays inject a separate test-only fake, not different production Null semantics.

Headless describes presentation, not navigation capability. Dedicated/headless hosts may
select Recast/Detour for real navigation, deliberately select Null for feature absence, or
omit navigation entirely. `NullRenderer` does not select `NavigationNull`.

### Foundation Qualification

Navigation foundation changes are qualified against one shared provider-neutral
contract. The deterministic test provider and the production Null and Recast/Detour
providers must preserve the same capability validation, cooperative cancellation,
and deterministic-result rules. Linux CI separately builds the narrow navigation
target set with the default provider enabled and omitted; the ordinary platform
matrix proves the enabled composition on Linux, macOS, and Windows.

Runtime qualification repeatedly replaces active worlds while old worker leases and
completion records remain retained. Each old lease must be logically revoked before
its provider is reclaimed, and every stale completion must remain distinguishable by
its exact Scene/world/topology fences and be drained without publication. Queue tests
admit exactly the platform-specific `RequiredStorageBytes` projection and instrument
all prepared command, query, and completion directions for zero frame-hot allocation.

The integrated native query/crowd → Character → CanonicalV1 Physics regression
corpus and its finite workload, measurement exclusions and omitted-provider
reporting are defined in [Navigation runtime qualification](../../guides/navigation-runtime-qualification.md).

## Subsystem Decoupling

Editor viewport camera navigation remains in Gui; orbit/pan/fly/focus code never depends
on NavigationApi or NavigationRuntime. A separate editor adapter may extract Horo debug
geometry for a NavMesh overlay, but navigation never reads camera/UI state or links rendering.
Gameplay owns decision graphs, perception, blackboards, and tactical scoring; navigation owns
spatial evaluation. Gameplay consumes typed admission/query interfaces, and navigation never
includes behavior nodes or script bindings. Host adapters bridge Assets, World Streaming,
and scene lifetime without making them providers' dependencies.

[ADR-137](../../adr/137-terrain-foliage-ownership-data-tier-and-lifecycle.md)
keeps Terrain/Foliage on that decoupled boundary. Terrain produces immutable,
generation-tagged cooked topology/source or runtime-overlay evidence; Navigation owns
tile preparation, provider objects, query consistency, publication and retirement.
Visual terrain or a committed hole/deformation cannot mutate live NavMesh state or
imply navigation readiness. ADR-108 conservative exclusion plus explicit recook/rebuild
governs topology change, and aggregate scene/cell activation checks exact generations.

## Gameplay And Script Capability

`HoroEngine::GameplayNavigationIntegration` is a host adapter above NavigationRuntime.
It admits an explicit module/Scene principal and independent path/movement grants,
uses canonical coordinator/controller operations, and exposes owned opaque pollable
results to native and Lua behaviors. Module and VM retirement suppress delivery and
propagate cancellation before callbacks/code unload. Host safe-point retirement drains
canonical records before borrowed navigation services retire; no navigation target
depends on Gameplay or Lua. See [the capability migration guide](../../guides/gameplay-navigation-capability-migration.md).

## Navigation Integration Contracts

### Submission, Jobs, And Publication

[ADR-107](../../adr/107-navigation-query-consistency-and-snapshot-ownership.md)
requires one atomically published `NavigationWorldSnapshot` combining exact Scene/
world incarnation, topology and tile generations, streaming fences, logical
obstacle overlay, filter/profile configuration, origin epoch, coverage and private
provider leases. `NavigationReadSnapshot` keeps referenced memory valid but does
not keep it logically current or resident. A tile/root candidate publishes wholly
at a safe point; readers observe the complete old or new root, never a partial
replacement.

Queries declare `ExactSnapshot`, `CurrentAtPublish` or bounded `CurrentOrRetry`
consistency independently from `RequireComplete`/`AllowPartial` coverage. Immediate
queries are owner-thread, allocation/I/O/wait-free kernels with hard work/output
bounds. Full, hierarchical and multi-tile paths use the bounded coordinator and
Foundation JobSystem. Workers receive one immutable read lease and exclusive
scratch, enqueue owned completion records and never complete a handle or mutate
gameplay inline.

`NavigationCoordinator` admits owned typed requests with captured navigation-world/scene
incarnation, caller authority, cancellation, configuration, topology/obstacle revision, target
tick, and bounded output/node-expansion budgets. Admission returns `Result<NavRequestHandle>`;
closed admission or exhausted queue/result capacity returns `AdmissionRejected` with no
accepted job. The generation-checked request handle identifies a bounded result record and
correlates with a Foundation `JobId`; it is not a second task scheduler.

All background query/crowd/build work uses Foundation `JobSystem`, with exclusive scratch and
immutable input leases. Completion enqueues data, never a callback that writes live scene
state. Owner-thread `NavIntentCommit` consumes eligible results in stable request/agent order,
rechecks incarnation, handle generation, authority, cancellation, and relevant revisions, and
publishes paths/desired velocities before character locomotion. Stale results return
`StaleSnapshot` or `InvalidHandle` and may be resubmitted within budget; they are never applied
to replacement agents or tiles. A held path/corridor must be revalidated before later use too.

The implemented best-effort `NavigationCoordinator` composes the process JobSystem
with bounded request/result storage and compatible immutable-read partitions.
Rotating logical-owner service and request/node/outstanding-result quotas prevent
one owner or replacement incarnations from consuming all configured capacity.
Deadlines, priority aging, cancellation, Foundation overload deferral and stable
owner-only publication are described in
[Asynchronous Grounded Path Batching](../../guides/navigation-path-batching.md).
The additive runtime header and public consumer test preserve existing provider
APIs. Completion transport retains the exact provider `Result<NavigationPath>`
and Scene/root/caller fences; it does not invent missing-region evidence or
weaken `NavigationOutcome` coverage invariants. Combined-root freshness is checked
conservatively for the whole topology. Deterministic kernels and automatic stale
retry remain separate capabilities, rather than implicit fallback modes.

`NavigationPathPolicy` remains the owner-thread held-corridor boundary. The owner assigns a generation-safe `PathId` to each accepted
path and retains its query provenance, complete or partial region evidence, link
revision and goal revision. Before handing out a movement corridor, the owner
compares one fresh combined-world observation with the retained world, topology,
filter, profile, origin, obstacle, link, region and target revisions. A changed
region is reported by Horo-owned region ID and generation; a whole-topology
fallback is mandatory even when exact region generations appear unchanged,
because canonical corridor polygon indices are topology-scoped. Stale corridors
remain retained only for diagnostics, never returned as current movement input.
The policy keeps one coalesced repath intent for the newest goal/source, applies
fixed-tick debounce and cooldown after ordinary changes, and allows an explicit
forced request to bypass those delays. Only owner admission consumes that intent;
the owner must observe the current combined world at that same tick before
admission. This policy neither runs a provider query nor publishes a result itself.
World replacement reports a typed invalidation but cannot enqueue a repath
under the old world identity; the owner clears the policy and creates new-world
path identity before admitting work. Same-world revision rollback is rejected.
The new runtime-owned public header is additive; existing query/result callers
require no source migration, and providers retain the unchanged `NavigationApi`
boundary. Coordinator result consumption must use this owner-phase check rather
than create a second held-path currentness authority.

`NavigationMovementController` is the bounded NAV-004.8 owner above the canonical
coordinator, agent registry and held-path policy. A host creates one controller for
an exact registered agent generation and supplies its unique caller incarnation.
Every accepted request explicitly supersedes the previous operation and returns
that terminal status. A replacement cancelled before admission, an invalid
replacement policy, or retirement pressure leaves the previous operation
unchanged. Operation identities combine the exact agent handle and a non-recycled
sequence. Cancellations and motion acknowledgements from an older operation
cannot target its replacement.

The controller admits complete-path queries through `NavigationCoordinator`,
consumes results only after host `NavIntentCommit`, and never invokes a provider
or creates another job scheduler. Reachable results under `RequireComplete` use
conservative complete-topology evidence; exact region proof is not synthesized.
Source, topology, target and link changes stop held-path movement and cancel old
queries before coalesced repath. Fixed debounce/cooldown and a finite total-query
ceiling bound retries; exclusive operation deadlines bound admission pressure.
Multi-waypoint results must begin with the exact admitted Start, end with a finite
Destination inside the target acceptance radius, and retain matching world/topology
provenance. Only then is the initial Start skipped for corridor following.

An authored off-mesh portal identifies its exact consecutive corridor polygons
and contributes an ordered entrance/exit waypoint pair. Held-path admission
rejects missing or mismatched pairs. Ground following can approach the entrance,
with arrival bounded by the smaller of the movement waypoint radius and the link
radius. With a composed catalog the controller reserves the exact link and
publishes the admitted action with zero ground velocity. The host action owner
advances the grant and reports completion through the catalog. The controller
continues only after consuming the matching receipt and observing the committed
position within the exit radius. Path invalidation and movement cancellation
release the grant. Without a composed catalog, the entrance returns a typed
capability failure and withdraws desired velocity.

Returned intents contain desired velocity, operation/path identities and a fixed
tick. Character/Physics remains the only movement writer; the host's Character
adapter is the NAV-004.9 boundary. Arrival requires a current complete corridor,
the final corridor target, spatial acceptance and achieved speed below policy,
acknowledging the exact previous intent's operation, path and tick. Follow holds
near a live target and resumes on revisioned target movement; move-to terminates.
Target destruction/reuse, agent removal, Scene/world replacement, timeout,
cancellation and shutdown clear all movement authority. No runtime Scene pointer,
callback, inline completion, provider handle or editor service is retained.

Each controller retains at most eight accepted query handles including canceled
retirements. Host retirement continues coordinator commit and controller update
until those records transfer and `IsDrained` is true; physical provider leases can
remain in coordinator partitions until workers quiesce. Final host teardown shuts
down the coordinator/JobSystem before provider code unload. The additive public
`NavigationMovement.h` belongs solely to `HoroNavigationRuntime`; existing consumers
need no migration or dependency changes. Headless hosts compose the same lifecycle;
Null navigation remains typed unavailable rather than fabricating movement.

The standalone terminal composition owns an explicit native path-only grant for its
installed immutable cooked Recast world. The project registry supplies the traversal
filter, the project profile supplies query work limits, and the caller supplies a
bounded deadline in simulation ticks. The immutable topology generation also
identifies its sealed filter table, static overlay and baked coordinate frame. The
project profile keeps its own revision. The real fixed owner commits eligible path
results before Gameplay and dispatches newly submitted work after the successful
simulation step. The independent best-effort grant excludes movement and is
unavailable with deterministic cooked AI dispatch. HoroNetworkProductHost composes
the grant through HoroGameplayNavigationIntegration and retains its exact
Navigation owner during shutdown until worker and request fences drain.

A behavior attached to an enabled Navigation agent receives a path-only
attachment scope. It resolves the actual Scene entity generation through the
installed agent registry and tags each canonical submission with that handle.
The module-wide caller quota still covers attachment and module requests.
Committed despawn abandons the exact agent reservations and retained handles
return scope revocation. Cancelled despawn keeps the attachment and its results
available. Completed value copies remain historical snapshots.

`HoroNavigationCharacterIntegration` is the downstream NAV-004.9 composition
boundary. It depends on `HoroNavigationRuntime` and `HoroCharacterInput`; neither
Character nor Physics imports Navigation. The host creates a
`NavigationCharacterAdapter` with a dedicated Character capability, a permitted
`ExternalIntent` principal, and exact controller/Scene/Character revision evidence.
The borrowed velocity pipeline outlives the bridge. Its
`ValidatePublicationAtSafePoint` checks the complete latest safe publication and
reuses movement authority/path checks immediately before Character queue admission.

The bridge captures an immutable fixed-tick work value, submits it through the
existing desired-motion adapter, and never advances simulation or writes a root.
Full/busy leaves the work with the caller for retry. Exactly one deferred command
may await feedback. After the host advances the same Character tick and common
fixed quantum, the bridge copies the matching locomotion snapshot and forwards
achieved velocity times that quantum to the existing NAV-006.4 feedback policy.
Command sequence, controller, operation/path, Character revision and root
publication must match. Ground/step/root-motion resolution stays Character-owned;
feedback returns the complete owned Character snapshot instead of flattening it
into a second locomotion model. Sides/solver limits supply blockage evidence;
existing hysteresis, cooldown and movement query ceilings remain the only repath
policy. The host must not advance another Character tick or replace the root
before collecting this feedback.

Shutdown revokes the dedicated grant, withdrawing its commands before Character
queue closure. It does not recall commands already frozen by Character or retire
the borrowed Navigation owner. On teleport, replacement or reload, the host closes
the bridge, resets/rebinds Navigation at its safe point and composes a fresh bridge
with a fresh grant and strictly newer Character revision. Failure authorizes no
motion; explicit stop composition remains host-owned. The integration is additive;
existing Navigation-only and generic CharacterInput consumers need no migration.
See `docs/guides/navigation-character-adapter-migration.md` for host sequencing.

ADR-018 `OwnerThreadNextFrame` console handlers submit typed navigation commands for this
phase; they do not introduce a second mutation phase in `PreUpdate` / `DebugPhase`. Heavy
bake/export commands use asynchronous `OperationId` progress per ADR-010. The application
operation coordinator alone mutates the shared `OperationStore`; it may aggregate multiple
jobs. Per-agent tick jobs need no user-visible operation record. Main/editor/transport owners
never `Wait()`/`Join()` navigation jobs; allowed teardown waits follow ADR-010. No second
thread pool, per-backend executor, or independent OperationStore is permitted.

Deterministic fixed-tick mode cannot select results according to which worker happened to
finish. It runs bounded deterministic navigation kernels in stable agent/request order at the
declared tick, on the owning executor, without waiting on jobs. The request still completes
through scheduled publication, never inline at submission. Required topology must already be
pinned; unavailable data has a deterministic typed outcome. A provider unable to meet the
bounded deterministic kernel contract fails mode selection explicitly. Best-effort mode may
run the same kernels as jobs; pending work retains its prior valid intent or a configured safe
stop, never an incomplete new result. Completion timing is not an authority override.

Scene teardown closes admission, cancels pending work, rejects late results, then retires
resources after readers finish. Query cancellation before publication prevents result
application; cancellation after publication does not retroactively undo an applied intent.

Only the simulation/Navigation owner publishes asynchronous terminal results at
`NavIntentCommit`, in stable request order. It revalidates handle, cancellation,
world/Scene authority and every topology/tile/overlay/filter/origin dependency.
Results distinguish `CompletePath`, opt-in `PartialPath`, proven `NoPath`,
unavailable `NoNavigationData`, `StaleSnapshot`, invalid identity, cancellation,
capacity, unsupported capability and provider failure. Missing/evicted coverage is
never `NoPath`; retained paths revalidate before later movement use.

### Obstacle And Provider State Synchronization

The owner applies bounded obstacle command batches at `NavIntentCommit` to logical
`DynamicObstacleOverlay` state and publishes an immutable obstacle revision. Carving occurs
only in the injected topology backend, on an isolated candidate. Readers pin an immutable
pair of topology and overlay revisions; no worker reads a container concurrently modified
by gameplay or by another job. Candidate topology is installed at a later safe point only
if its base revisions still match. Until ready, newly blocking obstacle intent uses a
conservative avoidance/stop overlay so agents cannot follow newly obstructed corridors.

Each mutable `dtCrowd`/tile-cache instance is exclusively owned for its batch; sharing an
instance between parallel updates is forbidden. Parallel queries lease separate query/scratch
objects against read-only mesh snapshots. Old snapshots and backend storage are retired only
after all readers release them. No blocking writer wait is introduced on the frame path.

`NavQueryCache` is bounded and thread-safe. Keys include query/filter/agent configuration and
all contributing tile/obstacle-region generations, including explored regions for negative
or partial answers. If exact dependency coverage is unavailable, a whole-navigation-world
revision is the conservative fallback. A change invalidates all affected entries; it need
not invalidate unrelated regions. Cache hits and late worker results both revalidate their
revision coverage before publication; external path users cannot bypass that check.

### Generation-Safe Navigation Identities

`CrowdAgentHandle` contains `NavigationWorldId` (a unique incarnation bound by the host to
one scene generation), slot index, and slot generation. Removing an agent increments its
generation; a generation that cannot advance retires the slot permanently. Worlds/incarnations
are never reused while references may survive. Stale, removed, or cross-world handles fail
with `NavigationErrorCode::InvalidHandle`, without modifying another agent. Request and
obstacle handles use the same lifetime rule. Provider polygon/tile references are translated
to Horo handles with topology-generation validation; a raw vendor bit pattern is not a stable
public identity. Queued operations revalidate handles on apply, not just at submission.

### World Streaming And Tile Lifetime

World Streaming is the authority for cell residency, load/eviction decisions, and global
resident-memory limits. A host-composed `IFeatureStreamingProvider` adapter decodes/stages the
ADR-023 NavigationMesh cell payload into private provider resources. Cell tile publication
or logical removal occurs with the existing `CommitDeferredLifecycleChanges` cell transaction;
`NavIntentCommit` consumes the committed topology revision and never sees partially installed
cell state. The adapter participates in rollback if any required cell provider fails.
The ADR-012 provider protocol captures both PartitionEpoch and per-cell
StreamingGeneration, reserves staging/resident/retired bytes, and explicitly
acknowledges Ready/Prepared before activation. Eviction acknowledges Retired only
after every query/tile lease and provider-affine release completes; logical removal
alone is not physical deallocation. Optional/fallback policy cannot bypass an
activation-critical navigation requirement.

Navigation tile streaming means requesting needed content and installing/releasing navigation
resources under that contract; it is not another cell loader. Missing tiles generate bounded
residency requests through the adapter. Denied/unavailable content produces a typed
`NoNavigationData` or explicitly partial path, not a direct I/O bypass. In-flight queries hold
leases; eviction first removes tiles from the active topology and invalidates affected paths,
then reclaims private bytes after readers retire. Results from logically evicted tiles cannot
be committed merely because a lease still keeps their memory alive.

Streamed topology candidates capture the exact active predecessor before provider
preparation. Staging rejects a candidate whose predecessor changed. Rollback
discards only the named staged generation and that generation remains spent.
The active provider stays visible until a replacement commits. A queued path
that already finished still rechecks its pinned provider when the caller takes
it. Same-world replacement yields `StaleSnapshot`, while world retirement yields
`InvalidWorld`. Both retain the original request and topology provenance.

The asset loader can prepare a sorted set of exact tile addresses under a
separate prefetch allowance. It still verifies the complete cooked envelope,
then pins only the selected tiles. Missing or over-budget selections fail before
cache admission. The Scene navigation owner can stage that resident set through
the original host-selected provider and combined reservation budget. The staged
generation is invisible to new queries until publication. Removed tile bytes and
native provider reservations remain charged until the last older reader releases
them.

Evicting the final tile publishes an explicit empty topology in the same
logical Navigation world. Fresh reads receive `NoNavigationData`. Older leases
are revoked and retain their allocation charge until they drain. A subsequent
cell may publish another generation without reusing the removed topology or
reconstructing the Scene's world identity. Streamed commit names the exact
staged topology, so a stale cell receipt cannot publish a different generation
prepared for the same Scene.

A streamed Scene attachment or removal can carry one command-scoped structural
owner. The owner prepares after the ordinary Scene owners, and the cell admission
fence is rechecked before any owner publishes. A rejected command releases only
its own staged topology. At publication, the old Navigation generation becomes
logically revoked immediately. Cooperative cancellation wakes are delivered after
the whole Scene transaction is visible, and the provider stays pinned through
that notification.

The shared world budget accounts for cell-backed navigation resources and their retired but
still-pinned storage until actually freed. Navigation caches/scratch use explicit host-assigned
sub-budgets and do not independently charge the same allocation again. `wst.*` residency and
forced-eviction commands (ADR-018 / WST-010.8) enter the same world state machine. Standalone
scenes without World Streaming use a host asset-lifetime adapter with the same snapshot and
lease rules; neither case adds a concrete WorldStreaming dependency to NavigationRuntime.

[ADR-141](../../adr/141-terrain-foliage-cross-system-ownership-and-readiness.md)
applies the aggregate receipt protocol to Terrain/Foliage navigation. Terrain lends a
bounded immutable neutral grounded-surface/hole/obstacle/link snapshot tagged with exact
Terrain/content/mutation/cell/request/origin evidence. Navigation owns artifact/provider
validation, candidate topology, query-root publication and native/provider-affine
retirement. Its Ready/Prepared/Published receipt names the resulting topology revision;
ordinary queries cannot reach the activation-scoped candidate until the aggregate Scene/
cell root commits. Missing/stale receipts do not imply coverage, and a retained old tile
cannot satisfy a new generation. Retired is acknowledged only after query/tile leases and
provider resources release.

Global locations use `WorldCoordinate64`; provider-local coordinates use SceneMath conversions
with a captured origin epoch. ADR-026 rebases translate dynamic paths/obstacles consistently.
A late result from an old origin is converted or rejected before application; rebasing alone
does not invalidate static tile topology or its stable world identity.

### Complete Third-Party Encapsulation And Allocation

The no-leak rule covers all public Horo navigation headers and all consumers outside
`NavigationRecastDetour`, including transitive includes, forward declarations, aliases,
macros, inline/template bodies, factory signatures, and exported ABI types. It covers the
entire vendor include tree (`Recast*.h`, `Detour*.h`, debug helpers, and future headers), not
an allowlist of forbidden examples such as `DetourTileCache.h` or `RecastAlloc.h`.

Required enforcement when the navigation targets are introduced:

1. Register each header under exactly one target in `cmake/HoroPublicHeaderOwnership.cmake`
   and use `horo_configure_target_header_boundary`; `NavigationCoordinator.h` belongs to
   Runtime, provider factories to their providers, and neutral contracts to Api. Reject
   unowned/duplicate headers and broad repository include roots at configure time.
2. Build the existing generated isolated public-header consumers, including Api-only and
   Null/runtime-only compositions without vendor include paths. Vendor usage requirements
   must remain PRIVATE; static-library link closure may carry implementation archives but
   must not propagate vendor headers, definitions, or options to consumers.
3. Add a CI include-boundary check over compiler dependency/include traces and compile
   commands for every non-provider translation unit. Reject any resolved path under the
   pinned vendor tree, even if reached through a renamed wrapper header. Scan public AST
   declarations/inline bodies and exported symbols for vendor declarations; vendor symbol
   visibility is private in shared builds.
4. Negative fixtures deliberately inject direct and transitive vendor headers, forward
   declarations, public aliases, and leaked include directories; each must fail the relevant
   gate. Run them with real-provider, runtime-only/no-builder, Null, and navigation-omitted
   configurations. Passing an empty scan before targets exist is not enforcement evidence.

These are implementation acceptance gates; this documentation-only ADR does not claim the
navigation-specific trace/AST/export fixtures already run in CI. Existing header ownership
and isolated consumer machinery is reused rather than replaced.

All provider allocations (persistent meshes, query scratch, crowd, tile cache, and bake
scratch) route through bounded, tracked Foundation memory domains. Install the vendor
[Recast allocation hooks](https://github.com/recastnavigation/recastnavigation/blob/main/Recast/Include/RecastAlloc.h)
and [Detour allocation hooks](https://github.com/recastnavigation/recastnavigation/blob/main/Detour/Include/DetourAlloc.h)
once per linked vendor-library instance during host activation, before any vendor allocation
or concurrent work. Additional hosts share the established routing and cannot replace it.
Their routing must be thread-safe and retain the allocating domain for cross-thread frees; hooks/domain
lifetime outlasts every allocation. Never swap hooks per scene or job. Explicit tile-cache
allocators and provider-owned C++ buffers follow the same rule. A path that cannot be routed
must be adapted or rejected during provider validation, not silently exempted. Allocation
failure returns a typed bounded failure, with no partial state publication or fallback to
untracked malloc. Failure-injection/accounting tests cover shutdown and concurrent queries.

Project navigation profiles are the sole typed authority for agent, surface, resident-tile,
query, resident-memory, and per-tick work ceilings. Every limit is positive, explicit in its
unit, checked for aggregate overflow, and validated before activation. A developer-preview
preference is revision-bound non-authoritative input: resolution may reduce or clamp project
ceilings but never expand them. Provider capability evidence is checked against the exact
profile revision before activation, and editor, packaged, and headless hosts use the same
resolver. Renderer backends and graphics feature tiers do not select or alter navigation
profiles.

## Navigation Mesh

### NavMesh Generation

NavMesh is generated from scene collision geometry:

- Static mesh colliders are voxelized and used to build a navigation mesh
- NavMesh generation runs as an offline asset cook step or background tooling job
- Generated NavMesh is stored as immutable cooked `NavMeshData` under the source
  definition AssetId and its typed scope/profile partitions

Tile generation is independently bounded by vertex, polygon, link, owned-byte and work-unit
ceilings. A tile builder validates its exact `(x, z, layer)` bounds before voxelization,
sorts canonical triangles by stable provenance, applies slope and span walkability filters,
partitions regions, simplifies contours and emits convex polygons with stable adjacency and
source-provenance ranges. A tile with no surviving walkable region is a valid empty result;
malformed input, provider failure, cancellation and budget exhaustion are typed failures.

```cpp
struct NavMeshBuildSettings {
    float  agentRadius;
    float  agentHeight;
    float  maxSlope;
    float  stepHeight;
    float  cellSize;           // voxel size
    float  regionMinSize;
    bool   generateOffMeshLinks;
};
```

Multiple grounded NavMesh surfaces can exist for profiles such as humans, large
creatures and ground vehicles. Flying, swimming and space traversal require a
future volumetric provider/artifact; they are not ordinary grounded profiles.

The immutable navigation-area registry owns its identity-sorted query-filter
descriptors. Exact filter lookup returns a non-owning immutable pointer into that
storage; the pointer is valid only for the lifetime of its registry. Callers of the
initial by-value lookup contract migrate from `result.Value().field` to
`result.Value()->field` and must not retain the pointer beyond registry teardown.
The registry is non-copyable and non-assignable. Move construction transfers
storage and all borrowed-pointer lifetime responsibility to the destination.

Grounded agent profiles use stable project-owned non-zero identities; display names
and localization are presentation only. Each profile owns its bake-only radius,
height, slope, step, voxel-cell and minimum-region values. Those values are finite
and validated before bake admission, while runtime speed and Character movement
settings remain outside this contract. The profile identity partitions generated
surfaces even when profiles consume the same source geometry.

Renaming preserves identity and build values. Duplication copies build values into
a caller-issued distinct identity. Deleting a referenced profile fails until the
authoring transaction either proves it unreferenced or supplies one explicit
surviving replacement for every exact reference; no default profile repair exists.

### NavMesh Asset And Cook Contract

[ADR-105](../../adr/105-navigation-asset-and-scene-ownership-boundary.md)
separates four one-way representations: durable `NavigationDefinition` plus typed
Scene navigation intent, an ephemeral immutable `NavigationBakeInputSnapshot`, a
published `GroundedNavMeshArtifact` exposed as neutral `NavMeshData`, and a
generation-scoped runtime `NavigationTopologySnapshot`. Generated polygons, tiles,
provider sections, topology handles and carved results never become authored Scene
truth or flow back into a definition.

The `NavigationDefinition` uses the stable Asset Registry `AssetId` assigned in its
sidecar and owns grounded profiles, build/tile policy, areas and bake-scope policy.
Typed Scene components reference it and contribute explicit accepted collision
sources, modifiers, grounded off-mesh links and dynamic-obstacle intent through
stable Scene object/component/contribution IDs. Moving or renaming source preserves
those identities. Render geometry is not implicit input; every geometry contribution
names an exact validated source/collision artifact.

The typed Scene boundary exposes `NavigationSurfaceComponent`,
`NavigationRegionComponent`, `NavigationModifierComponent`, and
`NavigationLinkComponent`. A surface pins its definition `AssetId`, grounded
profile set, component generation, enabled state, and object-subtree or explicit
local-bounds bake scope. A region has a distinct stable identity, references one
exact surface, and declares finite local bounds plus include/exclude and source
selection policy. A modifier owns a stable identity, one exact surface reference,
and a finite object-local box or Y-axis cylinder whose closed operation is
exclusion, area override, or area-and-cost override. A grounded link is owned by
its containing Scene object, has ordered start/end endpoints with exact surface
references, selects intersection-compatible grounded profiles, and records an
explicit start-to-end or bidirectional policy; endpoint order is never inferred or
canonicalized away. Scene-wide validation rejects malformed payloads, duplicate
identities, missing surfaces, coincident endpoints, and profile incompatibility
before history or runtime publication. Runtime conversion uses only one committed
Scene state and carries its identity as the definition revision; disabled
components remain authored but are absent from that runtime projection, and editor
drafts, generated topology, and provider handles never cross this boundary.
`HoroRuntimeScene` therefore has one deliberate public dependency on the
backend-neutral `HoroNavigationApi`; the edge carries only typed identities and
component validation. Navigation providers and `HoroNavigationRuntime` remain
downstream and cannot enter Scene ownership or composition.

`NavigationSourceGeometrySnapshot` is the owned NAV-002.6 geometry boundary inside
that larger bake-input capture. It accepts only immutable static-collider, terrain,
procedural-generation, and approved-custom contribution views. There is deliberately
no renderer producer kind or renderer dependency: an explicit render-derived policy,
if introduced later, must remain versioned and cannot displace available canonical
collision/navigation geometry. Each contribution declares right-handed Y-up,
right-handed Z-up, or left-handed Y-up axes plus a finite positive metres-per-unit
scale. Capture converts axes and units first, repairs winding for handedness changes,
then applies the positive canonical-metre transform. Capture validates those conventions,
finite transformed vertices, indexed non-degenerate triangles, stable producer and
contribution identities, area/material semantics, and qualified contribution, vertex,
triangle, and owned-byte bounds before publishing any snapshot.

The snapshot copies all geometry, sorts contributions by stable authored identity,
and attaches producer identity, contribution identity, exact source revision/digest,
and original triangle index to every canonical triangle. Workers retain only its
immutable views. Before later bake adoption, the owner supplies the complete current
source observation set; any capture-revision, source-revision, digest, missing, or
additional contribution mismatch rejects the attempt as stale. The snapshot itself
has no clock, worker, cancellation, publication, or shutdown lifecycle.

`NavigationBakeInputSnapshot` is the NAV-003.2 composition boundary above that
geometry snapshot. It accepts stable surface/profile/source bindings and modifier
volumes in arbitrary order, resolves every profile, area and query filter against one
immutable capture, drops filter-excluded triangles, transforms modifier bounds to
canonical right-handed Y-up metres, and emits contiguous tile-builder partitions.
Profiles and referenced areas are identity-sorted; partitions are sorted by profile
and surface; source bindings add producer and contribution identity; modifiers add
their stable identity. The snapshot retains complete triangle provenance and computes
one deterministic fingerprint over the resulting canonical values.

Capture is bounded independently by profile, referenced-area, surface-binding, modifier, emitted-
triangle, work-unit and total-owned-byte ceilings. Missing references, duplicate keys,
non-finite or degenerate values, and capacity exhaustion fail the complete transaction
without truncation. Final adoption requires the exact request generation plus
definition, Scene, registry, project-profile, coordinate-policy and geometry revisions,
then revalidates the complete producer revision/digest observation set. Cancelled,
failed, superseded and shutdown operation states are explicit non-publishable results;
the snapshot does not itself schedule jobs or own the operation lifecycle defined by
ADR-106.

Bake captures one bounded revision-consistent snapshot with exact project, Scene,
definition, registry, package, geometry, profile, settings, coordinate, schema,
cooker and provider provenance. The host's Asset Pipeline adapter registers the
canonical navigation type and cooker, writes immutable artifacts to `CookCatalog`,
and loads them through `IAssetProvider` / `AssetLoadService`. `NavMeshData` itself
does not import the registry/provider implementation; the adapter associates the
definition AssetId, scope/profile/tile role and neutral payload while pinning its
lifetime. Generated scope/profile/tile partitions live inside the cook product
rooted at the definition AssetId and do not receive new authoring AssetIds or
sidecars.

Source definitions/settings follow `HoroProjectVersion` migration. Cooked bytes carry an
independent `navMeshFormatVersion` and the standard artifact envelope, including actual-byte
digest, sizes, and validated table ranges. Runtime rejects unsupported versions, malformed
indices/links, non-finite coordinates, bounds violations, or corrupt digests before installing
any tile. It never parses authoring JSON, migrates source, or recooks at runtime.

Cook uses the complete canonical Asset Pipeline key plus its explicit dependency-aware
extension: asset identity/type, source and metadata digests, settings/schema (including agent
profile and coordinate conventions), source/dependency geometry artifact digests in canonical
order, cooker identity/version, typed target/profile, and envelope/navmesh-format versions.
Project migration and provider/cooker format changes invalidate affected outputs. The current
dependency-free CacheKeyV1 cannot silently bake dependency-bearing meshes; this capability
requires the versioned dependency-aware extension also required by ADR-017.

Provider-specific optimized bytes, if emitted, carry an explicit provider-format version and
are private cooked sections decoded by that provider, never exposed as public vendor structs.
The host chooses a compatible payload/provider pairing or returns `UnsupportedCookedVersion`.
Cell packaging reuses the same cooked content through ADR-023's NavigationMesh payload; it
must not create competing AssetIds or an independent residency/cook authority.

Scene conversion resolves required definition/profile/scope references to exact
published artifact identities and digests. Runtime validates and materializes a
detached topology candidate; Scene or cell activation publishes it atomically.
Missing/stale/corrupt required data blocks activation, while explicit optional use
reports `NoNavigationData`. Runtime never opens source, bakes, migrates or selects an
inactive prior generation. Dynamic carving derives a new runtime topology generation
without mutating the published artifact; a persistent change edits authored intent
and requires recook.

### Target Cook and Packaged Navigation Provenance

NAV-003.8 uses HNS2 to persist the compatibility evidence supplied to the actual
`NavigationBakeService` request: provider, schema and settings SHA-256 digests,
plus the optional construction-validated owned `NavigationProjectProfile`.
The codec derives the complete surface/agent-profile partition table from the
immutable HNT1 tiles and rejects a decoded table that disagrees with those tiles.
The captured project profile is the existing capacity/query/capability authority,
not a new policy registry. Its identity, revision, fingerprint and all effective
facts participate in request joining. Its revision must match the input snapshot.
A bake fingerprint is never a live query-provider capability revision.

HNS2 changes only the aggregate definition payload. HNT1 bytes, dependency keys,
tile-cache identity, standard envelope version and canonical definition AssetIds
remain unchanged. The existing aggregate envelope/cache identity hashes the full
canonical payload, so identical tiles under different project policies can share
tile allocations but cannot alias aggregate policy/provenance. Old two-field
`NavigationCookedTileSet` source aggregates remain explicit HNS1 encoders. HNS1
is decoded without invented evidence for non-release callers; it is not upgraded
in place. Unknown aggregate versions return `UnsupportedCookedVersion`.

The `HoroEngine::NavigationContentAdmission` target verifies published archives
and provides the RuntimeAssets smoke probe. It uses the Release and Navigation
runtime contracts.
`HoroEngine::NavigationContentIntegration` also exposes preparation from a cooked
generation and keeps the existing combined entry point. Preparation shares the
canonical manifest record with admission. It reads only a pinned promoted
generation, verifies actual envelopes
and HNS2 policy, and constructs the existing validated chunk archive. It never
opens authoring geometry, calls a builder, resolves mutable `current.json`, repairs
an artifact or selects a backend. Required release preparation rejects HNS1,
missing project policy, malformed closure or target mismatch before archive/output
publication. GameRuntime uses existing Base roles; GameDedicatedServer explicitly
requires a DedicatedServer chunk. Existing `RequireAsset` and chunk-plan identities
remain the sole dependency authorities.

The inert release extension `horo.navigation.content`, version 1, records the
explicit product/target, actual archive hash and canonical AssetId/envelope hash,
provider/schema/settings hashes and project identity/revision/fingerprint for
every packaged NavMesh. The pinned envelope contains the full validated profile
facts and derived partition closure; the extension does not duplicate capacity
policy or generate asset identities. Its canonical bytes obey the generic
16,384-byte extension ceiling. Checked count and actual decimal-width accounting
reject expansion before JSON/archive construction; unknown fields, duplicate IDs,
unknown versions and mismatched claims fail closed. Canonical JSON or digest
matching alone grants no package trust.

`NavigationReleaseContentSmokeProbe` implements the existing RuntimeAssets smoke
seam. It validates a detached private candidate and returns only success/failure;
it cannot expose a runtime provider. The generic release verifier checks inventory,
its declared signing policy and required smoke probes before issuing the existing
construction-guarded `VerifiedReleaseCandidate`. Runtime admission binds that
proof to the exact manifest digest and candidate, then checks the declared archive
path, role, size, hash and navigation extension before exposing an immutable archive
provider and owned per-AssetId expectations. A policy-permitted unsigned candidate
is policy-admitted, not authenticated signed content. Signature implementations,
trust roots and application verification policy stay with their existing owners.

The provider-loading overload of `LoadNavMeshAsset` takes one borrowed
`NavMeshAssetSource { registry, provider }` instead of separate registry/provider
parameters. Both owners must outlive its synchronous invocation; the source view
is never stored or scheduled, and the returned preparation owns copied metadata
and tile leases. Existing callers migrate
`LoadNavMeshAsset(registry, provider, id, ...)` to
`LoadNavMeshAsset({registry, provider}, id, ...)` and rebuild against the changed
C++ signature. There is one provider-loading signature; no compatibility overload
creates another admission authority. Lookup, provider cancellation and canonical
decode retain their original order. The encoded-metadata overload is unchanged.
The release smoke probe now borrows constructor limits by const reference only
while copying them into its owned policy; source callers are unchanged and binary
consumers rebuild.

`LoadNavMeshAsset` accepts an optional exact release expectation. Presence requires
matching complete HNS2 policy and actual envelope bytes before any tile-cache
admission; a warm cache cannot satisfy stale or changed evidence. Scene activation
owns the expected records, requires a record for every enabled definition, retains
the decoded policy, and admits it against the actual detached backend capability
snapshot before publication. Missing providers, missing required surfaces and
unsupported capabilities preserve the prior Scene/world. Strict packaged composition
may publish an empty or disabled-only navigation Scene without a provider, but an
enabled agent or explicitly required NavMesh definition must have an eligible declared
surface/profile. That qualification never treats an empty surface projection as proof
that enabled authored navigation is unnecessary. Non-release missing-factory diagnostics
keep the existing `CapabilityUnavailable` result, after shutdown/bounds validation.
No fallback provider,
runtime source geometry or hash-derived live capability revision is allowed.

The packaging adapter intersects the archive's asset-count and per-asset byte
ceilings with the legal cook-generation ceilings from `AssetCookLimits` (the
reader's current admitted maxima), rather than forwarding the larger archive
count into cook admission. A stricter archive policy remains effective; neither
policy raises the other owner's ceiling. The requested aggregate archive byte
limit is passed unchanged to generation admission and archive construction, so
an unsupported generation budget still fails with the owning typed error.

Navigation content smoke compares the full required evidence set with the owning
archive provider's parser-validated visible member IDs/types and target. Every
`core.navmesh` member must have exactly one expectation; omissions, duplicates,
unknown required extension versions and unsupported navigation payload versions
fail before the genuine generic verifier issues candidate evidence. Other asset
types remain visible and do not acquire navigation policy. Scene preactivation
independently rejects required assets absent from its admitted expectation snapshot.
No caller-supplied inventory or duplicate archive parser can stand in for these facts.

Native qualification runs the actual BakeService/Recast producer and records its
promoted HNS2 envelope as a fixed text byte-array corpus. Portable qualification
checks the independently recorded envelope SHA-256 and source fingerprint before
publication, then exercises the same pinned generation, mixed Audio/NavMesh chunk
plans, client/server ZIP producer, generic verifier, archive provider and Scene
owners with Recast disabled. It does not cook navigation or claim native query
success: the omitted builder reports its existing `OperationUnsupported`, while
an enabled packaged Scene without an explicit provider reports
`CapabilityUnavailable` and preserves the actual last-good empty Scene. Repeated
packaging consumes immutable bytes; only native qualification measures builder
calls to prove no recook. Unsigned fixture admission follows the existing explicit
verification policy and does not establish authentication or shipping-host support.

This source/API migration requires rebuilding consumers (including the additive
`AssetArchiveProvider::Members()`/`Target()` contract and changed provider layout): `NavigationBakeRequest`,
`NavigationCookedTileSet` and `LoadedNavMeshAsset` gain owned tail fields;
loader/Scene composition gains explicit optional expectation arguments. Existing
source calls keep the documented non-release path through defaults. Release hosts
must supply the captured project policy when baking and use the prepared extension,
generic verification proof and exact runtime expectations. The public ownership
registry and dedicated consumer target qualify the new header boundary. This
contract does not claim a shipping application host or a production portable
builder where that capability is not composed.

### Canonical NavMesh Runtime Asset Loading

NAV-002.9 implements the runtime consumer in `HoroNavigationAssetSceneIntegration`.
This host target depends on `HoroAssets`, `HoroRuntimeScene` and
`HoroNavigationRuntime`; `HoroNavigationApi` and `HoroNavigationRuntime` retain
their existing dependency direction. `NavMeshAssetType.h` belongs to `HoroAssetCatalog` and
names the canonical `core.navmesh` sidecar type. The existing generic registry
accepts it on an imported `.horoasset` definition; generated partitions do not
create another registry, source extension, authoring identity or catalog.

`SceneDefinitionBuilder` projects each enabled surface's definition AssetId into
its canonical typed asset requirements. This deliberately changes activation:
a definition with an enabled surface now requires the standard Scene asset
services and its cooked artifact. Editor runtime conversion and packaged Scene
builders use this same projection. Disabled surfaces require no navigation
artifact. An explicit conflicting type fails definition construction. Hosts
must also declare the generated product's canonical dependency closure through
`RequireAsset`; the activation adapter rejects undeclared dependencies instead
of opening additional provider I/O during publication or queries.

`LoadNavMeshAsset` consumes the captured registry identity/type/revision, or the
already resolved equivalent Scene metadata, and verifies the existing
`AssetCookArtifact` envelope, expected target and actual content digest. The
source digest and opaque host-computed cache-key digest are retained as
provenance. The envelope source digest must equal the canonical tile-set input
fingerprint. Runtime Scene dependencies use canonical AssetId and expected type;
authoring/import dependencies and geometry provenance remain the existing cook
input authority. Generated tiles are a complete self-contained closure, not a
second asset registry or a runtime dependency manifest.

The canonical producer is `NavigationBakeService`, using existing AssetCookCache
and `PublishCookArtifactReplacement`. Its `core.navmesh` payload is
`EncodeNavigationCookedTileSet` / `DecodeNavigationCookedTileSet` (HNS2), containing
strictly ordered HNT1 `NavigationCookedTile` artifacts, including empty tiles.
Each tile encodes surface/profile/grid identity, bounds, metric grid size,
resolved build geometry and border, dependency key, neutral topology and source
provenance. The canonical codec owner exposes a fixed-size validated
`ProjectNavigationCookedTileDescriptor` projection from immutable factory-created
tile bytes using its existing private reader. Consumers receive exact geometry,
grid size and border without parsing private bytes or inferring profile defaults.
The projection runs only during detached loading; canonical Create/Decode remains
the sole version and semantic validation authority. The standard envelope and the canonical codec verify bounded
sizes, versions, actual-byte digests, all table ranges and semantic invariants.
There is one producer/consumer codec. The earlier provisional HNAVASSET1/HNM1
format is removed; it was never a supported released format and has no runtime
compatibility fallback. Existing stored provisional test artifacts require recook
through the canonical producer. Future producer routing uses that same authority.

Assets owns the generic `AssetPayloadCache` immutable allocations. Exact encoded
tile bytes deduplicate by actual SHA-256 and full byte equality across definition
assets and provider transports, including tiles still pinned after eviction.
Eviction drops only the cache pin. Retained vector capacity remains charged
until the last lease dies, including after cache shutdown or destruction.
Resident capacity, all-live capacity and fixed index bookkeeping are reported
separately; allocator/control-block overhead is excluded explicitly. The cache
owns no AssetId lookup, persisted cache key, provider selection or world lifecycle.
Decoded preparation tables are temporary per load; native provider allocations
are per world and do not count as shared immutable tile bytes.

`NavigationAssetSceneActivationParticipant` verifies every enabled surface's
requested surface/profile closure against the canonical loaded partitions. It binds
each selected partition to the exact captured live Scene surface generation;
bake request/document revisions are separate domains and never compared with
Scene generations. Identical immutable tile content may serve a new Scene
incarnation. Existing Scene and world staging fences reject stale publication. An
injected host factory must copy all borrowed tables it retains and preserve all
requested semantics or return a typed unsupported failure. In particular a
provider cannot silently omit off-mesh links. The factory reports an enforced
allocation reservation, bounded by the remaining host provider budget; this is
a qualified ceiling, not a claim to measure vendor allocator overhead.
Reservations and live-world slots remain charged until the actual backend dies.
The adapter keeps exact asset provenance with the provider generation.

All load, validation, conversion, provider construction and lifecycle retention
occur before aggregate Scene publication. A detached `NavigationWorldLifecycle`
is finalized during preparation, then the aggregate's no-fail publication swaps
the owner. Missing/corrupt assets, stale partitions, dependency mismatch, factory
failure, a later participant rejection or exhausted retained-world budget leaves
the previous Scene and navigation world unchanged. Failed preparation may warm
bounded reusable immutable cache entries, but cannot install a world. Old
candidate shutdown revokes only its own incarnation. Existing
`NavigationWorldReadLease` and `NavigationQueuedQuery` pin the backend, tile bytes
and provider reservation through eviction, replacement and shutdown. Logical
revocation cancels work and prohibits publishing stale results; physical storage
remains safe until accepted query records drain. Scene replacement requires a
fresh registry revision to observe changed provider bytes, following the
existing Scene asset reuse fence.

Regression coverage uses actual Recast/Detour path execution, canonical
filesystem/archive content parity, complete canonical producer output, hostile bytes, aggregate
rollback and query-queue pins. The adapter remains provider-neutral when Recast
is omitted; executable composition supplies a compatible factory explicitly.
WorldStreaming cell integration, incremental rebuilds, obstacle overlays and
additional query primitive producers remain their independently owned work.

The asset-aware public headers and two adapters belong to the explicit
`HoroEngine::NavigationAssetSceneIntegration` target, depending on Assets and
the existing assetless NavigationSceneIntegration target. Consumers migrate their
link dependency to that owning target; header paths remain stable.

`HoroEngine::NavigationSceneIntegration` and `HoroEngine::AISceneIntegration`
use `HoroEngine::RuntimeSceneCore` for their scene views and participant
contracts. Hosts that instantiate the scene service link
`HoroEngine::RuntimeScene` explicitly. The AI save adapter links the scene
persistence owner for durable entity identity.

Host registration uses the existing
`RuntimeSceneService::AddActivationParticipant` before startup, with canonical
registry/`AssetLoadService`, expected cook target, byte cache and an explicit
provider factory. Actual sidecar rebuild followed by filesystem and archive
`AssetLoadService` preparation is covered through Scene publication and Detour
query execution. The current concrete `HoroEditorApp` still composes an assetless
Scene service; this change does not claim that the application has configured a
cook provider or target. Adopting this host adapter there requires the real
producer/cook entry-point routing, rather than inventing another content
store or application-local fallback in this runtime consumer.

### Navigation Bake Operation And Publication

[ADR-106](../../adr/106-navigation-bake-ownership-transaction-and-cache.md)
makes one application-owned `NavigationBakeService` the admission and lifetime
authority for Editor, CLI, MCP, play and release-cook requests. Presentation
adapters submit typed project/definition/scope/profile/target requests, observe the
shared `OperationStore` and request cooperative cancellation. A panel, transport
session or private builder never owns the accepted operation.

Each attempt pins the complete ADR-105 immutable input and computes a canonical
fingerprint before cache/build work. Requests coalesce by project, definition,
scope, grounded profile set and target/profile: identical fingerprints join; a
different request supersedes the active or one bounded pending successor. Only the
latest request generation may cross the final adoption barrier. Tile/profile jobs
use Foundation `JobSystem` and bounded host-owned memory/output writers; the
provider creates no scheduler, cache or publication path.

Navigation uses a versioned dependency-aware cache key covering definition/Scene/
contributor/geometry digests, project and schema revisions, grounded semantic
tables, coordinate/tile/build policy, catalog/cooker/provider fingerprints,
target/profile and payload/envelope formats. Cache hits receive the same validation
as fresh output and do not become active merely by existing.

Unique same-filesystem staging plus a process resource lease and Platform
`ExclusiveFileLock` serialize every writer to one canonical publication key across
Editor/CLI/CI processes. The operation assembles and verifies a complete immutable
generation, then atomically replaces `current.json` last. Failure, cancellation,
timeout, supersession or crash before that point preserves the prior generation.
Recovery validates the current pointer or an explicit successful receipt; it never
selects the newest directory. Accepted operations end exactly `Succeeded`,
`Failed`, `Cancelled`, `Superseded` or `TimedOut`, with the latter two projected to
the shared operation model using typed causes.

### NavMesh Data

The runtime NavMesh is a compact data structure:

```cpp
struct NavMeshData {
    std::vector<NavMeshVertex>  vertices;
    std::vector<NavMeshPoly>    polygons;
    std::vector<NavMeshLink>    offMeshLinks;     // jump, ladder, teleport
    NavMeshTileGrid             tileGrid;
    NavMeshQueryFilter          defaultFilter;
};
```

NavMesh tile requests are driven by active-agent demand, but cell residency remains
World Streaming policy as defined above; nearby agents do not authorize a second loader.

### Area And Query-Filter Registry

Authored navigation areas and reusable query filters use stable non-zero identities;
array order, display names and localized labels are never identity. Project and
package contributions enter one typed registry and are resolved in canonical identity
order. A duplicate area, filter or per-filter area override is a conflict rather than
an input-order precedence rule.

Every base and overridden traversal cost is finite and non-negative before registry
activation. An empty include mask means all areas, while matching exclusion flags
always win. Exact unknown area and filter identities return typed errors and never
silently select a default descriptor. Provider-native area flags remain private to
the selected backend and are translated from these Horo-owned policies.

## Pathfinding

### A* With NavMesh

Pathfinding uses A* on the NavMesh polygon graph:

```cpp
struct PathfindingRequest {
    NavigationWorldId             world;
    NavigationGeneration           topology;
    WorldCoordinate64              start;
    WorldCoordinate64              end;
    NavigationFilterId             filter;
    CoveragePolicy                 coveragePolicy; // RequireComplete or AllowPartial
    QueryLimits                    limits;        // bounded expansions and output points
    CancellationToken              cancelToken;
};

struct PathfindingResult {
    std::vector<WorldCoordinate64> waypoints;
    PathfindingStatus              status;      // Reachable, Partial, Unreachable, BudgetExceeded
    PathStopReason                 stopReason;  // why the frontier stopped
    WorldCoordinate64              stopPosition;
    float                          pathCost;
    float                          pathLength;
    NavigationGeneration            sourceGeneration;
};
```

- `NavigationFilterId` resolves through the immutable area/filter registry; exclusion wins and every base or override cost must be finite and non-negative before search.
- A* orders equal-cost work by canonical polygon identity and admits no more than the declared node/open-set bound.
- Path straightening (string pulling) produces a compact waypoint list
- `RequireComplete` reports `Unreachable` or `BudgetExceeded` without pretending a prefix is complete; `AllowPartial` reports a bounded prefix with the exact stop reason, stop position and source generation.
- Cancellation remains a typed terminal outcome and never publishes a path.
- Pathfinding requests are asynchronous and can be cancelled

### Hierarchical Pathfinding

For large worlds, hierarchical pathfinding is used:

- High-level graph connects NavMesh tiles
- Coarse path through tiles is found first
- Fine path within each tile is computed lazily as the agent moves
- High-level graph is regenerated when streaming loads or unloads tiles

## Dynamic Obstacles

[ADR-108](../../adr/108-dynamic-overlay-carving-and-tile-rebuild-policy.md)
separates local avoidance, logical blocker/link/modifier overlays, optional
`DynamicTileCarving`, optional `RuntimeGroundedTileRebuild`, authored recook and
World Streaming tile transactions. These mechanisms are not fallbacks with
equivalent authority: cooked `NavMeshData` is immutable, and every runtime topology
change stages and atomically publishes a new ADR-107 combined generation.

Moving navigation agents use path following plus bounded local avoidance/safe
velocity; Character/Physics owns movement. They are never carved per transform.
Large moving bodies and newly added simple blockers publish a conservative logical
overlay first. Normal doors use stable `NavigationLinkId` gate state and an optional
threshold blocker. Declared modifiers use typed overlay/filter revisions rather
than direct polygon/provider-flag writes.

When `DynamicTileCarving` and retained admitted tile layers are available, supported
finite box/cylinder blockers may produce a detached affected-tile candidate. Missing
capability/layers or unsupported shapes leave the conservative overlay visible and
return a typed disposition. Removing a blocker restores only topology represented
by the retained base layers.

Arbitrary terrain, destruction or new-static-geometry changes require ADR-106
authored recook, or a separately composed `RuntimeGroundedTileRebuild` capability
over an immutable authoritative geometry snapshot. That runtime capability is not
in the 1.0 baseline and its output remains transient; it cannot update Asset
Registry, cook cache, `current.json` or Scene source. Streamed geometry installs/
removes already cooked cell tiles only through World Streaming.

`PrepareRuntimeNavigationTileRebuild` gives an opt-in host an owned detached
candidate built from its exact predecessor tile closure, pinned post-change
source snapshot and explicit builder and query materializer. It recomputes
halo-aware tile dependencies, shares unchanged tiles and builds changed tiles
under caller budgets. Publication consumes the candidate at the owner safe
point and checks the Scene, topology, sources, overlay, origin and world change
authority before swapping the complete provider. Readers pin the predecessor
until their leases drain. Every retained off-mesh link requires reprojection
and fresh clearance evidence. Matching grounded tile dependencies do not encode
clearance along the traversal. Hosts rebuilding a linked closure must supply a
projector or keep the predecessor active when preparation returns
`OperationUnsupported`. Product hosts still own capture, scheduling, capability
admission and blocker retirement.

`NavigationRuntimeRebuildJobs` adds one owner-lane job slot per composed
rebuild owner. Its background CPU job owns the source, tile and provider pins
without borrowing the live Scene. The owner retains admission until it consumes
the terminal result and withdraws any unpublished candidate on cancellation.
Taking a result hands it back for owner-lane publication.
The candidate exposes its retained tile and provider reservation for Scene
admission. Its provider factory reports measured storage independently of the
remaining preparation budget, and over-budget results fail before publication.

A non-streamed asset Scene can opt into rebuild adoption by retaining the exact
selected portable closure. The structural transaction verifies the predecessor
tile identities, profile and live command fence. The resulting provider and
portable tiles charge the existing Scene accounting, including predecessor
leases. The Scene swaps the closure with its topology and refunds rejected
stages. Runtime tile bytes stay outside the asset cache and cooked provenance.

```cpp
struct DynamicObstacle {
    WorldCoordinate64  center;
    float              radius;
    float              height;
    bool               isMoving;
    ObstaclePriority   priority;
};
```

Adding/closing a blocker targets the next eligible `NavIntentCommit` and fails
closed before asynchronous carve/rebuild work. Opening new reachability waits for a
validated gate/topology generation. Overlay, carving, rebuild, recook and residency
each have separate queue/work/memory/staging/retired budgets and typed outcomes;
graphics tiers never choose them. Paths intersecting a changed dependency are
invalidated and re-requested under ADR-107 consistency policy.

NAV-005.3 exposes the provider-neutral logical blocker overlay over an immutable
`NavigationDynamicRegistrySnapshot`, not as a mutable copy of cooked tiles. The
topology owner supplies each stable authored `SurfaceId`, exact world/topology
generation, and finite extent in the
canonical Scene-local metre frame already used by grounded surface/profile bake
partitions. Bounded projection preserves enabled box/cylinder shapes and layer
facts per surface, clips conservative footprints to its extent, and carries the
exact Scene binding and dynamic publication revision even when empty. Bounded
surface-constrained segment probes report surface identity and revision even when
clear; cross-surface paths must be split by topology ownership. Character/Physics remains
the final collision authority. The owner can project old/new obstacle bounds
into complete surface-keyed, identity-ordered changed regions, including surfaces
crossed by a conservative swept move even when neither endpoint shape occupies
them, before invalidating
intersecting held paths. A held path without exact evidence of independence is
still invalidated by `NavigationPathPolicy` when the obstacle revision advances.
Insufficient caller output capacity fails without a partial region list or surface
projection. Multiple generation-safe motion updates to one
active obstacle coalesce latest-wins in one staged command within the declared
64-update bound; stale or excess input is rejected, and one safe-point commit
advances the immutable revision once. This adds a NavigationRuntime-owned public
header and target-private implementation, with no new backend dependency or
change to the cooked NavMesh artifact format.

The NavigationRuntime-owned `NavigationTraversalCatalog` gives each authored
link incarnation in a published Scene topology one capacity owner. The World
record admits one catalog at a time. A replacement catalog receives a distinct
generation, so retained grants and retirement requests cannot affect it. It admits
only exact live agents from the bound registry and resolves each link's allowed
profiles and action from host-prepared descriptors. At the owner safe point a
gate reports available, at capacity, or retired before granting a reservation.
Requests from other agents or obsolete generations cannot advance its clock.
The fixed owner advances
entry and execution, expires deadlines, and cancels work on agent or link
retirement. Terminal receipts release link capacity immediately and remain
available for one read within the configured receipt bound. A host retires a
gate before destroying or disabling it, and retains the catalog while its
movement controllers use it. Ground-only callers retain their existing factory
call syntax. Rebuild clients for the additive movement intent field and handle
the active `Traversing` state when composing a traversal action owner.

## AI Perception

### Gameplay Truth vs Presentation Separation

The AI perception subsystem is an authoritative simulation component owned by
`PerceptionManager` in `SceneRuntime`. It evaluates what AI agents detect and
remember entirely within the simulation layer.

```text
+--------------------------------------------------------------------------+
|                            SIMULATION LAYER                              |
|                                                                          |
|  Gameplay Systems / Emitters               Perception Subsystem          |
|  +-------------------------+ StimulusEvent +--------------------------+  |
|  | Weapon / Footstep /     |-------------->| PerceptionManager        |  |
|  | Health / Scene Emitter  | (Typed Data)  | - Sense Registries       |  |
|  +-------------------------+               | - Time-Sliced Schedulers |  |
|                                            +--------------------------+  |
|                                                          |               |
|                                                          v               |
|                                            +--------------------------+  |
|                                            | Agent Perception Memory  |  |
|                                            | - Bounded Tracked Targets|  |
|                                            | - Linear Decay / State   |  |
|                                            +--------------------------+  |
|                                                          | (Observer)    |
+----------------------------------------------------------|---------------+
                                                           |
                                                           v
+--------------------------------------------------------------------------+
|                           PRESENTATION LAYER                             |
|                                                                          |
|  Debug & Editor Visualizers                Audio & VFX Presentation      |
|  +-------------------------+               +--------------------------+  |
|  | Vision Cones / Hearing  |<--------------| Sensory Alert Cues       |  |
|  | Sensed Stimuli Overlay  |  (Read-Only)  | Dynamic Music Triggers   |  |
|  +-------------------------+               +--------------------------+  |
+--------------------------------------------------------------------------+
```

1. **Strict Presentation Independence**:
   - Perception **NEVER** scrapes render viewports, GPU depth buffers, pixel
     occlusion culling buffers, or audio mixer voice buffers for gameplay truth.
   - Headless servers, automated continuous integration tests, and dedicated
     server processes execute full perception logic without any graphics context,
     GPU, display, or audio mixer initialized.
2. **Typed Stimulus Transmission**:
   - Gameplay systems emit strongly typed data structures rather than inspecting
     presentation state.
3. **Unidirectional Presentation Observation**:
   - Debug overlays, editor gizmos, gameplay HUDs, and adaptive audio layers may
     observe perception state for visualization or audio cues, but presentation
     never mutates or feeds back into perception truth.

### Senses, Authorities, And Query Seams

Sense implementations, typed stimulus payloads, and listener configurations are
composed through the immutable `PerceptionDescriptorRegistry` contract before a
`SceneRuntime` begins sensing work. `SenseTypeId`, `StimulusTypeId`, and
`PerceptionListenerTypeId` are the only save/wire identities; localized display
names and contribution order never determine identity. Native, script, and package
origins carry a stable `PerceptionProviderId` plus a non-zero descriptor version.
Duplicate identities conflict across all origins instead of introducing implicit
source precedence.

Custom spatial provider execution uses `Horo/AI/PerceptionSenseProvider.h`, owned
by `HoroEngine::AI`. `PerceptionSenseGeneration` captures inert contracts and the
actual native executable owner's revocable admission alias. Capture never invokes
a factory. The host admits the exact registry listener, descriptor versions and
capabilities before constructing one agent/listener-bound instance. Copied source
locations and origin labels are diagnostic metadata, never executable authority.
Native and verified package roles acquire the same generation through their
actual module host. Retirement closes admission before image unload; an instance
pins that image until its module-owned destroy callback has returned on the owner
thread. No callback may survive solely through a copied function pointer.
Deferred activation stages recipient instances outside the live AI population.
It rejects nested activation and revalidates the Scene, spatial publication, and
provider generation before publishing the complete set.
During a synchronous poll, retirement revokes admission immediately and defers
destruction of the selected provider until its active callback returns.
A nested call cannot advance the active Scene sensing tick.

Providers receive bounded frozen candidate identities and canonical positions.
They return only binary outcomes indexed into that invocation's candidate set;
they receive no Scene, blackboard, command or event capability. Built-in sense and
stimulus identities are reserved, so this extension cannot forge Gameplay hearing,
damage or team authority. Output indices must be unique and ascending. Exceptions,
invalid output and declared-work overruns quarantine only the offending instance;
original typed provider failures remain visible. Agent/global allowances reserve
the full declared provider and validation cost before callbacks, charging an
aliased allowance once. Native callback compliance is part of the admitted native
module contract; source metadata cannot sandbox arbitrary native machine code.

`Horo/AI/PerceptionSenseScene.h` belongs to `AISceneIntegration`. Its owner-only
`RunPerceptionSenseAtSensePoll` gathers from the actual current spatial owner,
charges a bounded query unit, and revalidates the publication lease and every
entity generation after the provider returns. All outcomes stage into a private
memory candidate before replacing agent memory. Truncation and omitted candidates
are unknown evidence, not sensing loss. Blackboard projection remains a separate
`BlackboardSync` transaction under the existing declared-key projection contract.
This adapter is a composition seam; a host must explicitly dispatch it at the
named phase. Native/package registration alone does not prove product dispatch.

The configured headless authority can opt in with an already admitted native
generation, explicit spatial positions and layer/radius policy, and bounded
memory and work policy. Initial Scene and prefab admission stage the instances
against the same spatial publication before making either owner visible. The
fixed host polls the current publication before decisions and gameplay. Retrying
the same tick preserves the first result without replaying native callbacks.
Aggregate rejection discards detached instances. Despawn revokes the retired
agent before destroying its instances. The same structural publication removes
retired subject and emitter generations from surviving agents' memory, so those
records cannot consume capacity before the next native sense pass. In a Scene
with an installed AI structural participant, ordinary authored agent creation
and retirement use the same owner transaction and reserve identity before
subsequent prefab admission. This scope
covers custom spatial observations and
keeps Gameplay-event admission and blackboard projection in their existing
owners. Canonical AI restore is unavailable for this opt-in until the restore
transaction can stage fresh sensing instances and the paired endpoint publication.

A headless project capture may explicitly read a bounded Perception policy from
the project source boundary. Its schema 1 record selects the full cooked Scene
asset ID and revision, an absolute signed-millimeter world origin, and controller
IDs with stable listener/sense selectors and endpoint layers/masks. Provider and
stimulus declarations still come from the admitted frozen registry. Scene position
evidence composes the available current or prospective entity hierarchy in
canonical local meters and adds the explicit origin after millimeter quantization.
During structural preparation the Scene owner supplies a borrowed lookup for
the detached hierarchy. Project Perception uses it for all parent transforms,
including transform-only parents in the same streamed cell. The lookup carries
no mutation authority and expires when preparation returns. Missing ancestry
or a mismatched Scene revision denies capture. Existing structural participants
can keep implementing `Prepare`. Participants that need detached ancestors
override `PrepareWithHierarchy`. Host binaries rebuild against Scene structural
participant contract version 6.

Standalone terminal launches can add `--game-perception-policy <project-relative path>`
to the existing explicit native cooked controller selection. The policy uses schema
2 and adds a `native` object with `listeners` (stable `id` and registered `sense`),
`radiusMillimeters`, `visibleLayers`, and `workUnitsPerTick`. The host grants
only its spatial candidate capability and uses the canonical fixed-tick memory
policy. The same prepared gameplay image supplies inert sense/stimulus contracts
for registry admission, then issues the callable generation after real module
startup on the already paired Scene. A listener cannot name an unregistered
sense, and an insufficient aggregate allowance fails startup before exposing the
world. A project can explicitly opt into `"scheduling": "rotateUnderBudget"`
in `native`. That mode admits an oversubscribed population if each individual
listener fits the Scene limit. The owner rotates service across agent slots and
across each agent's listeners. If the first ready listener cannot fit in the
remaining allowance, cheaper listeners can use the remainder while the deferred
listener keeps priority on the agent's next turn. Deferred listeners keep their prior observations
subject to normal expiry and source retirement. Connected hosts receive no native
Perception grant.

Schema 3 adds explicit filtering to the same native policy. Each controller
declares a `filter` with `team` (zero means unaligned), `visibility`
(`everyone`, `teamOnly` or `hidden`), `teamFilter` (`any`, `same` or
`different`), a unique `affiliations` list of `friendly`, `neutral` or
`hostile`, and up to eight nonzero `customAffiliations` IDs. The root
`relationships` list holds up to 64 directional `listenerTeam` and
`sourceTeam` pairs. Each row declares an `affiliation` and a `customId`.
Only the `custom` affiliation requires a nonzero ID. Duplicate pairs and
ambiguous project/host relationship authority fail admission before sensing.
Editor Play and headless use the same validated policy for activation,
structural endpoint changes and fixed-tick position publication. Schemas 1
and 2 keep their existing defaults.

A schema 2 or 3 controller may add a nonempty `decisionWatches` array. Each entry
names a cooked Decision `node` and a `listener` already declared by the same
controller. For example, `"decisionWatches": [{"node": 2, "listener": 91}]`
selects event-only evaluation for that controller in Editor Play and
authoritative headless sessions. Scene admission checks both identities before
creating the Decision executor. The graph wakes on watched Perception changes,
including retirement of an observed source in a committed Scene update. It also
wakes on committed Blackboard dependencies, accepted task continuation events,
and the next fixed deadline of an active service or time limit.
The sensing window advances memory even when another recipient uses the entire
provider budget. Watched facts that expire in that window wake Decision in the
same tick, independently of Blackboard projection or inspector reads.
Other controllers retain their fixed-tick cadence. In Editor Play and headless
product launch, an explicit `settings.ai.scheduler.mode` must be `bestEffort`
when the project declares these watches. If omitted, the watches select the
mode. Authored scheduler and Perception limits and development grants still
apply.
Deterministic headless replay requires its regular fixed-tick scheduling policy.

A schema 2 or 3 controller may also select a paired collection projection with
`"blackboardProjection": {"sources": 14, "positions": 15}`.
Both keys must be writable collections with EntityReference and WorldCoordinate
elements respectively. Scene admission checks their types and capacities
before creating sense instances. Editor Play and authoritative headless
publish both keys in one BlackboardSync commit after sensing and before
Decision. The projected prefix uses memory order and the smaller collection
capacity. The Agent inspector reports omitted observations for that batch.
The full memory snapshot keeps its raw observations. A spatial authorization
renewal with unchanged values refreshes reads without waking the Decision.

An explicitly composed Gameplay event feed can deliver hearing, damage, contact,
and team observations to declared listeners during the same Scene sensing phase.
Project Perception policy resolves those built-in listeners without a native
provider registration. The host still owns committed event production and exact
recipient disclosure. Invalid, stale, and filtered deliveries for a declared
recipient are counted in its Agent inspection snapshot for that sensing tick.
Superseded hearing records are coalesced without increasing the rejected count.
A feed failure prevents that recipient's event batch from publishing to memory.

Local Perception qualification uses the deterministic "Clustered Perception
bursts" case in HoroAITests. The fixture publishes 8,192 sources across 32
separated clusters and queries them from 512 listeners. It checks the stable
128-candidate prefix, examined leaves, zero worker allocations, and query
revocation after teardown. The mixed Gameplay sensing window in the same
target exercises hearing, damage, contact, team, capacity, expiry, and
retirement. With native Physics enabled, HoroAISightTests adds occlusion,
ray-budget, and late completion checks. The scale fixture reports elapsed
time separately from its deterministic work and memory assertions.

The native public capture path rejects Script origins. The private VM admission
path is available only to `Gameplay::LuaPerceptionSenseProgram`, which uses the
existing Lua sandbox and allocator with a bounded instruction hook. Its callback
tier forbids Lua allocation and accepts only scalar integer positions, returning
boolean/nil outcomes; it exposes no mutation, filesystem, clock, logging or random
capability. The entire evaluation shares one instruction allowance. VM/source
creation occurs at activation and each instance has its own enforced memory
ceiling. Actual executable-parent revocation is mandatory; a Script label or
unrelated decision-node lease is insufficient. The package host compiles only
verified declared script bytes and retains its selected native perception parent.

Registry capture resolves every listener against the identity-sorted sense and
stimulus sets and against product-supplied, backend-neutral capability bits. A
missing dependency, incompatible declared version interval, or capability rejects
a required listener. The same condition
records a typed unavailable state for an optional listener without disabling
unrelated listeners. The captured registry owns all descriptor data and exposes
only const spans, so a sensing job may borrow one frozen snapshot for its full
bounded execution window. Descriptor capture is inert: it does not install
services, select a backend, or touch ambient runtime state.

`Horo/AI/PerceptionSpatialBroadphase.h` provides the Scene-integrated candidate
slice. After a structural commit, the owner projects only declared listener and
source entities into canonical global positions, layer bits, affiliation keys,
and typed sense sets. It validates exact scene/entity generations and bounded
population, builds a spatial hierarchy privately, then atomically publishes a
shared immutable revision. Failed capture leaves the previous publication intact.
Workers borrow that value snapshot without a Scene pointer, callback, allocation,
rendering dependency, or live entity traversal. Bounded radius queries prune
spatial nodes, apply sense/layer/affiliation filters, and return candidates in
stable entity-identity order with explicit truncation. A retained old snapshot is
historical data only; new dispatch after spawn/despawn must use the next
post-commit publication. Detailed sight/occlusion and sense scheduling remain
separate Perception/Physics responsibilities.

The concrete `HoroEngine::AISightIntegration` target owns the scheduled sight
kernel in `Horo/AI/PerceptionSight.h`. It depends on `AISceneIntegration` and
canonical, backend-neutral `Physics`; core `HoroAI` acquires no Physics dependency.
The host owns one `PerceptionSight` per listener/configuration lifetime and calls
`Begin` with the current candidate snapshot, explicit Physics capability, local
origin, scene generation, completed tick and publication revision. The kernel
reads the frozen listener position from that same snapshot, expands broadphase
range for bounded eye/aim offsets, then applies inclusive radius, cone and height
tests before admitting an owned canonical LOS batch. Sight's occlusion channel
contains blockers rather than target colliders; non-blocking overlap hits cannot
hide a farther blocker. No native solver type or backend discovery is exposed.

All listeners in a fixed tick share the host's remaining LOS allowance. Admission
charges successful rays only. Candidate truncation, query truncation and exhausted
budgets remain explicit unknown evidence: they neither establish occlusion nor
advance gain/loss confirmations. Results describe the returned candidate set;
omitted candidates are not confirmed misses. History and work arrays are fixed at
128 candidates/rays, with 32 Physics hits per ray and a 4096-hit aggregate ceiling.
The canonical Physics capability constructs its existing owned command/completion
storage once per admitted sensing window; idle, history and successful polling
paths allocate no sight storage. Typed failure construction may allocate diagnostics.

Physics processes batches on its owner lane before the next tick/publication.
Sight validates the live Physics publication before confirming coincident
source visibility, even when the confirmation needs no ray.
`Poll` validates current Scene/listener/source incarnations, candidate revision,
Physics world/capability identity, scene generation, completed tick and publication
before committing visibility. Every completion entry validates hit counts, filter
and broadphase evidence, world identities, geometry and ordering; malformed or
failed batches close terminally without admitting empty hits as visibility.
Consecutive confirmed samples drive configured gain/loss hysteresis; repeated
polls cannot advance it. The listener must lie within 1024 meters per axis of the
explicit Physics origin. Global millimeter separations are computed before float
conversion, including near signed-64-bit global limits.

Policy changes, listener replacement, disable and unload call `Reset` at the
sensing safe point, canceling outstanding work and clearing history. Destruction
also cancels; retained batch state never retains a Scene or native Physics world.
The kernel stages copied sight observations only; blackboard synchronization,
multi-sense scheduling and product host composition retain their existing owners.

Migration: hosts opting into sight link `HoroEngine::AISightIntegration`, bind the
visibility channel and canonical capability, supply the exact current Physics
publication to every poll, and reset before policy/lifecycle changes. Existing
broadphase callers remain source-compatible; the additive `ListenerPosition`
accessor removes a competing host-supplied listener-position authority. Generated
AI/Scene/sight public-header consumers and `HoroAISightTests` cover this boundary.

### Typed Perception Filtering And Authorized Publication

`Horo/AI/PerceptionFiltering.h` defines bounded Gameplay-owned team identities,
directional Friendly/Neutral/Hostile/Custom relationships, exact custom-affiliation
allowlists, listener/source layers and mutual masks, and Everyone/TeamOnly/Hidden
Gameplay disclosure. Zero teams are unaligned; two unaligned endpoints are never
same-team. Default relationships are Friendly for the same non-zero team, Neutral
when either endpoint is unaligned, and Hostile otherwise. Up to 64 unique ordered
team-pair overrides supply Gameplay's explicit relationship policy. Custom
relationships require a non-zero exact identity admitted by the listener; they do
not inherit ordinary affiliation permission. TeamOnly requires the same non-zero
team. Gameplay visibility is simulation truth, independent of render culling.

The Scene owner publishes complete endpoint facts and relationship policy through
`PerceptionSpatialBroadphase::Publish` at the sensing/structural safe point. Source
`layers` remains the canonical source layer field; listener typed filter facts own
listener layers and mask. Existing query `visibleLayers` and Same/Different legacy
affiliation restrictions are additional narrowing predicates, never permission
that bypasses typed policy. Validation rejects unknown enums, duplicate identities,
malformed custom relationships and excessive capacities before replacing Current.
One successful publication carries one increasing revision; failed publication
preserves the complete previous snapshot. Policy changes close outstanding sensing
windows before new dispatch. Historical snapshot leases are not current permission. Replaced spatial queries return typed stale rather than new candidates.

The actual sight broadphase filters before range/cone/LOS work and budget admission.
`Poll` discards the entire copied observation payload when its candidate publication
is revoked. `StagePerceptionSightAtSensePoll` validates the current revision,
source generations and the same typed policy before staging confirmed sight facts
into memory. Unknown sight evidence never creates a new observation or confirmed
loss. Gameplay event capture now requires the live broadphase owner; replacement
revokes retained windows. Delivery checks subject and, for Team events, sender
policy independently, in addition to the producer's explicit delivery permission,
network authority, descriptor and generation admission.
Each captured event batch also expires when the Scene structurally changes.
Hosts reacquire a current Scene view and open a fresh sensing window after a
streaming commit, even if the previous batch's specific entities survived.

`PerceptionPublication` in `HoroAISceneIntegration` supplies the bounded
BlackboardSync boundary for staged memory. It revalidates every remembered subject
and provenance against the latest policy before constructing source and last-known
position collections, commits both keys in one existing blackboard transaction,
and exposes the matching revisioned debug value. No live target position is read.
Denied entries leave no source or position in either output, including inactive
array tails. The current collection contract supports at most 16 admitted records;
larger allowed sets or insufficient schema capacity fail without partial publication.
Derived collection writes carry the exact spatial publication's process-local
`BlackboardValueAuthorization`. Only after every proposed policy and endpoint is
validated and its complete storage built, the owner permanently revokes the old
lease before its non-failing Current replacement. Every ordinary blackboard
Snapshot.Read, including retained snapshots, checks that key's lease and returns
typed stale after revocation. Accepted policy changes followed by capacity/type/
write failure therefore cannot expose old denied facts through ordinary readers.
Other unleased keys retain their usual read behavior. Rejected policy proposals
never revoke the old lease, preserving the genuinely valid old publication.
Hosts choose a memory profile of at most 16 for this projection. Each listener owns
one prepared publisher. All senses stage their observations in the same listener
memory before BlackboardSync, where the publisher coalesces the changes into a
single revisioned transaction. Preparation rejects incompatible projection keys
before sensing. A recursive sync cannot mutate memory because it must first open
a blackboard write batch while the original notification is still active.

Debug reads require current Scene, filter and blackboard fences. After policy
replacement, entity recycling, blackboard replacement/teardown or another blackboard
commit, an old debug publication is stale. Repeated identical tick/filter commits
are idempotent. A changed policy at the same tick publishes one new result and
replaces both collections, including clearing previously allowed values. Reset
revokes stored debug state at disable/unload. Read copies remain historical values.
The publisher does not borrow a Scene or blackboard beyond a synchronous call.
The policy owner revokes on destruction as well as replacement. Permission cells
retain no Scene/blackboard/publisher pointer. Owner-thread revocation is monotonic;
worker checks use an atomic acquire read paired with owner release revocation.
The atomic protects permission only, never value mutation. Reads linearize at the
permission check; hosts still close/join old sensing windows at the safe point.

Read-authorized derived values never enter canonical data. Scene capture copies schema
defaults for both declared Perception projection keys when they carry the exact lease
installed by the Scene's last successful projection commit. This applies to revoked
leases while they remain on the Blackboard. Save and replay use the same detached
canonical model. Capture preserves other durable values and leaves the live values,
leases, Blackboard revision, and observers untouched. A restored Scene recomputes
the projection from newly admitted sensing facts.

Standalone `CaptureCanonical` and the Scene aggregate both reject any read-authorized
key outside this exact projection. A host that needs to capture other derived data
must first stage lease-free default writes for those keys in `BlackboardSync`. Schema
replacement carries matching leases, and reset clears derived values and their leases
together. Ordinary unleased blackboards retain their existing canonical layout.

Migration: Gameplay event hosts pass their Scene's filter owner to Capture and
project all declared event listeners, subjects and provenance senders with enabled
sense sets. Sight hosts stage completed observations with the current publication,
then invoke PublishAtBlackboardSync after all senses have staged. C++ integrations
must rebuild and replace direct PerceptionPublication construction with
PrepareAtSafePoint, passing the live listener, blackboard and distinct writable
EntityReference and WorldCoordinate collection keys at composition. Both keys need
the admitted profile capacity. Reprepare after schema or instance replacement.
Generated public-header consumers and AI/sight regressions
cover the added core policy and integration boundary; no native/backend dependency
is added to HoroAI.

Every built-in sense has an explicit authority, timing owner, and underlying
query seam:

| Sense | Timing Owner / Model | Authority & Source | Query Seam | Purpose |
|---|---|---|---|---|
| **Sight** | Periodic time-sliced (`PerceptionManager` tick) | `PerceptionManager` + `PhysicsWorld` | `PhysicsWorld::Raycast` / `Sweep` for LOS occlusion; `SceneRuntime` spatial index for candidates | Visual detection within FOV cone, peripheral angle, and sight radius |
| **Hearing** | Bounded drain of committed Gameplay sound facts at the admitted sensing window | Authoritative Gameplay producer through `Gameplay::PerceptionEventSource` | Producer-admitted attenuation/occlusion evidence and exact source/recipient generations; no Audio-renderer queue authority | Acoustic detection of footsteps, gunshots, explosions, and environmental noise |
| **Damage** | Event-driven (immediate on hit) | `HealthSystem` / `CombatSystem` | Direct gameplay event carrying instigator entity, damage amount, and hit direction | Detection of inflicted harm, alerting agent to attacker identity/direction |
| **Touch** | Event-driven (fixed physics tick) | `PhysicsWorld` collision dispatcher | Contact manifolds and trigger overlap events | Immediate awareness of physical contact, collisions, and proximity penetration |
| **Team** | Event-driven, after Gameplay authorizes one delivery | Gameplay/squad system | Exact recipient, sender and subject generations plus disclosure and perception-filter admission | Transient per-agent memory of an already delivered message |

```cpp
enum class AISense : uint8_t {
    Sight     = 1 << 0,
    Hearing   = 1 << 1,
    Damage    = 1 << 2,
    Touch     = 1 << 3,
    Team      = 1 << 4,
};

struct SightStimulus {
    EntityId        targetEntity;
    WorldCoordinate position;
    float           visualStrength;
};

struct HearingStimulus {
    EntityId        emitterEntity;
    WorldCoordinate position;
    float           loudness;
    uint32_t        soundTag;
};

struct DamageStimulus {
    EntityId        instigatorEntity;
    WorldCoordinate hitLocation;
    float           damageAmount;
    uint32_t        damageType;
};

struct TouchStimulus {
    EntityId        otherEntity;
    WorldCoordinate contactPoint;
    Vector3         contactNormal;
};

struct TeamStimulus {
    EntityId        sourceTeammate;
    EntityId        targetEntity;
    WorldCoordinate lastKnownPosition;
    uint32_t        alertLevel;
};

struct StimulusEvent {
    AISense         sense;
    EntityId        sourceEntity;
    WorldCoordinate location;
    float           intensity;
    float           expirationTime;
};
```

1. **Physics Query Seam**:
   - Line-of-sight (LOS) occlusion checks execute against `PhysicsWorld` using
     dedicated query channels (`CollisionChannel::Visibility` / `SightOcclusion`).
   - LOS queries are read-only and operate against physics spatial acceleration
     structures without mutating collision state.
2. **Scene Spatial Seam**:
   - Candidate emitter gathering queries a scene-scoped spatial acceleration
     snapshot (BVH) projected from `SceneRuntime`'s declared perception participants
     after its structural safe point. The integration index is a derived cache, not
     a second Scene entity authority. It discovers potential emitters within
     sensory range before detailed LOS physics traces, avoiding all-entity scans
     per listener; a future shared Scene spatial index may supply the same seam.
3. **Team Dispatch Split**:
   - Gameplay/squad systems own team membership, communication topology, recipient
     selection, delivery permission, network disclosure and durable squad knowledge.
   - The host-composed `Gameplay::PerceptionEventSource` copies a bounded batch of
     committed producer deliveries and their exact recipient/filter decisions.
     It obtains the world role from the live `NetworkModeComposition`, never an
     event field, and admits only Standalone or AuthorityServer worlds under
     ADR-022. Every delivery revalidates that host role, the active AI publication,
     the recipient's Perception capability, and current source/sender generations.
     AI and RuntimeScene incarnations remain separate domains. Only this source
     can create the synchronous proof used by `RouteGameplayPerceptionEvent`.
     Neither the source nor the route discovers teammates or relays memory.
   - Memory retains only transient position and weak, generation-fenced subject
     and sender provenance. The source system remains read-only to senses.

The value records and route belong to `HoroAI`; the host adapter belongs to the
separate `HoroGameplayPerceptionIntegration` target, depending one-way on
`HoroAISceneIntegration` and `HoroNetworkRuntime`. Its bounded capture allocates
only for the owned producer batch; delivery does not allocate or invoke source
system callbacks. Borrowed Scene, AI, host and registry owners outlive the sensing
window, which must close before replacement or teardown. Producer filters are
frozen for that window; policy changes close it and capture a new producer batch.
Durable squad knowledge never enters this adapter or its transient memories.

Migration: `AIPerceptionMemory::Observe` remains available for sight and other
sense kernels, including the custom spatial Scene adapter. It rejects
the built-in Team/Team and Hearing/Sound identities. Committed Gameplay team and
sound deliveries use `RouteGameplayPerceptionEvent`, which alone accesses the
private `ObserveAdmitted` boundary after validating its captured delivery proof.
A copied observation or an Audio playback event cannot supply that proof.
For each hearing source and listener at one simulation tick, the captured batch
selects the newest admissible emission. Later producer entries break ties.
Delivery order and rejected or expired entries do not change the selected sound.
The Scene sensing pass publishes each winner once at its position in the batch,
so superseded records cannot evict observations from other sources.
Scene hosts with an authoritative Gameplay producer can pass the captured
source's `Feed()` to `PollPerceptionAtSensePoll`. The same Scene and spatial
owner admit only addressed, registered hearing listeners. The feed is borrowed
for that poll, before Blackboard publication and the Decision phase. Hearing
listeners use this event path without a per-agent native provider instance.
An application-owned `GameplayHearingPublisher` stages a bounded batch of
producer-approved listener deliveries during the actual fixed attempt. Only the
same scheduler's commit evidence promotes the batch. The immediately following
sensing tick can borrow it without draining or exposing uncommitted Gameplay
outcomes. Producer filtering remains explicit and Audio is not required.
Hosts that count fixed steps per Scene can stage against that local step.
The committed batch targets the next Scene sensing step, while the actual host
scheduler still owns publication and rollback.
An authored project can select built-in Hearing (`sense` 2) in its existing
Perception listener declarations. The shared Editor Play and headless project
registry supply the Hearing/Sound descriptors whenever a listener selects them.
Native modules retain ownership of their custom senses and cannot supply the
reserved Hearing or Sound descriptor. Registering a listener creates no sound
events. An authoritative Gameplay producer still supplies the sensing feed.
Editor Play supplies its admitted descriptor registry to an explicitly selected
producer. The producer supplies location, intensity, radius, tags, source
identity and lifetime, and decides which listeners may receive each sound.
The engine checks the committed source and listener generations, the Scene's
disclosure rules and the supplied radius. A bridge with an explicit attenuation
or occlusion policy can submit the adjusted sound or reject the delivery before
publication. Audio playback and mixer settings have no effect on this path.
Health/combat and squad producer systems and
a complete PerceptionManager do not yet exist in this checkout; this integration
consumes their typed committed output at the explicit host boundary, without
implementing gameplay communication, topology or network transport.

### Update Policies And Time-Sliced Budgets

Perception uses a hybrid execution model balancing immediate reactivity and
bounded compute cost:

1. **Hybrid Execution Model**:
   - **Event-Driven Inputs (`Damage`, `Touch`, committed hearing and team messages)**:
     Gameplay producers commit typed facts and recipient/filter decisions during
     their fixed-tick work. The admitted sensing window drains a bounded captured
     batch; Audio rendering and AI memory cannot mint producer authority.
   - **Continuous Periodic Inputs (`Sight`, custom spatial senses)**:
     Evaluated at scheduled intervals across fixed simulation ticks and distributed
     through time-slicing. Gameplay/squad systems own any periodic team relay and
     communication topology; AI consumes only their explicitly delivered facts.
2. **Time-Sliced Raycast Budgets**:
   - The engine enforces hard limits per fixed simulation tick:
     - `maxSightRaycastsPerTick`: Maximum physics LOS raycasts allowed across all
       agents in one fixed simulation tick. It is profile-bounded (for example,
       at most 16 for `LowCpu` and 128 for `MediumCpu`).
     - `maxPerceptionExecutionTime`: CPU budget cap per tick (e.g. 1.0 ms).
     - `maxAgentsEvaluatedPerTick`: Maximum agent sight sweeps per tick.
   - Agents use weighted fair round-robin queues. Deadline aging promotes agents
     as their LOD service interval approaches; overdue agents run
     oldest-deadline-first before normal weighted slots, preventing a sustained
     near-agent workload from starving distant queues.
   - Scene activation validates the admitted population against the configured
     service intervals and budgets. Runtime over-capacity preserves hard CPU and
     raycast limits, emits `PerceptionBudgetUnsatisfied`, and applies the configured
     deterministic admission/degradation policy rather than silently starving work.
3. **Sensory Level of Detail (LOD)**:
   - Evaluation frequency scales with distance from simulation relevance anchors
     such as active player characters and gameplay objectives. Rendering camera or
     frustum state never controls authoritative LOD on network hosts or headless
     servers:
     - **LOD 0 (Near, $[0, 25\text{m})$)**: Full evaluation rate (e.g. 10 Hz / every 6 ticks at 60Hz).
     - **LOD 1 (Medium, $[25\text{m}, 60\text{m})$)**: Halved evaluation rate (e.g. 5 Hz / every 12 ticks).
     - **LOD 2 (Far/Active, $[60\text{m}, \text{dormancyDistance})$, default endpoint 150m)**: Throttled evaluation rate (e.g. 1-2 Hz / every 30-60 ticks). Agents beyond the endpoint remain LOD2 while gameplay-pinned, inside active simulation/streaming relevance, or retaining a high-priority active stimulus.
     - **LOD 3 (Dormant)**: Entered only outside active simulation relevance (for example, an inactive streaming cell), or beyond `dormancyDistance` with no gameplay pin or high-priority stimulus. Continuous senses pause except for a bounded recheck (default 120 ticks); event-driven stimuli wake the agent immediately and recompute LOD.

### Memory Model And Linear Decay

```cpp
enum class PerceptionPersistencePolicy : uint8_t {
    PreserveMemory, // Persist durable knowledge and resume simulation-time decay
    ResetOnRestore  // Start with empty perception memory after restore
};

struct AIPerceptionConfig {
    float          sightRadius;
    float          sightAngle;           // Peripheral vision cone half-angle
    float          hearingRadius;
    float          touchRadius;          // Contact/proximity range
    float          dormancyDistance{150.0F}; // LOD2-to-LOD3 distance candidate
    float          memoryDuration{10.0F};    // Max lifetime in simulation seconds
    float          decayRate{0.1F};          // Linear decay rate, inverse seconds
    float          forgetThreshold{0.0F};    // Strength threshold for eviction
    uint32_t       maxTrackedStimuli{16};    // Runtime cap, <= kMaxTrackedStimuli
    PerceptionPersistencePolicy persistencePolicy{PerceptionPersistencePolicy::PreserveMemory};
    PerceptionMask senseMask;            // Active sense bitmask
};

struct PerceivedStimulus {
    AISense         sense;
    EntityId        sourceEntity;
    WorldCoordinate lastKnownPosition;
    Vector3         lastKnownVelocity;
    float           strength;            // Normalized sensed strength [0.0, 1.0]
    float           age;                 // Seconds since last observed
    bool            isCurrentlySensed;   // Active line-of-sight or contact
};

struct AIPerceptionMemory {
    static constexpr uint32_t kMaxTrackedStimuli = 32; // compile-time hard cap
    std::array<PerceivedStimulus, kMaxTrackedStimuli> entries{};
    uint32_t count = 0;                 // live count, <= config.maxTrackedStimuli
    uint32_t maxTrackedStimuli = 16;    // runtime cap, default 16, max 32
};
```

1. **Bounded Stimulus Storage**:
   - Each agent maintains an `AIPerceptionMemory` container with a fixed capacity
     (`maxTrackedStimuli` default 16, compile-time hard cap 32), preventing dynamic heap allocation
     during perception ticks.
2. **Linear Decay And Forgetting**:
   - Tracked stimuli record `age` (seconds since last sensed) and normalized
     `strength` ($[0.0, 1.0]$).
   - While actively observed, `strength` is refreshed to $1.0$ and `age` resets
     to $0.0$.
   - `decayRate` is measured in inverse simulation seconds ($s^{-1}$), with a
     default of $0.1\,s^{-1}$.
   - When sight/sound is lost, `strength` decays linearly and is clamped:
     $$\text{strength}(t) = \max(0, 1.0 - \text{decayRate} \cdot \text{ageSeconds})$$
   - When $\text{strength} \le \text{forgetThreshold}$ (default $0.0$) or
     $\text{ageSeconds} \ge \text{memoryDuration}$ (default 10 simulation
     seconds), the stimulus is purged.
3. **Last Known Position & Velocity Tracking**:
   - Perception records store `lastKnownPosition` and `lastKnownVelocity`.
   - Behavior trees and blackboards query last known location rather than live
     target transforms, preventing AI agents from cheating through walls.
4. **Lifecycle And Weak Entity Safety**:
   - Perception memory stores generation-checked `EntityId` handles.
   - When an entity is destroyed or pooled, subsequent perception queries detect
     stale handles and discard the record immediately, preventing use-after-free
     and stale target locking.

The implemented per-agent `AIPerceptionMemory` contract in `HoroEngine::AI` stores
at most the host-profile cap in fixed storage, with an additional cap for each
listener identity (both at most 32). `Observe`, `MarkLost`, and `AdvanceTo`
receive the committed simulation tick and exact fixed quantum from the fixed-step
owner; no wall-clock or variable frame delta enters aging. Repeating the same tick
during pause leaves age and confidence unchanged. Replay rewind explicitly resets
memory to the restored tick before deterministic re-ingestion; backward ticks
without reset are rejected. A record retains its
first sensed time until forgetting, refreshes its last sensed time and last-known
facts on reacquisition, and expires at the configured age even if a sense omitted
an explicit loss notification. A lost record decays from its last sensed time and
is removed at the configured confidence threshold. Memory queries require the
`HoroAISceneIntegration` live-source adapter, which reacquires the current scene
view and rejects destroyed or recycled generations; destruction may also eagerly
call `ForgetSource`. This memory component does not publish to a blackboard or
choose sense scheduling policy; those remain separate phase owners.

Pending sight queries retain the authorization of the exact Spatial publication
that admitted their rays. Replaying its revision cannot recover old evidence
after replacement. Sight staging accepts a result issued by `PerceptionSight`
with the same live read lease as the destination snapshot. Callers that copy a
result retain its lease rather than constructing a result from a revision alone.
Position-only updates can preserve confirmation history
between sensing windows. Membership and visibility policy changes require fresh
confirmation before reacquiring visibility.

## Environment Query System (EQS)

`HoroAI` owns the built-in EQS schema and native gameplay test bindings.
`BuiltinQuerySchema.h` exposes descriptor composition and
`EnvironmentQueryGameplayRegistry.h` exposes native declarations and binding
validation. Scene capture and query execution belong to `HoroAISceneIntegration`.
The lattice source factory and the native point and Perception settings readers
are available from `HoroAI` through `EnvironmentQueryAuthoring.h`. They share
the native property validation used by the Scene execution adapter.

### EQS Ownership And Provider Execution

Gameplay AI is the sole subsystem authority for tactical orchestration and ranking.
This is not a requirement that one manager class implement the entire subsystem:

| Responsibility | Logical implementation owner |
|---|---|
| Admission, handles, cancellation, scheduling, terminal publication | EnvironmentQueryManager |
| Bounded generator/test stage execution | QueryExecutor |
| Normalization, aggregation and stable ranking | QueryScoring |
| Bounded immutable result entries and eviction | QueryCache |

These are internal roles, not new independent services, schedulers or thread pools.
Navigation, Physics and Perception retain authority over their data **and query
execution**. EQS issues bounded typed read-only requests; it cannot take a NavMesh
snapshot and implement its own pathfinder, step physics or mutate sensory memory.

| Provider | Owned operations | EQS boundary |
|---|---|---|
| NavigationCoordinator / NavigationApi | Projection, containment, reachability and path cost | Typed admission/result handles under ADR-016; no vendor types or independent EQS path jobs |
| Physics owner | Raycast, sweep, overlap and geometric visibility | Owner-thread queries outside Step, or leased read-only query snapshots |
| Perception domain | Agent-specific sensed state and memory | Immutable authorized snapshot/query; not equivalent to geometric line of sight |
| Behavior trees / decision graphs | Tactical intent consumption | Generation-checked query handles and immutable results; never blocking waits |

The runtime visibility adapter records one outcome for the whole candidate batch.
Missing Physics capabilities and unsupported operations produce unavailable samples.
A hard capacity refusal makes the batch incomparable. Independent stages still
run, and none of these outcomes grants visibility. Empty admission retries under
the remaining budget. Stale or revoked access remains a terminal error.

Gameplay's `TacticalCoverRegistry` binds to the exact Scene owner on its first
successful publication. It accepts fresh views from that owner after structural
changes and checks live anchors and occupants on each query or reservation. A
replacement Scene needs a new registry even when it reuses runtime and entity IDs.
Native consumers should rebuild with the updated registry layout.

Anonymous `Score` treats every live reservation as contested. `ScoreFor` lets a
live requester rank its own reserved point alongside free points. Both operations
are read-only. When the same point wins again, the guard example receives its
existing receipt from `TryReserve`. A caller switching points remains responsible
for releasing the old receipt.

### EQS Asset, Context And Extension Contracts

`Horo/AI/EnvironmentQuerySchema.h` implements the Foundation-only authoring schema
slice: stable typed identities, explicit stage order, bounded typed properties,
versioned inert provider descriptors, and a read-only admitted plan. Authoring capture
preserves unavailable/unknown contributions for editor round-trip. Compilation of an
executable plan fails with typed errors if any required contribution, version, or
stage kind is unavailable; it never skips a stage. This is schema admission, not the
AssetRegistry mapping, cooker artifact, provider implementation, or runtime executor
described below. Host composition supplies descriptor contributions explicitly.

The admitted plan now retains each stage's context requirements and their
deduplicated compatible union. `Horo/AI/EnvironmentQueryContexts.h`, owned by
`HoroAISceneIntegration`, provides the separate owner-thread submission capture
seam. The host explicitly composes custom callbacks, and the seam validates current
RuntimeScene/entity generations and declared capabilities before publishing one
owned read-only value set per execution revision. A present empty group is distinct
from an absent required group. Neither the captured snapshot nor the Foundation-only
schema contains a mutable Scene pointer; the full EQS scheduler/executor remains
future work.

EnvironmentQueryTemplate is an authoring asset with stable AssetId metadata in
AssetRegistry. Its immutable cooked EnvironmentQueryPlan contains stable StageIds,
ordered stages, typed context/parameter schemas, provider dependencies, scoring and
execution policy. Names and editor ordering do not determine identity. Plan identity
includes the AssetId and exact cooked artifact digest; hot reload cannot silently
change an in-flight plan.

Cooking uses the Asset Pipeline's canonical versioned key, preserving source and
semantic-metadata digests, effective settings, schema/cooker versions, target profile
and artifact envelope. Plans with referenced assets or custom provider/schema
artifacts require the dependency-aware extension (all transitive identities/digests),
not an EQS-only replacement tuple. CookCatalog publishes the validated artifact by
AssetId. Authoring ProjectVersion migration and cooked-format version are distinct:
migrate authoring before cook; runtime rejects unsupported format/schema/dependencies
before activation and retains the last valid loaded plan. Unknown newer schemas,
cycles and over-budget plans are typed failures. These extend the ADR-017 asset
pattern and do not claim cooker/runtime implementation is already present.

The following structures are schematic typed contracts, not existing public headers:

```cpp
enum class EnvQueryItemType : uint8_t { Point, Actor, DirectionalRay, Custom };

struct QueryContextSnapshot {
    EntityRef querier;                  // non-owning, scene + entity generation
    WorldCoordinate64 querierPosition; // canonical global position (ADR-026)
    Vec3 querierForward;
    std::optional<EntityRef> target;
    std::optional<WorldCoordinate64> targetPosition;
    SimulationTick submittedTick;
    ContextPayloadRef customContext;   // immutable bounded owned/retained bytes
};

struct QueryCustomPayload {
    CustomItemTypeId type;
    uint32_t schemaVersion;
    uint32_t size;                      // validated <= bytes.size()
    std::array<std::byte, 64> bytes;
};

struct ScoredItem {
    EnvQueryItemType itemType;
    WorldCoordinate64 position;         // Point, or captured Actor/ray origin
    std::optional<EntityRef> entity;     // Actor only; never an owning reference
    Vec3 direction;                     // DirectionalRay only, finite normalized vector
    QueryCustomPayload custom;          // Custom only
    ScoreKey totalScore;                // canonical rank key from [0,1]
    uint32_t itemIndex;                  // stable generator-assigned identity
};
```

Built-in contexts are Querier, Target, their captured locations and the canonical
WorldOrigin, never an implicit rebased float origin. Custom context/parameter bytes
include all declared inputs such as team, faction, stance, gameplay tags, masks,
seed and tunable query parameters. Required contexts resolve at successful
submission on the simulation owner against the current declared snapshots. A
provider unable to capture immediately returns AdmissionDeferred/Rejected without
an accepted query; it never blocks or changes the meaning of submission time.

An accepted query always evaluates its submission context and captured provider
read set. A result carries submitted/completed ticks, plan digest, input digest and
provider revisions so consumers can enforce maximum age. Consumers needing fresher
positions cancel/reissue; in-flight context is never silently refreshed. Provider
snapshots may have different declared source ticks, but one immutable revision set
is fixed for the query. A provider must execute against that retained version or
validate that its state still matches; otherwise the query ends with StaleInputs.
Memory leases preserve bytes, not permission to treat logically invalid data as
current. Cancellation, scene changes and provider invalidation remain observable.

Custom item/context/stage providers use inert domain descriptors composed by the
host, following ADR-018's registration discipline. They declare stable namespaced
IDs, schema versions, bounded sizes/alignment, capabilities, owner thread/safe point,
provider dependencies, serialization and canonical equality/hash functions. Creation
has no registration or service-discovery side effects. Composition rejects duplicate
IDs, incompatible versions, missing dependencies, cycles and unsupported modes.

Custom bytes are canonical serialized values, not arbitrary native object memory:
no raw pointers, borrowed views, owning C++ objects or callbacks. They remain immutable
while retained and use bounded Foundation-owned storage. The inline item cap is 64
bytes; larger items require a separately reviewed schema, not an unbounded allocation.
Context payloads have a profile cap. Canonical encoding excludes padding, normalizes
endianness and floating zero, and rejects non-finite inputs. Cacheable custom values
must provide complete stable hash/equality; otherwise the whole query bypasses cache.

### EQS Generators And Tests

GridGenerator, DonutRingGenerator and ConeGenerator produce bounded candidate sets.
NavMeshProjectionGenerator submits Navigation-owned projection requests; it does
not execute pathfinding internally. PerceivedEntitiesGenerator reads an authorized
perception snapshot and enumerates stable entity identities, not hash-map order.
All generators validate dimensions, spacing and arithmetic overflow at cook/admission
and enforce maxItems. Item indices are assigned in stable generation order **before**
provider dispatch; async completion order cannot change candidate identity.

| Test | Meaning / execution owner |
|---|---|
| GeometryLineOfSightTest | Physics ray/sweep obstruction for declared geometry/layer policy |
| PerceivedVisibilityTest | Agent-specific sensed/remembered visibility from Perception |
| DistanceTest | EQS math for Euclidean/Manhattan/Chebyshev; Navigation for path distance |
| DotProductTest | EQS directional alignment from captured finite inputs |
| PathfindingCostTest | Navigation-owned bounded path/cost request |
| CoverExposureTest | Composes declared bounded Physics queries and captured stance/threat context |

The old LineOfSightTest name migrates to GeometryLineOfSightTest explicitly; it
cannot silently switch between physical obstruction and an agent's perception.
Tests declare FilterOnly, ScoreOnly or FilterAndScore. The compiled plan records the
union of **all** generator, context, filter, scoring and tie-breaker dependencies,
including custom providers. Query execution cannot perform undeclared reads.

### EQS Scoring And Ranking

Scoring maps finite metrics to [0,1] with explicit fixed ranges and curves (linear,
inverse linear, bounded sigmoid or threshold step). Ranges are plan/context inputs,
not min/max estimates that change with whichever candidates happened to finish.
Any future population-dependent normalization needs a full-stage barrier and cannot
publish partial rankings before its domain is complete.

For scored plans, TotalScore = sum(weight * normalizedScore) / sum(weight).
Cook and admission require finite nonnegative weights, valid normalization ranges
and a finite strictly positive total weight. They reject zero denominators and
statically reproducible invalid math. An explicitly filter-only plan does not use
this formula; surviving candidates use the configured stable selection ordering.

Runtime non-finite intermediate values or aggregation overflow mark a candidate
InvalidScore and exclude it from eligibility, even if every other score is zero.
Diagnostics are typed, bounded and deduplicated; assigning a display score of zero
never makes an invalid candidate a winner. Validation/dev tests must report the
reproducible source stage rather than silently hide authoring errors.

ScoreKey is a plan-versioned fixed-point rank value obtained with declared precision,
rounding and overflow rules after normalization. Ranking is highest total ScoreKey,
then configured tie-breaker key/direction, then stable itemIndex. Aggregation follows
compiled StageId order; no pointer/hash iteration or epsilon-based non-transitive
sort comparisons are allowed. Deterministic ranking assumes identical complete
provider inputs and the declared platform/numeric contract; it is not a blanket
cross-platform physics or floating-point bit-identity guarantee.

### EQS Owner Thread, Safe Points And Provider Budgets

EnvironmentQueryManager runs on the scene's simulation owner; it has no dedicated
thread. It uses the existing ADR-021/022 phase order, not an extra AI phase:

1. BlackboardSync drains eligible immutable completions, validates generation and
   captured revisions, and publishes terminal records before blackboards freeze.
   A behavior observer may copy a result through the normal blackboard write seam.
2. At the start of AiDecisionEvaluate, QueryExecutor advances previously admitted
   queries under the EQS budget. Decision nodes then submit new requests or consume
   published results. A newly accepted query first executes on a later tick.
3. Provider requests execute/publish at their declared owner seams. Navigation uses
   NavIntentCommit per ADR-016; Physics immediate kernels run on its owner outside
   Step, or its adapter dispatches leased-snapshot work. Results feed the next
   eligible BlackboardSync, never a reentrant decision callback.

Both cached hits and cheap/null-provider failures use scheduled publication; neither
completes inline at Submit. Null navigation reports NoNavigationData, never a fake
successful path. Queries do not run inside arbitrary console WorkerJob callbacks.
ADR-018 OwnerThreadNextFrame commands enqueue bounded admission for the simulation
owner; they do not mutate manager state from transport/render/editor threads.

EQS budgets stage advancement, candidate batches and provider **admissions**.
Providers retain their own bounded kernel/scratch/queue budgets. Accepted work is
charged once to each relevant budget; an EQS slice cannot reset a provider's quota,
create a nested thread pool or reserve unbounded child requests. Backpressure leaves
the stage AwaitingAdmission until a later bounded attempt or hard deadline.
Already accepted work is not resubmitted on every tick.

All background work uses Foundation JobSystem with JobId correlation. Workers read
retained immutable inputs and write bounded result records, never live blackboards
or manager state. Owner callbacks never Wait/Join, and workers never block waiting
for nested provider jobs. Only exposed diagnostic/tool operations need OperationId
in the application-owned OperationStore under ADR-010/018; ordinary per-agent queries
use their own generation-checked request handles, not competing operation stores.

### EQS Execution Modes And Terminal Outcomes

| Mode | Scheduling contract | Guarantee |
|---|---|---|
| DeterministicWorkUnits | Stable query/stage/item order; explicit operation quotas and tick deadlines; provider-owned bounded deterministic kernels at declared ticks | Repeatable semantic result and publication tick for identical submissions, revision histories and declared numeric/provider contract |
| AdaptiveRealtime | Same hard memory/work caps plus an optional host wall-time stop at item/stage boundaries; async provider jobs | Bounded work and stable ordering of available data; completion timing and partial candidate population are not replay-deterministic |

Deterministic mode follows ADR-016's owning-executor kernel path, not whichever
worker finishes first. Each plan/provider declares the bounded units and publication
latency of its operations. Host composition validates compatible phase placement and
reserves quotas before admitting deterministic work. A provider without this mode,
pinned inputs or a bounded kernel returns UnsupportedMode/AdmissionRejected; EQS
never substitutes timing-dependent partial results or waits for a worker. Results
for a deterministic batch become visible at its declared tick in stable order.
Query result caching is disabled in deterministic mode so hit/miss/eviction cannot
change work allocation or terminal timing; cooked-asset caching is unaffected.

Adaptive mode may use a wall-time target such as the MediumCpu profile's 1500 us,
but it is not a hard preemption guarantee. A running unit completes within its own
validated bound before yielding. Replay of adaptive decisions requires recording
submissions, provider outcomes and chosen publication/terminal ticks; a random seed
and tie-breaker alone cannot reproduce the scheduling history.

```text
Accepted -> Running -> Yielded / AwaitingAdmission / AwaitingProvider -> Running
                                  (all nonterminal)
Running -> Completed / PartialSuccess / TimedOut / Failed / StaleInputs
Any nonterminal -> Cancelled / Aborted
Terminal record published once at BlackboardSync
```

- **Completed**: All planned stages finished, with ranked eligible items. An empty
  result is Completed with no winner, not a timeout.
- **Yielded**: Per-tick budget ended; retain work and resume. It is never a
  QueryResultStatus and never produces PartialSuccess by itself.
- **PartialSuccess**: Only if caller opted into partial results and a hard query
  deadline or explicit FinishEarly request ends execution with at least one fully
  generated, filtered and scored candidate. Unfinished-stage candidates are ineligible.
- **TimedOut**: Hard deadline reached without an allowed partial result, including
  when valid candidates exist but the caller requested complete results only.
- **Failed**: InvalidScore for all otherwise eligible scoring candidates or a terminal
  provider/schema error; preserve its typed cause, not a fabricated zero-score winner.
- **StaleInputs**: A required captured provider version can no longer be honored.
- **Cancelled / Aborted**: Caller cancellation / required entity or scene invalidation.
  Neither returns a tactical winner; terminalReason distinguishes explicit early
  finish without eligible items (NoEligiblePartial, Failed) from hard timeout.

The plan declares hard deadline in simulation ticks from accepted submission.
Pause freezes this tick-age; cancellation/shutdown remains serviced by host lifecycle
work. During pause/teardown, that owner service may finalize cancellation records
without invoking behavior callbacks; ordinary tactical publication still uses
BlackboardSync. At a boundary, lifecycle invalidation and cancellation take precedence, then
eligible completions (including on the deadline tick), then deadline resolution.
Only fully evaluated candidates participate in partial ranking. A partial result
includes coverage counts and all snapshot provenance; it is not a complete result
and is never inserted into the result cache.

### EQS Cache Identity, Quantization And Result Lifetime

Adaptive-mode cache keys contain:

- Template AssetId, exact plan artifact digest, schema/extension/numeric versions.
- Canonical **complete** context and dynamic-input bytes (not only positions), seed,
  filters, mode, result/early-exit policy and relevant effective configuration.
- The sorted dependency-revision set for every read: provider instance/incarnation,
  dependency ID, global or spatial scope, and revision token. Include Perception,
  tags/team/faction/custom context providers whenever consumed, plus scene incarnation
  and lifecycle revisions for entity-bearing inputs/results.

Hash equality alone is insufficient: compare canonical key data to avoid collision
aliasing. TTL is an additional eviction policy, never a substitute for revision and
entity validation. Scoped tile/region/broadphase tokens may reduce unrelated misses;
a provider unable to identify the complete read footprint uses a conservative global
token or marks the query uncacheable. Unknown dependencies cannot be ignored.
If execution discovers additional regions, validate the stored complete read footprint
on lookup; the initial hash is only an index until full dependency equality is proven.

ContextQuantizationPolicy is a versioned template policy: Exact by default, or an
explicit positive spatial grid with declared error tolerance and rounding. Canonical
millimeter WorldCoordinate64 storage is not a mandatory EQS quantization cell. A
coarser cell is opt-in approximate semantics, not a free exact-result optimization:
evaluate on that same canonicalized context, return its provenance, and require the
caller to accept the tolerance. Keep entity identities, directions, flags and other
inputs exact unless their schema declares an equally explicit policy. Quantizing only
the cache hash while evaluating unquantized inputs is forbidden. Before acting, the
consumer revalidates live geometry/target eligibility through the owning domain.

Cache stores only successful complete immutable data snapshots. Lookup rechecks
provider revisions, scene incarnation, request authority and every referenced EntityRef
generation/identity; a dead entity or stale dependency makes it a miss, never a
silently filtered/re-ranked hit. QueryResult uses owned/retained bounded storage, so
eviction cannot free a caller's data. This does not keep Actor entities alive. Results
carry as-of ticks/revisions and consumers validate entity/scene generation and their
freshness tolerance again before later use. A retained result is a historical snapshot,
not permission to dereference a stale handle or apply a now-invalid tactical action.
The entry and byte limits are independent ceilings. The Scene cache reserves
fewer entry slots when the byte budget needs room for result payloads, and
evicts retained data before either limit is exceeded.
Editor Play and headless reject an authored adaptive cache whose byte ceiling
cannot hold one entry's metadata before publishing the query-owning Scene.
Queries carrying an output authorization lease execute against the live provider and
bypass cache lookup and storage. The terminal result records that restriction even
after revocation, so cache admission still rejects it when supplied with fresh inputs.
Native consumers should rebuild with the updated query result layout.

### EQS Cancellation And Resource Reclamation

A query handle includes scene/manager incarnation, slot and generation. EntityRef is
a non-owning generation-validated identity, not a weak_ptr. Required querier/target
or scene invalidation stops admission immediately and marks the query Aborted on the
owner; every result publication also checks lifecycle validity before delivery.

Cancellation is cooperative: request provider cancellation where supported; already
running work may finish. Completion records carry query generation and provider
request identity, so late/cancelled/aborted results are discarded without invoking a
dead behavior owner or mutating replacement entities. Terminal publication occurs
once; cancellation after publication does not retroactively undo an observed result.

Retain provider snapshot leases, custom payloads and result slots until workers and
provider operations release them. Retired work still counts against global in-flight
limits; releasing a query handle cannot bypass capacity by starting more uncancellable
jobs. Reclamation occurs on the owning service, outside worker access. Shutdown closes
admission, cancels requests, suppresses callbacks and retires resources under ADR-010's
allowed teardown rules, without ordinary tick/render/transport waits.

### EQS Compute Profiles And Qualification

EqsExecutionProfile is a host-selected CPU/memory policy independent of renderer
backend. These baseline caps are explicit defaults, not measured platform promises:

| Field | LowCpu | MediumCpu | HighCpu / DedicatedServer |
|---|---:|---:|---:|
| Active queries (including cancelling/retired work) | 16 | 64 | 256 |
| Candidates per query | 128 | 512 | 2048 |
| EQS item-stage work units per tick | 128 | 1024 | 4096 |
| Provider admissions per tick | 16 | 64 | 256 |
| Total in-flight provider requests | 32 | 256 | 1024 |
| Maximum stages per plan | 16 | 32 | 64 |
| Custom context bytes per query | 1024 | 4096 | 16384 |
| Total query/cache/retained bytes | 4194304 | 33554432 | 134217728 |
| Adaptive wall-time target (us; unused in deterministic mode) | 500 | 1500 | 3000 |

Every work unit has a validated bound; provider node-expansion/trace quotas and
hard query deadlines are part of the plan/provider contract, not inferred from the
wall-time target. Host composition intersects EQS admissions with provider and
GameplayAiProfile limits; selecting a larger EQS profile grants no extra Navigation,
Physics or Perception capacity. Round-robin slices in stable query-ID order prevent
one query monopolizing all work. Work-unit and byte exhaustion yields or rejects
admission as specified above, never grows containers or blocks. Record counters for
units, pending requests, cache hits/misses, stale results, partial coverage, invalid
scores and budget exhaustion; wall duration is telemetry in deterministic mode.

Required implementation tests (not implemented by this documentation change):

- Deterministic queries reproduce results/publication ticks with identical inputs
  under varied render rates and worker completion order; unsupported providers fail
  mode selection. Adaptive partial outcomes explicitly carry weaker guarantees.
- Per-tick yield resumes; complete/empty, opt-in partial, timeout with/without valid
  candidates, early finish and same-tick cancel/deadline precedence are distinct.
- Navigation/Physics retain query execution and owner affinity; no nested waits,
  duplicate admissions or per-query pools; backpressure respects both budgets.
- Invalidate cached results on Perception/team/tag/parameter/schema/region changes,
  collision-safe canonical equality, and entity destruction after completion. Test
  exact and approximate quantization at cell edges and after origin rebase.
- Reject zero total weights, invalid ranges, NaN/Inf, generator overflow, duplicate
  extension IDs, pointer-bearing payload schemas, oversized/custom invalid bytes,
  undeclared provider reads, newer cooked versions and broken dependency digests.
- Same-scene respawn, scene replacement, cancel-before/after-publication and providers
  that cannot stop in-flight work never deliver to dead owners or free leased data.
- Capacity includes retired work and retained results; stress cache eviction, owner
  teardown and cancellation storms without orphaned requests or unbounded growth.

## AI Architecture And Runtime Ownership

### Subsystem Boundaries And Decoupling From Editor AI

Horo Engine strictly isolates runtime gameplay AI (`HoroAI` / `HoroEngine::AI`) from Editor LLM / Agent tooling (`AIA-001` / `HoroEditor` AI):

- **Gameplay AI Runtime (`HoroAI`)**: A high-performance, deterministic C++20 runtime linked into game clients and dedicated servers. It executes local decision graphs (Behavior Trees, Hierarchical State Machines, Utility AI, HTN/GOAP planners), spatial perception queries, pathfinding, and crowd simulation under strict per-frame CPU and memory budgets with zero unbudgeted heap allocations.
- **Editor AI Agent Tooling (`AIA-001`)**: An authoring and development assistant embedded in `HoroEditor` using external or local large language models (LLMs) and the Model Context Protocol (MCP). It operates asynchronously on human authoring requests (code generation, scene inspection, asset imports) and is never compiled into runtime game packages or dedicated servers.
- **Optional NPC LLM Dialogue Seam (`GAI-007.4`)**: Generative AI dialogue or narrative agents exist strictly as bounded, asynchronous gameplay service providers (`INpcDialogueService`). They communicate through network/async jobs with explicit fallback behaviors and never block the fixed simulation tick or hold raw pointers to ECS memory.


Gameplay AI qualification (`GAI-007.6`) runs outside the production tick.
The evaluation owner opens `AiEvaluationCapture` with an explicit run grant
and records aggregate trial and pass counts for failure, bias, replay and
offline scenarios. The grant binds the metric schema and exact digests of the
provider, optional model, platform manifest and workload manifest. Record the
inputs needed to reproduce a workload in its separately versioned manifest.

Record and export recheck the same grant and its monotonic deadline. Withdrawal,
expiry or a backward clock retires the capture. Export requires its own consent
and a result for each scenario. The export owner must expire any detached copy
at the same deadline. The report carries aggregate metrics and artifact
identities. Raw observations, prompts, agent identities and blackboard values
have no representation in the report.

`NpcDialogueTurn` is the provider-independent admission contract in `HoroAI`.
It copies only authored fact tokens allowed by the exact provider, destination,
schema version and activation grant. The host keeps agent and turn identities
local. Before transport and presentation, the owner rechecks the live grant and
the turn deadline. The reply envelope carries a host-attached turn identity.
Only an approved, authored dialogue cue can reach presentation. Failed or late
responses select a deterministic authored fallback, while cancelled or stale
turns publish no cue. `NpcDialogueJob` dispatches a detached copy on a dedicated
Foundation I/O worker with an explicit provider image pin and a monotonic
deadline. The presentation owner polls with the current grant and cancels queued
work upon revocation before it can disclose data.

The host-only HTTPS adapter binds a catalog-selected version-one route to an
exact endpoint and verifies its TLS certificate. A POST with media type
`application/vnd.horo.npc-dialogue.v1` contains one `field,value` line per
approved fact, with unsigned decimal IDs. The response must use the same media
type and contain `allow`, one nonzero decimal cue ID, and line endings after both
lines. Any other response fails closed. The approved endpoint supplies the
moderation decision and the local turn still requires the cue to be authored.
The Scene presentation channel owns one in-flight turn and an immutable mapping
from cue IDs to the semantic caption catalog. It accepts increasing turn IDs
for its exact Scene incarnation, follows the latest agent identity on each
presentation update, and drains through the standard HUD caption timeline.
Scene retirement cancels pending work and drops undelivered captions. The
worker observes the captured NPC lifetime as well as the caller's cancellation.
Disabling the NPC or retiring its Scene therefore cancels queued I/O before
the next presentation poll. Delivery
also checks the exact NPC generation and turn cancellation before admitting the
queued cue to the HUD timeline. The HUD
owner resets the old caption session when switching Scenes.

Projects opt in with `settings.ai.npcDialogue` in `.horo/project.json`. The
version-one object requires positive numeric `provider` and `destination` IDs,
`version: 1`, and a `fields` array of distinct positive authored IDs. The
optional `triggers` array binds each distinct positive `id` to an authored
`agent` ID and a bounded `facts` array of distinct `field` tokens with
numeric `value` tokens. There are at most 256 triggers and each has the normal
dialogue fact limit. The gameplay host selects a trigger from the admitted
catalog and passes a live handle. The Scene verifies that the handle resolves
to the authored NPC before starting a turn and at publication.

An Editor Play host may explicitly select a gameplay action and authored
trigger, provide a localized caption catalog, and lend a dedicated caption
timeline. The fixed callback records only an interaction edge. A successful
fixed commit releases it to the Scene cutoff, where the host resolves the
live authored NPC and starts the turn. An aborted tick releases no interaction.
Retiring or replacing the Scene revokes its channel and clears its captions.
If an NPC retires or the turn is cancelled after its cue reaches the HUD, the
channel withdraws that exact cue on the next presentation cutoff. Unrelated
captions remain visible and a delayed duplicate cannot restore the withdrawn cue.

When the host selects project-authored presentation, `settings.ai.npcDialogue.presentation`
provides `trigger`, `fallback`, `deadlineTicks`, `workerMilliseconds` and
`captions`. The trigger must resolve to an authored interaction. The fallback
must resolve to one caption. Each caption has an `id`, a localization
`namespace` and `key`, local fallback `text`, and a positive `durationTicks`.
The optional `speaker` object contains its own `namespace`, `key`, and fallback
`text`. The UI resolves the label from the same localization snapshot as the
caption body and displays it according to the speaker-name preference.
The application validates the localized message references before binding its
HUD timeline. The project can omit this presentation object, and caption text
stays in the presentation owner.

The desktop Editor Play preview supplies the `gameplay.interact` action and
a dedicated caption timeline. The project input profile chooses its physical
binding. The viewport preview consumes the current semantic timeline through
the editor text surface, the captured caption appearance and the canonical
safe-area placement rules. Captions appear when the user's caption setting
is enabled. Preview drawing is scoped to the desktop authored-camera view.
The timeline issues a new caption session when Play changes Scenes, including
when a new workspace restarts its local Scene identity sequence.

The application binds a remote provider only when its separate approval matches
the authorized project root, source fingerprint, route, and provider generation
and carries a live host-issued cancellation token. The same token reaches the
I/O job and the caption receipt. Revoking it stops queued disclosures before an
owner poll, selects the authored fallback for a pending turn, and withdraws
already presented remote cues without removing unrelated captions.
A copy at a different root uses authored offline presentation until that root
receives its own approval.
Only the intersection of the project and host field lists is disclosed. An
absent policy leaves dialogue inactive. A policy without matching approval
can use the authored offline fallback. The project document has no URL,
certificate, or credentials fields. Packaged and headset caption output and
production provider qualification remain open. See
[ADR-182](../../adr/182-advanced-gameplay-ai-provider-authority.md).

### AI Runtime Ownership And Scene Generation Safety

`HoroEngine::AISceneModel` owns canonical gameplay-AI identities, authored
agent and controller values, and the validation of those values within a scene.
Scene authoring and serialization use `Horo/AI/AISceneModel.h`.
`HoroEngine::AI` owns runtime descriptor admission and execution and exposes the
same authored types through the existing `Horo/AI/AISceneComponents.h` entry point.
`AgentId`, `ControllerTypeId`, `TaskId`, `BlackboardSchemaId`, and
`BlackboardKeyId` are distinct, persistent non-zero identities with one fixed-width
network-byte-order encoding. Display names, graph order, and array indices never
define them. Rename and reorder preserve identity; authoring duplication must issue
a different identity. Descriptor-set validation is bounded and rejects invalid or
duplicate values within each strong identity domain before activation, without
registering state or consulting an ambient service.

`AgentHandle` and `TaskHandle` are process-local runtime identities containing the
exact `SceneRuntime` incarnation plus slot and non-zero generation. They are never
serialized. A scene replacement, slot generation mismatch, malformed handle, or
generation exhaustion rejects access; exhausted slots retire instead of wrapping.
Stable authored identities and runtime handles therefore remain separate sources of
truth.

`BlackboardSchema` is the immutable schema-1 admission boundary. It owns at most
128 descriptors sorted by `BlackboardKeyId`; each key declares a scalar kind or a
flat inline collection capped at 16 elements, optionality, read/write access and an
optional type-checked default. Schema capture copies borrowed inputs transactionally,
using one bounded load-time allocation so the returned move-only value stays small
and never aliases authoring storage. Runtime instances may size
their value array once from this schema, but storage and synchronization remain owned
by the later blackboard runtime work.

`BlackboardInstance` is the per-agent, Scene-owned materialization of one admitted
schema publication. Its binding fences the exact `AiRuntimeIncarnation`, agent slot
generation, schema identity/version/publication generation, and instance generation.
It materializes schema-sized active and scratch value stores at activation; detached
write batches and commit change facts use fixed-capacity storage, so ordinary
`BlackboardSync` commits do not grow containers or allocate. A batch captures the binding and revision,
is validated completely, and is applied only by the owning `BlackboardSync` safe point.
Repeated staging of one key coalesces in place with deterministic last-write-wins
semantics and counts once against the unique-key limit. Unknown, read-only,
type-invalid, or stale writes reject the whole batch.
Changed-key facts are emitted in stable `BlackboardKeyId` order and the monotonic
revision advances only when stored values or their derived-value read authorization change.

Each instance owns a fixed-capacity observer registry scoped to its exact agent and
instance generation. Registrations bind one stable key and one generation-checked
task handle to a borrowed, non-throwing owner-thread callback; callback context must
remain alive until removal, task cancellation, instance replacement, or teardown.
One immutable key-sorted notification batch is assembled per changed revision, and
matching callbacks execute in deterministic registry-slot order without a generic
event-bus scan. Notification storage and spans are callback-scoped and cannot be
retained. Publication first freezes the matching callback/context pairs so it never
holds a mutable registry or blackboard iterator across user code. Every blackboard
or observer-registry mutation entry point rejects reentrant callback mutation with a
typed error; callers stage follow-up work for the next `BlackboardSync`. Removal and
task cancellation guarantee no later callbacks, while replacement and teardown
invalidate all registrations before releasing their borrowed contexts.

`BlackboardSnapshot` owns an immutable value copy rather than a pointer to mutable
instance storage, so workers cannot mutate or retain the Scene-owned store. Ordinary
commits do not change an existing snapshot's values. Derived-value authorization
revocation expires reads of that key even in retained snapshots, without affecting
unleased keys. Schema/instance replacement allocates and
validates its complete default/migration candidate before publication, then expires
the old generation lease; failed replacement leaves the old binding, values, revision,
and snapshots active. Teardown similarly expires retained snapshots and rejects stale
batches. A replaced agent or `SceneRuntime` incarnation is torn down and re-created,
not rebound through schema replacement.

Entity and asset values cross HoroAI's Foundation-only public boundary as explicitly
named blackboard stored projections: the exact scene-incarnation/slot/generation tuple
or canonical 128-bit asset bytes. They are not alternate canonical identities.
RuntimeScene and Assets adapters convert these projections and revalidate residency,
generation, asset type and availability before use. Exact world positions reuse
Foundation-owned `WorldCoordinate64` directly. Unavailable key/type payloads are
either rejected or retained byte-for-byte in a fixed 128-byte opaque envelope according
to the schema's explicit version policy; recursive or dynamically owned collections
are not part of this contract.

All gameplay AI runtime state is owned strictly by the active `SceneRuntime` generation:

```cpp
struct AiBrainState {
    DecisionTreeInstanceId  instanceId;
    DecisionGraphAssetId    assetId;
    ExecutionNodeIndex      currentNode;
    ExecutionStatus         status;
    TickTimestamp           lastEvaluationTick;
};

struct PerceptionMemory {
    std::vector<PerceivedStimulus> stimuli;  // bounded capacity reserved at scene activation
    std::optional<EntityId>        primaryTarget;
    WorldCoordinate64              lastKnownTargetLocation;
    TickTimestamp                  lastSeenTimestamp;
};

struct BlackboardState {
    BlackboardSchemaId             schemaId;
    uint32_t                       schemaVersion;
    std::vector<BlackboardValue>   values;   // schema-sized once at scene activation
    BlackboardRevision             revision;
};
```

`PerceptionMemory` is the scene-owned agent record. Its stimulus buffer is the
bounded `AIPerceptionMemory` store from ADR-024 (`maxTrackedStimuli` default 16,
compile-time hard cap 32). `PerceptionMemory::stimuli` reserves that cap during
scene activation and never grows during simulation; overflow follows the configured
oldest/lowest-significance eviction policy. `BlackboardState::values` is sized
exactly once from its immutable schema. Neither container allocates on fixed-tick
paths. `AIBlackboardView` is the typed access view over `BlackboardState`; example
layouts named `AIBlackboard` describe keys, not a second store.

1. **Generation Validation**: AI components (`AiAgentComponent`, `AiControllerComponent`), blackboard instances, perception memories, and task execution contexts reference entities using generation-checked `EntityId` (or `EntityRef { SceneRuntimeId, EntityId }`). Any stale handle referencing an entity destroyed in an earlier frame or previous scene generation is rejected.
2. **Scene Lifecycle Binding**:
   - Scene activation instantiates AI brains, blackboards, and perception memories from immutable schema assets.
   - Scene transition, replacement, or unload immediately cancels all pending AI background jobs and destroys all AI runtime state.
   - Play-In-Editor (PIE) executes AI logic exclusively within the isolated runtime scene clone; AI state is never written back to the authoring scene document.
3. **No Process-Global AI Singletons**: AI systems do not maintain ambient or process-global agent registries. All state queries are scoped to `SceneRuntimeAccess`.

## Fixed-Tick Simulation Scheduling And Safe Points

Gameplay AI execution is partitioned into discrete, deterministic **coarse groups** within the fixed simulation tick (ADR-021). They are not a second scheduler. ADR-022 names the fine-grained mutation phases that implement them; character locomotion commit, animation, and render extraction belong to that broader tick in [Simulation Lifecycle And Fixed-Tick Phase Ordering](#simulation-lifecycle-and-fixed-tick-phase-ordering).

```text
ADR-021 coarse group               ADR-022 fine phase
1. SystemPhase::Perception      -> PerceptionSensePoll
2. SystemPhase::BlackboardSync  -> BlackboardSync
3. SystemPhase::AiDecision      -> AiDecisionEvaluate
4. SystemPhase::AiIntentDispatch-> NavIntentCommit
                                   + typed combat/animation intent enqueue
5. SystemPhase::Gameplay        -> IBehaviorInstance::OnFixedUpdate
                                   + Gameplay command staging
Host continues the canonical Animation/Character/Physics fixed tick below,
then publishes committed state for variable-rate RenderExtraction.
```

### Phase Contracts

1. **`SystemPhase::Perception` (Perception Update)**:
   - Performs spatial candidate broadphase queries and line-of-sight raycasts against physics and scene geometry.
   - Ingests sensory stimuli (sight, hearing, proximity, damage, team communication) and applies decay in `PerceptionMemory`.
   - Read-only with respect to scene ECS transforms; writes only to agent-private perception memory.
2. **`SystemPhase::BlackboardSync` (Blackboard Mutation Safe Point)**:
   - Commits batched external blackboard writes and perception stimulus reflections into blackboard keys.
   - Enforces schema validation against `BlackboardSchema`.
   - Fires registered blackboard change observers at a deterministic safe point.
   - Freezes blackboard state for the upcoming decision phase.
3. **`SystemPhase::AiDecision` (Decision Evaluation)**:
   - Evaluates high-level decision graphs (Behavior Trees, State Machines, Utility AI, Planners) using frozen blackboard and perception state.
   - Emits high-level action and navigation intents (e.g. move-to destination, attack intent, cover request).
   - Does not step physics or mutate scene topology directly.
4. **`SystemPhase::AiIntentDispatch` (Action/Navigation Intent Dispatch)**:
   - Translates decision outputs into typed intents. Navigation and steering commit in `NavIntentCommit`.
   - Combat actions and animation triggers enqueue as typed intents consumed later; they are not absorbed into `NavIntentCommit`.
   - A gameplay AI task can dispatch an authored graph trigger through `GameplayAiContext::QueueTaskAnimationTrigger`.
     Dispatch requires a live task owned by the module and an Animation grant for the same module and Scene. The
     trigger targets the agent's exact entity generation. The Animation fixed step commits the graph transition
     and publishes its state events to readers of the committed pose.
   - A host can hand an exact running AI task to `AiNavigationMovementTask` for MoveTo or Follow.
     The binding checks that Navigation and AI own the same Scene entity, then uses the existing movement controller.
     At `NavIntentCommit`, the host publishes query results and calls `PrepareSafeMotion`, which advances the
     existing velocity pipeline once using prior Character feedback. The host commits the avoidance result and
     submits only that safe publication via `NavigationCharacterAdapter`. After Character commits the fixed step,
     the adapter returns the achieved displacement to the velocity pipeline for the next tick.
     `SceneAiNavigationMotion` sequences those calls for a single Scene-owned AI task. It retains the
     submitted tick until Character publishes matching feedback and hands motion-stage failures back to AI.
     The application resolves a Character controller from the published Physics aggregate using the actual
     Scene incarnation and the entity generation captured when that controller was created.
     Standalone project startup can select its authored movement actors explicitly. It prepares the registered
     Navigation agent and Character controller together and includes each actor's caller in path publication.
     The configured standalone host accepts task requests during cooked evaluation, dispatches them through
     the scheduler, and submits safe motion before the native Character step. The next tick consumes feedback
     from the prior committed native step. An aborted animated attempt discards its outstanding feedback.
     An actor may select an authored motion-start graph trigger. Intent dispatch queues it through the Scene
     Animation owner for that same entity generation and reports a rejected trigger to the originating task.
     This host explicitly selects `BestEffortExternalFeedback` for the asynchronous path and crowd providers.
     A deterministic cooked Scene requires deterministic scheduling. Replay capture requires that timing contract.
     The binding publishes Navigation admission errors, provider failures, arrival and cancellation to the original
     AI task. A superseded movement can never complete the replacement task or authorize its motion.
     For a behavior-tree node, the host binds the continuation captured during evaluation at intent dispatch.
     `AiNavigationIntentDispatch` retains one staged movement per agent and the cooked Scene scheduler publishes
     it within the command allowance in `AiIntentDispatch`. A rejected admission is delivered to that same task.
     Navigation offers a detached terminal candidate, and the next decision evaluation consumes it on the
     original task.
5. **`SystemPhase::Gameplay` (Behavior Script Step & Locomotion)**:
   - Generic object-attached gameplay behaviors (`IBehaviorInstance::OnFixedUpdate`) and character controllers step **after** AI decision evaluation.
   - This group is not the AI decision phase.

### Scene Mutation Safe Points

AI decision nodes, behavior trees, and background tasks are strictly forbidden from mutating Scene ECS topology (creating/destroying entities, adding/removing components) directly during decision evaluation or worker job execution. All structural changes must be recorded into the `SceneCommandBuffer` and committed at the standard Scene Runtime synchronization point (`CommitDeferredLifecycleChanges`).

## Behavior Integration And AI Decision Graphs

AI decision making is authored as dedicated graph assets that compile into flat, immutable runtime execution plans and execute within the standard scene behavior lifecycle without introducing a secondary task manager or visual scripting engine.

### Graph Asset Model And UI Independence

[ADR-111](../../adr/111-gameplay-ai-document-panel-and-runtime-debug-ownership.md)
maps blackboard schemas, the three decision graph kinds and EQS templates to
explicit asset-document routes. Decision/EQS graph tabs reuse the shared Horo
`GraphViewSnapshot`/`GraphEditCommand` surface, while subsystem document
controllers own semantic validation, history, save/conflict and compilation.
Cooked plans and live Scene-owned instances never become editor document state.

The HoroEditor executable composition captures the built-in EQS descriptor registry
from AI Scene Integration and publishes a read-only schema view to the workspace.
The native point-lattice descriptor, initial source construction and candidate
generation share the same typed identifiers and bounds. A source tab may validate
against that schema without retaining an execution plan, acquiring a Scene
capability or starting a provider. Unknown authored stages remain inspectable.

Native point-lattice settings expose `BuiltinPointQuerySettings::distanceTests`
in execution order. A caller that previously read the optional `distance` member
reads the corresponding `QueryPointDistanceStageSettings` entry by its
`QueryStageId`. Edits supply the same ordered identities with replacement values
so undo, redo and source publication preserve each stage and its authored order.
Existing query files retain the same serialized layout.
The source tab can append a native distance stage and remove a distance stage by
its exact identity. A structural edit includes the current field values in one
undoable transaction. Appending preserves the semantic order of existing stages.

The lattice generator and each distance test choose a location independently
from the installed descriptor options. The native options are querier location,
world origin and target location. Old sources use querier location.
A target preview uses exactly two selected Scene objects. The primary selection
is the querier and the other object is the target. Changing either selection
invalidates the retained preview. A compiled stage retains
only its selected requirement, and preview evaluates each test against its
own captured location from the pinned Scene.

An application can add named location descriptors to the native choices and
provide a matching registry and capability set to the workspace. The editor
uses the registered names for authoring. It invokes a selected provider on the
Scene owner before handing the captured values to the preview worker. Missing
grants and mismatched provider versions fail before any provider call.
Authoring callers now read `option.id` from each generator or distance context
choice. The optional `option.displayName` is for presentation. Saved query
properties continue to store only the stable context identity.

The deterministic native point-query admission path uses those same authored
kernels on the simulation owner. It reserves both lattice passes and the
bounded test lookup and evaluation. It rejects a retired Scene revision before
publishing a winner. A Decision task can commit the winning point through the
existing typed Blackboard binding at BlackboardSync.

After ranking, the editor verifies the captured saved query and identity
sidecar on the I/O worker. The workspace admits the result against the current
document and Scene before showing it. The editor can frame a retained sampled
point in the authoring viewport while
its saved query source and pinned Scene revision still match. The command
identifies the exact preview publication and resolves the point from that
publication. It changes the viewport camera only.

A Decision task can store a `QueryOutput` property with the query, result
schema and version, item type, Blackboard key and timeout. The Decision compiler
requires a writable scalar point or entity key declaration. Runtime binding
checks the saved query and item contract against the actual plan before starting
work. The new property kind appends to the source wire vocabulary. Graphs without
it keep the same bytes. Readers that predate it reject graphs that use it.

When the application supplies the target query schema registry, the Decision
cooker publishes registered queries in the same asset generation. The query
payload contains the label-free reconstruction recipe and a digest of the
admitted item, stage and context contracts. Loading checks that digest against
the host registry before yielding a plan. Decision roots resolve the query ID
to an actual registered asset and include its dependency through nested graphs.
Missing queries, incompatible result versions and mismatched destination types
fail before the asset generation is published.

Headless controller admission resolves these query references against the same
committed generation as the selected Decision plans. It rejects missing or
ambiguous query IDs and checks the result contract against the compiled
Blackboard destination before making the controller available.

Cooked Behavior Tree execution routes the explicit query property through the
Scene owner's task binder after descriptor and Blackboard validation. It still
uses the registered executor's normal begin, resume and retirement routing.
Missing owner binding produces a typed capability failure before native
factory construction. The graph retains the binder with the provider
generation while preserving the existing cooked instance layout.
The Scene's BlackboardSync entry point resolves the task's exact live agent
and writes through that agent's existing Blackboard owner. Mutable Blackboard
access stays within the Scene owner.

The headless gameplay composition retains the admitted plans for its exact
world and supplies the task binder for both initial and prefab-spawned agents.
Its fixed-step order publishes Blackboard results before Decision, dispatches
intents, and advances active queries against bounded per-agent and world work
allowances. Native point queries capture the live entity hierarchy in global
millimeters using the mounted world's current origin when present.

Each native distance stage can store a positive integer relative score weight.
An omitted weight means `1` and keeps existing source payloads valid. The scorer
normalizes enabled scoring stages by their total weight. A filter-only stage
retains its weight for future edits and contributes only its filter result.

1. **Pure Semantic Graph Assets**:
   - Persisted graph identity is established by typed assets: `BehaviorTreeAsset` (`.horo_bt`), `StateMachineAsset` (`.horo_sm`), and `UtilityAiAsset` (`.horo_utility`).
   - Assets contain only semantic topology: stable `GraphId`, `NodeId`, `PinId`, `PropertyId`, schema versions, node type identifiers, property bindings, and blackboard key bindings.
   - Visual presentation data (node layout $(x, y)$, routing bends, comments, zoom/pan) is stored exclusively in the asset's canonical `.meta` sidecar (for example, `Guard.horo_bt.meta`) or stripped during asset cooking. `.editor_meta` is not supported.
   - Runtime modules and cooked assets have **zero dependency** on `imgui-node-editor` or editor widget libraries.

2. **Compilation To Flat Runtime Plans**:
   - Source graph assets are compiled by `DecisionGraphCompiler` into immutable runtime execution plans:
     - `CookedBehaviorTreePlan`
     - `CookedStateMachinePlan`
     - `CookedUtilityPlan`
   - A cooked plan is a contiguous array of node descriptors with precomputed integer jump offsets, child ranges, decorator masks, and blackboard index offsets.
   - Cross-paradigm call nodes reference an entry in the cooked plan's dependency table. Entries use stable asset identity and expected plan kind; they never contain runtime pointers or inline copies of another plan. Cooking rejects missing references, kind/schema mismatches, dependency cycles, and nesting beyond the configured bound.
   - Static plans are shared and read-only across all agent instances executing the asset, eliminating per-agent plan duplication and pointer chasing.
   - Per-agent dynamic state is stored in an allocation-conscious `DecisionInstanceState`. Parallel composites own bounded active branches, and each branch owns a bounded stack of cross-plan execution frames. Hot-reload and restore map state by `(DecisionGraphAssetId, DecisionNodeId)`, never by transient array index.

```cpp
struct CookedDecisionNode {
    DecisionNodeId           stableId; // persisted identity; survives recompile index shifts
    DecisionNodeTypeId       typeId;
    uint16_t                 parentIndex;
    uint16_t                 firstChildIndex;
    uint16_t                 childCount;
    uint16_t                 decoratorMask;
    DecisionNodeKind         nodeKind; // Composite, Decorator, Task, Service
    std::span<const uint8_t> staticPayload; // includes Wait duration range and other static params
};

struct DecisionSubplanRef {
    DecisionGraphAssetId assetId;
    DecisionPlanKind expectedKind;
    uint32_t requiredSchemaVersion;
};

struct DecisionExecutionFrame {
    DecisionGraphAssetId planAssetId;
    DecisionNodeId activeNodeId;
};

struct ActiveDecisionBranch {
    static constexpr uint16_t kMaxSubplanDepth = 8;
    std::array<DecisionExecutionFrame, kMaxSubplanDepth> frames{};
    uint16_t frameCount{0};
    JobHandle runningTask{};
};

struct DecisionInstanceState {
    static constexpr uint16_t kMaxActiveBranches = 8; // Parallel fan-out bound
    std::array<ActiveDecisionBranch, kMaxActiveBranches> activeBranches{};
    uint16_t activeBranchCount{0};
    // decorator memory and timers use (planAssetId, activeNodeId), never array indices
};

struct CookedDecisionPlanHeader {
    DecisionGraphAssetId                assetId;
    uint32_t                            schemaVersion;
    BlackboardSchemaId                  requiredBlackboardSchema;
    std::vector<DecisionSubplanRef>      subplanDependencies;
};

struct CookedBehaviorTreePlan {
    CookedDecisionPlanHeader             header;
    std::vector<CookedDecisionNode>     nodes;
    std::vector<uint16_t>               serviceIndices;
};
```

`CookedBehaviorTreePlan`, `CookedStateMachinePlan`, and `CookedUtilityPlan` all
begin with the same `CookedDecisionPlanHeader`; therefore any paradigm can own
validated subplan dependencies without merging or copying the referenced plan.

### Core 1.0 AI Paradigms

Horo 1.0 standardizes on three complementary decision paradigms:

#### 1. Behavior Trees (BT)

- **Composites**:
  - `Selector`: Evaluates children sequentially until one succeeds or runs.
  - `Sequence`: Evaluates children sequentially until one fails or runs.
  - `Parallel`: Evaluates all children concurrently with configurable completion policies (`RequireOneSuccess`, `RequireAllSuccess`, `RequireAllComplete`, `StopOthersOnFailure`).
- **Decorators (Conditions & Flow Control)**:
  - `Inverter`: Inverts child result (`Success` $\leftrightarrow$ `Failure`).
  - `Cooldown`: Enforces a mandatory cooldown duration between child executions.
  - `Loop`: Repeats child execution for a fixed count or while a condition is satisfied.
  - `BlackboardCheck`: Compares blackboard keys against constants, ranges, or other keys with reactive abort policies (`None`, `Self`, `LowerPriority`, `Both`).
  - `TimeLimit`: Aborts child task if execution exceeds a specified duration.
- **Tasks (Leaf Action Nodes)**:
  - `MoveTo`: Issues asynchronous pathfinding and movement requests to `NavigationSystem`.
  - `Wait`: Pauses branch execution for a fixed or randomized duration.
  - `PlayAnim`: Triggers an animation montage or clip and waits for completion.
  - `CustomTask`: User-defined native C++ or script tasks conforming to the decision task contract.
- **Services**:
  - Periodic background evaluations attached to composite or subtree nodes, updating blackboard values or environment queries while the subtree remains active.

#### 2. Hierarchical State Machines (HSM)

- `StateMachineAsset` is the canonical asset family for both flat and hierarchical state topology. HSM is the execution paradigm, not a separate persisted asset type.
- Consumers that only classify authored AI assets can include `Horo/AI/AiAssetTypes.h`
  and link `HoroEngine::AISceneModel`. The decision identity, decision codec, and
  environment query codec headers still expose the existing constants and plan family.
- Hierarchical states with nested sub-state machines.
- Explicit entry actions, update actions, and exit actions.
- Event-triggered and condition-triggered transitions evaluated against blackboard state.
- State machines can host Behavior Trees as nested sub-state behaviors.

`Horo/AI/StateMachine.h` implements the GAI-003.5 semantic asset and owner-thread
kernel. `CookedStateMachinePlan` retains the existing `DecisionAssetPlan` without
changing its node, dependency or blackboard declaration layout. Its states and
transitions partition the admitted stable nodes; transition guards must use their
own compiler-admitted typed key bindings. Gameplay event payloads enter the same
blackboard at `BlackboardSync`; the runner accepts only bounded typed event IDs.
The new header is owned by `HoroAI`, with no additional target dependency or
migration of existing callers. The isolated AI public-header consumer covers it.

Hierarchy is a bounded acyclic parent tree with explicit initial children. Entry
and update run ancestor-first, exit descendant-first. External transitions use
the least common ancestor, and a transition whose source remains an ancestor of
its destination exits and re-enters that source. Leaf-most enabled transitions
win before ancestor transitions; within a depth, higher priority wins, then
ascending stable transition identity. The default step commits at most one
transition. Explicit bounded chaining uses the same frozen input, does not reuse
events, and stops before revisiting a leaf with `CycleBounded` evidence, or at its
declared cap with `BudgetBounded` evidence. Repeating/backtracking a tick cannot
evaluate again. Transition cycles across distinct ticks remain legal behavior.

Actions are synchronous host-composed, step-scoped typed intent adapters. The
borrowed interface replaces erased callback contexts with compiler-checked
invocations; it adds no owned allocation or task scheduler. They do not
retain Scene/blackboard views or create a scheduler; long-running work belongs to
the existing cancellable task owner. Failed entry, update or exit retains its
typed cause in the shared `AiTaskLifecycle` Failed result and clears the logical
active path. This is an explicit terminal policy, not rollback of external
effects. Cancellation, agent retirement and expired blackboard generations stop
further actions and logical publication; adapters cannot reenter the runner.
The host owns any already-enqueued intents and downstream resource cancellation.

`AIDecisionSystem` and `BehaviorExecutionContext` are still architectural contracts,
not concrete implementations at this boundary. Composition must invoke this
kernel only on the authorized simulation owner in `AiDecisionEvaluate`, provide
the exact current generation binding and frozen snapshot, and cancel before
retirement. This ticket does not claim automatic controller discovery, task-provider
execution, a behavior-tree interpreter, asset-pipeline persistence, hot-reload
migration or save-service integration; those are separate decision foundation
consumers. The semantic source is editor-independent, not a second file codec or
blackboard store.

#### 3. Simple Utility Scoring

- Evaluates competing actions using consideration response curves (Linear, Polynomial, Logistic, Step).
- Normalized scoring $[0.0, 1.0]$ with priority weighting and multiplier aggregation.
- Utility selector selects the top-scoring action or samples from a top-tier bucketed probability distribution.

#### 4. Explicit Post-1.0 Extension Paradigms

Advanced planning and learning models are explicitly classified as **Post-1.0 Extensions**:

- **Hierarchical Task Networks (HTN)**: Domain planning with methods and compound tasks.
- **Goal-Oriented Action Planning (GOAP)**: Dynamic action graphs resolved via regression over world-state preconditions and effects.
- **Reinforcement Learning (RL) & Learned Policies**: On-device neural network inference / ML-agent decision models.
- **Conversational / Large Language Model (LLM) Decision Providers**: External generative AI NPC reasoning seams.

These paradigms will integrate via dedicated provider extension seams without breaking or modifying the 1.0 decision core.

The opt-in symbolic planning contract compiles Boolean facts and positive-cost
transitions against frozen task declarations. Search owns only copied values
and produces an ordered sequence of stable action and task identities. Unsolved,
cancelled and budget-limited searches expose no task sequence. The GOAP work
allowance covers frontier search and assembly of the ordered result. When the
fixed state table is full, GOAP returns a queued goal only if no omitted
route could finish at a lower cost. An omitted goal already has its final
cost. Every other omitted state requires at least one more unit of action
cost. If a cheaper completion remains possible, the search reports
budget exhaustion. A host can submit
the same detached computation through the existing AI task job service.
The owner's safe-point read withholds a completed outcome if task, capability,
reservation or worker cancellation has since withdrawn the computation. This
also prevents stale no-plan and budget outcomes from selecting a fallback. A
search that completed as cancelled remains readable as a typed cancellation.
HTN depth and pending-task limits discard only the affected branch. Search tries
later admitted methods in stable order while shared work remains. If every
alternative fails and any branch was truncated, the outcome is budget exhaustion.
At its normal safe point, the decision owner rechecks the world revision and
supplies the exact compiled asset and primitive node occurrences. The symbolic
sequence adapter re-admits the task identities against the current declarations
and uses the standard Behavior Tree compiler. Each step records the admitted
task kind and Blackboard requirement. A changed declaration requires a fresh
search, even when the task ID is unchanged. Consumers rebuilding against
`SymbolicPlanStep` can continue reading its action and task fields.
Its asset must bind an intrinsic
Sequence root and provider-backed task occurrences. Callers using generic
provider metadata for the root must compile it as an intrinsic Sequence first.
Its result uses the existing task
start, resume, cancellation and cleanup lifecycle.
The HTN adapter composes the same registered primitives into guarded compound
methods. It tries methods in stable ID order, preserves authored child order,
and backtracks on copied facts. An admitted empty method adds no primitive
steps and continues the existing pending tasks. A registered primitive with
empty effects still contributes its task and cost when an HTN method orders
it explicitly. GOAP skips transitions that leave the symbolic state unchanged.
Decomposition depth follows the method ancestry of each pending task.
Primitive siblings are processed iteratively into fixed plan storage. Pending
tasks and active method continuations have separate hard bounds. Together with
the work allowance, these limits terminate recursive methods with a typed result.

The local learned-policy reference provider evaluates bounded signed 16-bit
feature and weight tensors with signed 64-bit accumulators. Its cooker checks
the target's explicit interpreter support, fixed storage, exact work allowance,
feature identities and registered output tasks. The cooked model has a
canonical digest covering its schema, selected target and tensor contents.
`LocalLearnedPolicy::EncodeCooked` emits those canonical bytes for a registered
`core.local_learned_policy` file. The Decision Asset Cook host admits the model
against the selected package's explicit interpreter, task declarations and
budgets before publishing it through the ordinary asset transaction. The
Scene and release cook hosts can register the same target-scoped model as an
explicit resource contribution. The native prefab cook composition in `apps/`
obtains the model cooker from the Decision Asset Cook host and registers it
before freezing the catalog. The prefab cook service consumes that catalog
through the ordinary asset cooker contract. The cooker checks the current task
declarations on both fresh inputs and cache hits. An explicitly selected Scene
controller model is admitted from the same verified generation as that
controller's Decision graph. Admission rechecks the model digest, target, task
declarations, and the controller's Blackboard schema when the model declares
one. A model selected for execution requires a Utility controller and a complete
mapping of signed-integer scalar keys in the committed Blackboard schema. The
retained model counts against the Scene's aggregate Decision memory
budget.
Inference submits only a proposal. The decision owner's one-shot request slot
checks the pinned Scene, agent, provider, request and input revisions, model
digest, deadline and current task declarations before returning a task to the
existing decision path. Typed inference failures leave fallback selection with
the owner. An explicitly fed root Utility decision accepts a model preference
only for an eligible authored action in its current Blackboard snapshot.
Inference uses a separate work allowance, and missing, stale, cancelled or
ineligible proposals leave normal Utility scoring in charge. A running action
retains its existing task lifecycle. Fixed-tick Scene execution binds explicit
signed-integer Blackboard keys in feature order. Invalid or missing values
leave selection with Utility scoring. The scheduler admits the combined bound
for feature reads, inference, Utility scoring and the selected task before
executing the model path. Once the root selects an action, subsequent slices
advance the graph without capturing features or consuming model work. In
best-effort mode the scheduler then reserves only the cooked graph bound.
A best-effort slice that can afford the cooked graph but lacks inference work
runs the authored Utility selection. A slice that cannot afford the graph yields
before task execution. Task callback errors from either selection path preserve
their original error code and graph node in scheduler diagnostics while the
operation is live.

Projects opt in using `settings.ai.localPolicy` in `.horo/project.json`.
The profile declares the cook package target, the `int16-linear-v1`
interpreter, the model's interpreter target ID, the model memory and work
limits, and the task IDs the model may propose. An optional
`blackboardSchema` binds the models and tasks to a specific schema. Each
controller entry names its registered model asset UUID and the signed-integer
Blackboard keys in tensor order. The following profile targets a headless cook.

```json
{
  "packageTarget": "headless-null",
  "interpreter": "int16-linear-v1",
  "interpreterTarget": 7,
  "maximumModelBytes": 4096,
  "maximumWorkUnits": 128,
  "blackboardSchema": 11,
  "tasks": [20, 21],
  "controllers": [
    {
      "controller": 3,
      "artifact": "00000000-0000-0000-0000-000000000042",
      "featureKeys": [18, 12]
    }
  ]
}
```

`prefab cook` verifies registered `.horo_policy` files with
`core.local_learned_policy` sidecars against that profile.
Headless and Editor Play apply its bindings to the controllers explicitly
selected for the committed Scene. The Scene scheduler must admit the full
combined per-tick bound at activation.

### Runtime Task & Lifecycle Alignment

Implementation status on 2 October 2026: `HoroEngine::AI` provides the
generation-fenced `AiTaskLifecycle` contract shared by native, script, and graph
tasks. It owns the `Idle -> Running -> Succeeded | Failed | Cancelled` transition,
one immutable terminal result, detached operation context, and post-terminal
cleanup claim. `BehaviorTreeExecutionPlan` and `BehaviorTreeInstance` now provide
bounded deterministic core control flow over those admitted decision bindings.
The executable plan validates typed topology and owns preorder child/subtree and
service ranges. Instances use contiguous state and bounded iterative traversal,
with exactly-once descendant cancellation and task cleanup. Instance-issued
`AiTaskContinuation` values admit bounded, generation-fenced terminal candidates
and coalesced events. The decision owner consumes them through the real evaluator;
workers cannot advance control flow. Explicit `AiTaskJobService` composition uses
the process Foundation JobSystem, finite admission, cooperative cancellation and
owned work/image/callback leases. Shutdown does not wait in normal evaluation;
the host drains callbacks before releasing module dependencies or code. See the
[runtime integration guide](../../guides/behavior-tree-runtime-migration.md) for
explicit parallel, decorator, service, clock, abort and reload semantics.
Concrete task adapters, dependency-frame execution and aggregate scheduling
integration remain separate deliveries.

`DecisionWakePolicy` provides GAI-003.8's owner-thread reactive admission kernel.
It subscribes distinct compiled blackboard keys with precomputed node edges,
coalesces declared perception and exact task-generation events, and admits
finite periodic/polling rules. The decision system remains the sole evaluator:
no observer or worker callback advances control flow. Nonempty admissions freeze
causes in ascending stable node order; events arriving during evaluation remain
pending. A finite per-tick cap prevents feedback from recursively or endlessly
waking a graph. A stable rotating due-rule cursor preserves polling fairness,
while cached deadlines make idle admission independent of graph size. The host
enables service polling only for active owning subtrees and retains provider,
scene-wide execution and cancellation/drain authority. Existing direct evaluator
callers retain their fixed-tick behavior; reactive composition is explicit.
The policy and the allocation-free blackboard binding-fence accessor belong to
`HoroAI`, with unchanged target dependencies and generated header-consumer coverage.
See [Reactive decision wake policy](../../guides/reactive-decision-wake-policy.md)
for lifetime, polling-budget and caller migration requirements.

Headless hosts that deliberately omit gameplay AI compose `NullAiRuntime`. Its
availability is always false and every task admission returns the typed
`ai.runtime.unavailable` failure without starting a lifecycle or fabricating a
successful decision. Focused lifecycle tests use a renderer-, audio-, editor-,
and Scene-independent deterministic harness over small admitted blackboard schemas,
typed agent/task generations, and declared scripted outcomes. The harness hashes
canonical integer bytes and transition facts with fixed FNV-1a and exposes explicit
cancellation, stale-completion, and capacity-rejection fault points.

1. **Standard Execution Context**:
   - AI tasks evaluate through `BehaviorExecutionContext` (extending `BehaviorContext`), granting controlled access to scene resources, typed blackboard views, input, command buffers, and cancellation tokens.
   - `AIDecisionSystem` is the sole scheduling authority in `AiDecisionEvaluate` (ADR-021 `AiDecision`). `AiControllerComponent` and eligible `BehaviorComponent` attachments are inert plan bindings discovered by that system; components do not own runners. Generic `OnFixedUpdate` behaviors still run later in `Gameplay` / `CharacterControllerLocomotion`.
   - `GameplayInputAccess` is inherited for task parity with generic gameplay behaviors. It exposes only read-only semantic actions for possessed/player-controlled entities, never raw device state; NPC-only contexts receive a deterministic empty snapshot.

`AiTaskOperationContext` captures only the persistent task definition, exact
task/agent runtime handles, and cooperative cancellation token. It never retains
mutable Scene state. `AIDecisionSystem` starts the lifecycle and calls
`PrepareResume(FixedTick | Event, activeAgent)` before invoking task code. Detached
worker completions return to that owner and call `CompleteSuccess` or
`CompleteFailure`; both revalidate the exact agent generation and cancellation
token before publishing. Native, script, and graph adapters do not define their
own status vocabularies or terminal-result stores.

Module-originated task diagnostics are captured through the immutable original
scene-owner copier. It copies both the operation identity and the diagnostic
fields into host-owned storage while the module is still loaded, preserving
empty snapshots and their isolation boundary. Copying only the outer operation
context is insufficient: nested shared field storage must not retain a
module-emitted destructor or control block after native image unload. Retained
diagnostics and their final weak owner can then be released after retirement
without pinning the retired module.

1. **Cooperative Asynchronous Task Execution**:
   - While a task is `Running`, `PrepareResume` admits recurring fixed-tick or event resumes until completion or cancellation.
   - Long-running async requests (e.g. `MoveTo` navigation or animation playback) use the captured `CancellationToken`. Cancellation requested before admission, during execution, or after a worker completion is resolved at the serialized owner boundary. Whichever terminal transition publishes first remains immutable.
   - Agent generation retirement publishes `Cancelled(AgentGenerationRetired)` before task-owned resources disappear. The lifecycle owner then claims cleanup exactly once and acknowledges completion after downstream requests and subscriptions are released. Late worker completions cannot replace that terminal result.

1. **Safe-Point Hot Reload And Plan Replacement**:
   - Asset compilation produces a new `CookedDecisionPlan`.
   - Running instances migrate at tick boundaries: compatible active paths retain state; incompatible edits trigger `OnAbort()` on active tasks and restart evaluation from the root node.
   - Stale or invalid plans never replace the active runtime plan and log typed compiler diagnostics.

`BehaviorTreeInstance::Replace` is the existing standalone tree safe-point seam.
Its task-slot reservation is captured at `Create`: an absent
`BehaviorTreeInstanceBinding::availableTaskSlots` means exactly the initial plan's
requirement; an explicit capacity is an exclusive range already reserved by the
host. Replacement revalidates that capacity, integer range and subplan support.
A growing tree cannot claim adjacent identities by resizing an internal array.
Within an admitted range, incompatible replacement prepares node, service,
traversal and async-mailbox storage before cancelling the old generation. Allocation
failure preserves the prior plan, running tasks and continuations. Success retires
removed callbacks/continuations and requires a strictly later evaluation tick;
an event in the old tick cannot execute the replacement. Compatible replacement
retains live task state and its mailbox but obeys the same tick fence.
Executor-reuse checks include exact provider/key bindings and the callback-role
set, so changed node/type bindings cannot execute through the old frozen adapter.
The prepared-executor `Replace` overload installs freshly bound callbacks in the
same storage transaction; it always restarts opaque provider state. The Scene
owner applies the corresponding transaction to complete decision closures.

For an active Scene agent in deterministic scheduling, the Scene owner can
replace a budgeted cooked decision at a completed tick boundary. Admission checks
the exact previous plan, root identity and decision kind. Compatible closures keep
the original provider bindings, running task identities and completion mailbox.
With the same Blackboard schema, values and read leases remain current.
An explicit forward migration can map canonical values to a newer version of
the same authored Blackboard schema. The owner stages the new Blackboard and
scheduler entry before publishing them together. It rejects a live migration
when another active task or sensing owner still depends on the old scope or
when the Blackboard contains read-authorized derived values. A successful
schema change revokes old snapshots, write batches and task reservations.
Restarts reserve a fresh task interval and retire the previous nodes with
`PlanReplaced`. The Scene owner rejects nested replacement during provider
construction and retirement. The replacement first evaluates on the next tick.

A deterministic Scene host can install an owned cooked controller catalog
before initial preparation. Activation and structural admission then consume
that same immutable catalog. A controller replacement validates the exact
expected plan and stages every affected resident before publishing the new
catalog, slot plans and scheduler registrations together. Compatible tasks
continue under their existing identities, and restarted registrations first
run on the next tick. A stale activation candidate cannot publish a previous
catalog, and later structural additions use the new plan. Hosts without the
owned catalog retain their per-agent replacement path. The owned mode requires
the same Blackboard schema and provider generation, and excludes restore,
Perception, reduced populations, query tasks, learned policies and external
intents until those owners participate in the same transaction.

Scene-owned graph composition acquires its exclusive physical task range through
`AiSceneRuntime::ReserveDecisionTaskSlotsAtSafePoint`. Compiler occurrence offsets
are relative to that range; they cannot establish ownership of live Scene task
indices. The move-only reservation captures the actual agent's schema publication
and cancellation ancestry. Failed admission consumes no indices; issued indices
are never recycled, even after a failed graph creation. Zero-task ranges are valid.
`CaptureDecisionSnapshotAtSafePoint` obtains the frozen observation from that same
owner after blackboard synchronization. Both APIs require its actual owner lane.
The reservation overload of `DecisionGraphInstance::Create` checks schema and range
before provider factories, retains the scope, and propagates its independent owner
cancellation to all families and detached continuations. Owner cancellation retires
existing graph tasks without trying to read an already-revoked snapshot. Workers
remain cooperative: they check both operation ancestors and the Foundation job
token at bounded intervals, while image leases pin running callbacks to completion.
The graph's owner-lane observation covers all active occurrences, including
mailbox wakes and the earliest fixed deadline in nested Behavior Trees or
selected Utility actions. Running State Machines request the next fixed tick
so reactive scheduling can continue their update and transition phases.
Retirement hides the closed occurrence's signals. The scheduler admits mixed
closures with a complete work allowance and can restart them at the replacement
boundary, retiring every old occurrence.
Equivalent revisions validate the complete occurrence layout, task range,
provider bindings, state transitions and Utility policies before rebinding any
occurrence. They preserve active call frames, selected Utility actions and
independent mailboxes, including repeated occurrences of the same asset.

1. **Save And Restore**:
   - Under ADR-114, the AI subsystem contributes one owned canonical state adapter to `RuntimeSaveService` and captures state only at the aggregate save snapshot safe point. Component reflection and Scene serialization are not alternate authorities.
   - The bounded base-agent Save record carries `AiCanonicalState` directly. It preserves ordered agents, authored controller identities and complete ordered Blackboard entries. Wire version 1 remains readable for records without entity values. Version 2 projects entity scalars and collection members to a persistent identity and durable generation. The reader checks the wire against the participant schema. Only the exact reconstructed Scene and its admitted identity map can turn a saved reference into a live Blackboard projection.
   - The AI capture adapter binds an explicit current Scene source and checks the Save capture's incarnation, structural revision, owner lane, and storage allowance before copying a record. The product opts in by registering the adapter and using the decoded state in aggregate Scene restore.
   - The Scene activation participant can accept a host-selected decoded population for the exact reconstructed Scene. It projects agents from the reconstructed entity slots, validates the complete saved population by stable agent identity, and stages Blackboards before decision scheduler construction. The Scene publication checks the candidate revision and cancellation again before transferring ownership. Rejected candidates leave live agents and transient work intact.
   - Editor Play binds AI capture and reference projection when the host installs a Save session. Its slot manifest requires the AI record under its declared owner. Workers validate the bounded wire payload. The Scene prehook decodes and resolves references after entity reconstruction, and the final aggregate requires the AI activation participant to have consumed the population. A missing or tombstoned entity, a different durable generation, or a partial AI population rejects the whole load and preserves the prior Scene. Editor Play rejects cross-world restore and Navigation state outside its installed Save scopes. Other hosts must opt in with their own explicit identity and Save policies.
   - This record contains base-agent state only. Decision continuation and perception memory require explicit canonical ownership and product policy before the Save participant can include them.
   - Restore controller and schema-approved Blackboard values exactly after entity resolution. Restart decision tasks at the root and rebuild perception from current observations. Only approved projections survive. Native perception execution without restore support rejects the candidate. A retired required behavior or missing capability prevents publication.
   - Hosts can persist one path goal per controller as a scalar global point or durable entity reference. After activation, resolve the new agent by stable identity and call `RestoreNavigationIntent` with its approved key, current origin and fresh movement policy. A point starts a new MoveTo. An entity requires a current observation of its reconstructed generation before MoveTo or Follow. Pass the resulting request to `AiNavigationMovementTask::Start` for a fresh task. Missing topology, stale frames and missing targets reject the request before query submission. The host can rerun decision selection on rejection. No route, provider handle, timer, task stack or previous cancellation token survives.
   - Shared-world hosts admit this population through `RuntimeSaveSession::CreateSharedWorld`. Only a quiesced server may load. The session rechecks the checkpoint before publication. Decoding the record grants no authority to publish it.
   - Durable state includes plan asset/schema identity, bounded execution-frame stacks keyed by stable `DecisionNodeId`, serializable decorator/timer memory, and schema-approved blackboard values.
   - `JobHandle`, cancellation tokens, path/query handles, pointers, and cooked array indices are transient and never serialized. Restore resolves plans in staging and restarts asynchronous work only after atomic state application. Missing or incompatible plans reset the affected agent to its root with a typed diagnostic.

1. **Blackboard Storage And Typed Keys**:
   - Blackboard state is shared between behaviors and AI nodes:

`PerceptionManager` does not write `AIBlackboardView` directly. At the end of the
Perception phase it publishes immutable staged `PerceptionDelta` records.
`AIBlackboardSyncSystem` alone maps those deltas and last-known facts into
schema-approved keys during `SystemPhase::BlackboardSync`. Decision tasks and
Service nodes consume the committed view and are not alternate writers for this
seam.

```cpp
struct AIBlackboard {
    std::optional<EntityId>        target;
    std::optional<WorldCoordinate> lastKnownTargetPosition;
    std::vector<WorldCoordinate64>   patrolPath;
    uint32_t                       patrolIndex;
    float                          alertLevel;
    AIState                        currentState;
};
```

Navigation commands (move-to, follow, patrol) are issued from behavior nodes
and executed by the navigation system.

### Canonical Base State And Internal Restore

`Horo/AI/AICanonicalState.h` is the sole implemented canonical base-state model
owned by `HoroAI`: `AiCanonicalState` contains stable-identity-sorted agents,
`AiAgentCanonicalState` retains authored identity/policy and active/disabled lifecycle,
`AiBaseControllerCanonicalState` retains the authored controller binding, and
`BlackboardCanonicalState` retains complete schema-keyed owned values, including
explicit absence for optional keys. Runtime inspection records and worker blackboard
snapshots remain process-local observations, not persistence alternatives. This base
slice does not serialize decision execution frames or define decision-plan replacement;
GAI-003.11 owns that separate lifecycle. No save-slot, file, or container format is added.

`AiSceneRuntime::CaptureCanonicalState` captures this model at the aggregate snapshot
safe point using a current RuntimeScene borrow. Save, reload and reconstruction consumers
use `PrepareRestoreAtSafePoint` and `CommitRestoreAtSafePoint` on the same AI owner.
They explicitly select the destination AI/Scene binding; canonical source state cannot
select a runtime generation. The complete population must match admitted authored
agent/controller identities. Restore never modifies Scene components or authoring assets.
Entity-valued blackboard projections require live destination entity generations;
reconstruction adapters must resolve/remap their stored projections before staging.

Restore is bounded load-time owner-thread work. Preparation validates the complete source
layout and stages detached blackboards, including read-only values. A version change
requires one inert direct forward `BlackboardSchemaMigration` with an admitted source
schema. Unspecified keys retain stable identity; explicit mappings rename or discard keys;
added target keys use valid target defaults. Invalid types, collisions, implicit loss,
newer/unsupported source versions and ambiguous migrations fail with typed diagnostics.
Type conversion and multi-hop migration are not inferred. Integrations may explicitly
compose a direct migration for each supported prior schema version.

Commit revalidates the borrowed Scene structural revision, current owner/agent generations,
AI publication and mutation revisions, schema/instance generations, and cancellation before
any live change. Failure or candidate destruction preserves all prior canonical values,
authored bindings and transient work. Success cancels old task generations and invalidates
blackboard observers/leases before swapping preallocated replacement storage; task slots
are never reused by restore, and asynchronous work restarts through the existing task API
only after publication. Task/query/provider handles, callbacks, cancellation tokens and
runtime fences never enter the canonical model.

The new public model is owned only by `HoroAI`; its header consumer is generated from the
public-header ownership registry. Existing activation/task/blackboard callers require no
migration. Future save adapters consume this value model rather than introducing parallel
AI state storage. The Scene borrow remains alive until commit/rollback, and all capture,
prepare and commit operations run on the simulation owner thread.

Restore preparation is const: it stages detached state without publishing changes to the
AI owner. Calls through `AiSceneRuntime` remain source-compatible; explicit member-function
pointer declarations for preparation must include the const qualifier. Restore candidates
remain runtime-created only: an inaccessible construction token permits RAII allocation
without exposing a consumer path to forge partial transactions. Integrations obtain them
from `PrepareRestoreAtSafePoint`, never by direct construction.

### Perception Save And Restore

The AI subsystem's ADR-114 canonical adapter contributes its versioned perception
state. `PreserveMemory` captures durable sense/tag data,
stable source references where available, last-known position/velocity, strength,
and simulation age; `ResetOnRestore` explicitly opts ambient agents out.

Raycast queues, scheduler buckets/deadlines, raw entity generations, and in-flight
event buffers are transient. Restore resolves stable sources during staging,
retains last-known facts when a source no longer exists, republishes restored
deltas at the first `BlackboardSync`, and resumes decay from saved simulation age
without applying wall-clock offline time.

## Crowd Simulation

[ADR-109](../../adr/109-avoidance-crowd-and-renderer-independent-budget.md)
separates route/corridor and preferred-velocity production, local safe-velocity
computation and Character/Physics movement. NavigationRuntime owns logical agents,
immutable fact batches, project-profile admission, stable scheduling and
`NavIntentCommit` publication. An optional `INavigationCrowdBackend` owns only its
private bounded safe-velocity kernel/state; Character/Physics remains final
collision, velocity and transform authority.

When that backend is composed, group coordination may request:

- Local steering and dynamic avoidance
- Safe-velocity evaluation for Gameplay-authored formation/lane preferred velocities
- Bounded density facts used only by the local solver

`NavigationCrowdSnapshot` is the NAV-006.2 owner-safe-point fact boundary below
the coordinator. It combines an exact immutable logical-agent publication,
the same Scene/world dynamic-registry publication, committed per-agent motion
samples, and authored profile fact caps. It owns contiguous agent, neighbor,
boundary, and cell arrays; workers retain the snapshot, not Scene/registry
pointers. Ground-plane XZ cells, distance ties, and source identity order are
stable for both best-effort and deterministic-qualified capture modes. Searches
scan occupied cells rather than walking empty coordinates, so a neighborhood
radius may exceed the cell size. Enabled
obstacles and exclusion modifiers contribute finite planar segments; cylinders
use a conservative enclosing square, not provider-native geometry. Segment
selection also respects the source's vertical extent. Missing or
malformed samples, mismatched generations, and work/storage ceiling failures
reject the whole capture. Per-agent and per-profile omitted-fact counts expose
quality-cap truncation; capture never silently truncates global storage. Result
publication still rechecks the captured Scene/world binding, dynamic revision,
agent generation, and tick. This additive runtime contract does not change
existing agent-registry callers; hosts opt in at their fixed-tick capture point.

NAV-006.5 adds a distinct avoidance-layer table to that same immutable capture.
Each project-stable layer identity occupies one fixed bit, and each agent's
owner-supplied policy declares its own layer, a directed mask of layers it steers
around, and a finite right-of-way priority in [0, 1]. The table and every enabled
agent policy are validated together; an empty table means only the built-in
default layer. Empty or undeclared masks, duplicate identities/bit positions,
and non-finite or out-of-range priorities reject the entire capture. The mask
filters local-steering neighbor facts directionally: A may account for B without
B accounting for A. Priority only biases how strongly the optional sampler
favors an agent's preferred velocity; it does not remove admitted collision
checks, grant Gameplay/Network authority, alter registration or scheduling
priority, or supersede Character/Physics collision authority. The host supplies
one complete policy set after the owner safe point for a declared fixed tick;
workers retain the old complete snapshot until a new tick capture succeeds.

```cpp
struct CrowdAgentConfig {
    float    neighborRadius;
    uint32_t maxNeighbors;
    float    avoidanceRadius;
    float    maxSpeed;
    float    maxAcceleration;
};
```

The 1.0 best-effort provider is ADR-104's optional DetourCrowd adapter. Horo does
not call it ORCA/RVO or promise collision-free motion, and it cannot satisfy the
initial deterministic tier. Horo ships no separate ORCA/RVO kernel for 1.0.
Deterministic simulations either compose a separately qualified provider, use the
declared collision-safe no-avoidance policy or fail admission when avoidance is
required.

`NavigationCrowdAvoidance.h` is the additive provider-neutral solver contract.
Hosts compose `CreateRecastDetourCrowdBackend` before activation; NavigationRuntime
does not link the concrete provider. One request identifies a snapshot agent and
finite preferred velocity, speed, acceleration, step and horizon limits. The
provider privately samples the pinned Detour obstacle-avoidance kernel with
snapshot-owned agent circles and conservative static segments, then checks the
sampled desired velocity against the finite envelopes and conservative swept
facts. A sample it cannot validate is an explicit zero-desired-velocity
`CollisionSafeStop`, not a successful sample or a guarantee that moving Physics
can brake instantly. Truncated facts, unsupported execution mode, native
capacity contention and numerical failure also yield typed stop reasons. Invalid
request values fail admission. The returned binding, dynamic revision and capture
tick are publication evidence, not a currentness assertion; the NAV-006.4
coordinator must check them again at `NavIntentCommit`. Native `dt*` types remain
private to the optional provider. Existing snapshot and query callers need no
migration; host composition opts in explicitly. The separate
`HoroNavigationCrowdDetour` library depends on `NavigationRuntime`'s narrow
public crowd contract, never the reverse. Path-only consumers of
`HoroNavigationRecastDetour` do not link DetourCrowd.

Scale (`CrowdSmall`, `CrowdMedium`, `CrowdLarge`, `CrowdDedicated`) and quality
(`AvoidanceOff`, `AvoidanceConservative`, `AvoidanceBalanced`, `AvoidanceDense`)
are independent project dimensions with exact finite capacity, fact, work, memory,
batch and result-age envelopes in ADR-109. Best-effort selection uses authored
priority, deadline age and stable agent ID; camera visibility/render LOD and
graphics backend are never inputs. Late/unselected work has bounded validated
velocity reuse followed by the configured collision-safe fallback.

### Preferred-to-Safe Velocity and Character Feedback (NAV-006.4)

`NavigationVelocityPipeline` is the additive single-agent NavigationRuntime
owner boundary above `NavigationMovementController`. The host composes it with
the exact registered agent, Scene/world binding and a nonzero Character
incarnation/reset revision. `Prepare` advances the real movement operation at
the declared fixed tick and emits a typed preferred-velocity request over an
exact pinned `NavigationCrowdSnapshot`. Workers execute the host-selected
`INavigationCrowdBackend` through the existing JobSystem; they retain immutable
work/capture values and never access the pipeline, controller or live Scene.
The shared application motion owner splits preparation from solver completion.
It retains one exact request, rechecks AI execution before admitting motion, and
withdraws unconsumed work on retirement. The inline host uses these same phases.

`NavigationCrowdBatch` groups best-effort requests by the capture's ordered
spatial cells and schedules contiguous whole-cell ranges on independent,
host-selected solver instances. The Navigation owner can collect the result once,
at the capture's fixed tick and with the same snapshot. Pending work, cancellation,
stale capture, or an invalid solver result cannot expose a partial batch.
Collection passes detached results to the per-agent publication checks.
An explicit Headless best-effort worker policy reuses the process decision
JobSystem. It dispatches after decision intents and polls after Gameplay and
Animation, before Character. A full queue or a batch still pending at the
cutoff produces a zero-motion command against the same tick. The task stays
active and can submit again on the next tick. Other admission errors retain
their scheduler identity. Worker solver slots are independent and support overlap with retirement
of an earlier cancelled tick. An aborted tick or Scene retirement withdraws
unconsumed work.

The deterministic owner can run a complete capture through
`NavigationCrowdBatch::RunQualified`. It compares the provider record with
the host's verified build/platform, topology, profile and golden-evidence
fingerprints and pins the current topology generation and fixed delta. One
request per captured agent and complete neighborhood facts are required.
Execution follows spatial cell and agent order without consulting worker
completion. Cancellation or a malformed result withdraws the entire tick.
Detour continues to use the best-effort entry point.

The optional `NavigationCrowdDeterministic` provider tries a fixed sequence
of planar velocity targets within the admitted speed and acceleration envelope.
It shares swept neighbor and boundary validation with Detour and publishes
an explicit stop when no candidate is valid. The factory requires the built-in
algorithm fingerprint and a host-verified qualification record. The numeric
scope is same-build and same-platform with round-to-nearest arithmetic.

A Headless host can supply that qualified provider together with its admitted
record. The fixed owner prepares Character work after decision intents, solves
the complete capture, and publishes prepared motion after Gameplay and Animation
only if the original world and topology are still active. Captured agents
without pending motion take part in avoidance without receiving a Character
command. A static cooked Headless world can opt into fixed-owner Recast/Detour
paths with `--game-navigation-path-fixed-owner <filter id> <deadline ticks>`.
The coordinator runs bounded path batches on the fixed owner, stages the
candidates, and publishes through the ordinary tick and generation fences.
Worker queue availability cannot affect this mode. Deterministic decisions that
issue Character motion also require the qualified crowd policy. Best-effort
worlds continue to dispatch through the process scheduler.

Headless replay compares fixed-owner path observations at their publication
tick and topology, using a profile that binds the cooked surface and any
admitted crowd qualification. The same replay window carries achieved
Character motion from canonical Physics. Best-effort path evidence retains
its diagnostic-only scope and original portable schema.

An opt-in best-effort Headless crowd policy admits work from committed
gameplay distance, region membership, and gameplay pins. Unknown relevance
preserves full cadence. Promotion takes effect immediately and demotion needs
consecutive observations of the same lower tier. Reduced agents run avoidance
at their authored tick interval. Between solves, and in the path-only tier,
route maintenance continues with a fresh zero-motion command. Character
feedback from that scheduled hold does not count as a blockage.

Suspension withdraws pending route and avoidance work, clears transient
feedback, and preserves the registered agent, goal, deadline, and Character
binding. The actor stays in other agents' avoidance captures. Promotion
resumes from its committed position with a fresh route request. This policy
does not take renderer visibility as input. Qualified fixed-owner crowd
execution continues to use its recorded complete-capture contract.

When a best-effort capture provider fails or reports capacity exhaustion, the
headless host fails the active unsuspended motion tasks that require that
capture. Other fixed stages continue. The host retains no snapshot or motion
publication for the failed capture. An invalid, foreign, or wrong-tick snapshot
fails the fixed tick, as does a failed qualified fixed-owner capture.

The best-effort worker host can opt into authored per-tick and per-cell solve
limits. Unserved demand carries its original age with the registered agent
across captures and cell changes. The oldest requests enter the bounded batch
first, with stable cell and agent order for ties. A consumed provider result
resets that agent's wait. Truncated input, deferred demand and missed results
produce fresh zero-motion commands at the ordinary Character cutoff.

Queue pressure, provider scratch pressure and missed cutoffs reduce the next
attempt toward one agent and one job. Complete service restores capacity
gradually within the authored ceilings. Each tick uses only its latest demand
and makes one admission attempt. Authority-world health exposes bounded wait,
deferral, truncation, queue, provider and cutoff counters for the committed tick.

An authority host can opt into crowd profiling in the motion policy. The
committed health report exposes aggregate agents, spatial groups, neighbor
facts, omitted facts, safety stops and blocked-progress recovery. Solver
duration measures the longest observed inline solve or completed worker job,
or the qualified owner pass. Worker duration excludes time spent queued.
These measurements stay outside replay digests.

The host pins at most one existing immutable capture and copies spatial group
and agent rows only on request. Positive caller limits are capped at 128 groups
and 512 agents. Rows follow capture cell and agent order, and the result
marks omitted rows. It carries the exact Scene, topology, dynamic overlay
and tick identities. Retiring or replacing the source invalidates subsequent
reads. A failed or withdrawn fixed tick discards its profiling and debug source.

At `NavIntentCommit`, `Commit` accepts only the latest pending work at the same
capture tick, exact agent/binding/dynamic revision and pinned capture identity.
The fresh world/path observation revalidates logical agent registration, live
world authority and corridor currency. Cancellation, reset, operation
replacement, topology changes and shutdown cannot authorize a late solver
result. Malformed, non-finite, non-planar, over-speed or over-acceleration samples
fail before publication; explicit solver stops publish zero desired velocity.
Nonmoving operation states cannot be reactivated by a worker velocity. An
absent/rejected publication requires the host to submit zero desired motion.
The pipeline neither applies displacement nor writes a Transform;
Character/Physics is the only collision and movement commit authority.

Character returns finite achieved displacement and blockage for the exact
published operation, path, tick and Character revision. Duplicate, stale and
foreign feedback is rejected. Only the immediately following fixed tick may
consume it. Consecutive blocked low-progress acknowledgements trigger one
coalesced repath after a bounded threshold and fixed cooldown; progress or a
missing acknowledgement resets the consecutive count. The movement operation
retains its finite total-query ceiling and deadline. A stalled corridor is
withdrawn while the replacement query is pending, so repath cannot keep
publishing the old motion. Solver failure/cancellation uses `CancelPending` to
retire its exact work without motion publication. There is one work/capture
slot and one feedback slot; steady publication and feedback add no heap
storage, waits or unbounded queues.

Replacing the movement goal retires the prior operation's pending velocity work,
publication and feedback history at the next owner Prepare, without fabricating
a new Character incarnation. Late old-operation results and feedback remain stale.

Teleport or Character replacement calls `Reset` with a fresh post-reset
observation and strictly newer revision. It invalidates the movement corridor,
arrival acknowledgement and pipeline work/feedback/blockage history while
preserving the active goal and operation query/deadline bounds. `Retire`
permanently closes only the velocity pipeline; the host separately drains the
movement controller and coordinator through their existing lifecycle. No
unpublished lifecycle API is required. Existing movement feedback aggregates
keep their defaults; additive displacement/repath fields and the public-header
consumer document the migration seam. Vertical corridor steering is explicitly
unsupported by this planar avoidance pipeline, rather than silently dropping
its vertical component.

Formation, density and corridor-formation policy remain Horo Gameplay/AI
orchestration above the provider. Traffic/road lane graphs are a separate future
navigation domain, not a crowd flag. Products needing only grounded paths do not
link or allocate DetourCrowd.

Gameplay formation preparation joins the intended member roster to the current
Navigation agent publication. A live preferred leader anchors line, column,
wedge, or custom offsets. Leader loss selects the first live handle in stable
order. Replaced or disabled agents receive no slot, and a custom layout with
insufficient slots reports unassigned members. Each plan owns its group revision
and exact Scene binding. Background resolution projects each slot through a
pinned Navigation world and requires a complete path using the member's
registered traversal filter. Off-mesh or duplicate projected slots leave their
members unassigned. The result carries the exact topology generation and
remains subject to owner-cutoff validation before movement admission. The
member's existing Gameplay Navigation grant accepts only its own slot under the
active group revision and topology. The target preserves the captured root
offset above the projected ground. A group movement owner replaces revisions
at the same cutoff, cancelling its earlier moves before admitting replacements.
Repeated revisions do not restart movement. Missing grants and refused
requests remain visible alongside successfully started members. External
tactical requests retain their own cancellation scopes. Character remains the
owner of achieved movement.

Gameplay can opt a crowd profile into route-speed modulation by setting
`densitySaturationNeighbors` and `minimumDensitySpeedScale` in
`NavigationCrowdProfileFacts`. Scale interpolates from full speed to the
profile floor using the exact relevant-neighbor count, including neighbors
omitted from solver storage. The owner scales the corridor's preferred
velocity before avoidance, preserving its direction. The local solver cap
also falls with density. A bounded braking allowance lets an agent already
above that cap decelerate without exceeding its original speed or acceleration
limits. The default profile leaves speed unchanged.

Velocity publications also expose whether exact Character feedback showed a
stall or triggered the existing cooldown-limited repath. This reports the
owner's recovery decision at the same tick as the resulting motion intent.

Factory admission remains the only external construction path. The exact final
pipeline type uses `std::make_unique` with a private nested, nonaggregate
construction key whose default constructor is private and copying is deleted.
The key is neither issued nor stored; the keyed constructor borrows it only
during factory construction. Existing `Create` callers do not change. Public
consumer assertions reject the previous unchecked argument list, inaccessible
key naming and anonymous `{}` construction, without a derived enabler, custom
deleter or additional allocation. Explicit optional `has_value()` checks retain
presence semantics, including an engaged tick zero; this is clarity, not a
claimed correction to the contained zero value's previous behavior.

## Asynchronous AI Tasks And Job System Integration

Asynchronous AI workloads—such as NavMesh pathfinding, best-effort crowd batches,
perception visibility raycasts, and tactical environment queries—must execute
through the Foundation `JobSystem`:

- **Single Task Scheduler**: AI subsystems must not instantiate private worker thread pools or bespoke background task runners.
- **Scene-Scoped Cancellation**: Every async AI job captures a `CancellationToken` bound to the active `SceneRuntime` generation. When a scene unloads or transitions, all active AI jobs are cancelled immediately.
- **Worker Thread Invariant**: Background AI jobs never mutate scene ECS components or live blackboard instances directly. Completed results (e.g. `PathfindingResult`, visibility test results) are queued into thread-safe result buffers and applied to agent memory on the main simulation thread at designated phase safe points.

### Scene AI Owner Lane

The host creates `AiSceneRuntime` on its simulation owner thread. Moving the C++
value preserves that identity. Live activation, task and agent mutation, restore,
and snapshot capture refuse calls from other threads before reading the active
publication. Workers can process detached snapshots or submit the typed task
results their host admitted. They cannot acquire a live Scene capability. The
owner closes the runtime and destroys it and its activation candidates on the
same lane. C++ consumers must rebuild for the private runtime layout change.

### Fixed-Tick Agent Work Admission (GAI-001.8)

`AiTaskScheduler` in `HoroAI` is the scene owner's cooperative admission policy
above the existing Foundation `JobSystem`, not a worker executor. The host
composes it through `AiSceneRuntime::ConfigureTaskSchedulerAtSafePoint`, binds
exact active agents with `RegisterDecisionAtSafePoint`, and calls
`EvaluateAtDecision` in `AiDecisionEvaluate` and `CommitAtIntentDispatch` in
`AiIntentDispatch`. Restore, scene replacement, disable, structural retirement
and shutdown fence retained decisions and intents and cancel their workers.
When a registration retires, the scheduler discards results waiting for its
next owner pump, even if the worker finished before retirement. Worker tracking
and image pins are retained until the job settles.
The process JobSystem and worker-owned image pins must drain before code unload.

An attached agent can suspend through the simulation relevance policy while
retaining its registration. Detaching its cell or replacing the root Scene
retires the registration and cancels its owned tasks and staged intents.
Reattaching reconstructs the agent from the admitted Scene data with a fresh
runtime handle, task generation, and perception source. Canonical state
migration uses the explicit restore or decision reload path. World-cell
reattachment does not transfer transient task handles or remembered sources.
Perception registers against the current structural hierarchy. Navigation
coverage is reported independently of the cell's geometry and sensing data.

Structural callers can stage a complete scheduler population change at the owner
safe point. Admission checks the population that would remain after exact
generation retirements and reserves the final deterministic allowances before
publishing any registration. Publication removes retired handles and signals
their worker cancellation before Scene commit. Evaluator cancellation runs
only after all Scene owners have published. Abandoning the staged candidate
keeps existing handles, budgets and callbacks intact.

Blackboard schema assets use the versioned semantic .horo_bb payload and
project asset type core.blackboard_schema. Their immutable cooked schema
retains stable key IDs, types, defaults, access, and version policy. The source
codec also accepts an authoring envelope with an ordered list of stable key IDs
and optional labels. Existing semantic-only assets remain readable. Cooking
validates both representations and emits the existing semantic-only payload.
Decision cooking captures authored schemas from the pinned registry and records the
selected schema asset dependencies. Duplicate semantic schema versions reject
the capture. The cooker and runtime fingerprint the same canonical schema
fields. Configured headless admission can therefore resolve schemas from the
verified committed generation when no in-memory schema catalog was supplied.
The exact native provider generation still comes from the host.

The configured headless authority can explicitly select committed decision assets
for controller identities. An authored initial Scene supplies the graph identity,
decision family and stable schema identity when the host has no separate
controller descriptor. Unresolved explicit bindings can use declarations from
the exact selected initial World cell or first live demand on standalone. The
mount verifies that cell's committed identity before admission and reuses the
decoded payload in its ordinary publication transaction. Later cells can attach
an admitted controller through the structural fence. All declarations of a
selected controller must agree on graph, family and schema. Prefab-only
controllers and optional Perception endpoint metadata still need an explicit
project descriptor. Selection uses the full
project AssetId and verifies the cooked plan against that declaration and the
captured compiler environment. The shared
initial and structural Scene owners retain the executable closure with its root
bindings and recheck provider currentness at publication. A missing selected
artifact rejects startup. An invalid authenticated payload preserves the codec
error. A selected Decision closure binds only the cooked queries it references.
When the closure needs a query, the host checks the verified generation's query
recipes for structural validity and unique semantic identities before binding
the selected providers. A valid unreferenced recipe requires no live provider.
An additional deterministic execution policy turns bounded
decision closures with an authored execution task into Scene-owned scheduled
decisions. Initial activation and prefab creation reserve the exact agent's
blackboard, task slots, evaluator and slice allowance within the aggregate
publication. Rollback leaves the live scheduler and task-slot allocator
unchanged. Prefab retirement revokes the task scope at publication and
cancels running work after Scene commit.

The configured authoritative headless owner evaluates and dispatches those
decisions on its actual fixed clock before Gameplay. A same-tick downstream
retry does not replay a completed AI slice. The current cooked executor
has no Scene command writer, so its dispatch commits no typed gameplay
intents. The compiler charges graph evaluation, retirement, potential ancestor
resets, action selection, state transitions and child dispatch across the closure
before the first callback.

Each registration owns one coalesced wake slot. Existing `DecisionWakePolicy`
requests can be forwarded as typed `DecisionWakeReasons`; activation, blackboard,
perception, task completion and explicit requests bypass cadence. Fixed-tick
polling coalesces missed intervals without catch-up. Authored priority, overdue
age and persistent `AgentId` determine stable admission independently of registration
order. After the declared starvation age, overdue agents precede ordinary priority.
When the command budget defers an intent, `AiDecisionSliceContext::tick` retains the
original evaluation tick. At commit, `dispatchTick` identifies the fixed tick that
grants the command allowance. Navigation validates the queued continuation against
its evaluation identity and uses the dispatch tick to resolve current owner
observations and admit movement. Custom scheduler consumers should rebuild with the
updated context layout and use `dispatchTick` for current-phase admission.
`AiSchedulingReport` exposes starved/deferred, exhausted/yielded, failure and
cancellation counts plus the original first callback error and its exact agent
generation, authored identity, and phase. A flat Behavior Tree also preserves
its first `Start` or `Resume` result error as advisory evidence for the cooked
graph and node. A normal `Failed` task state still participates in selector
fallback. A raw provider error preserves that same branch behavior and remains
available for diagnostics even when a fallback succeeds. Fatal evaluation or
commit failures take precedence in the Scene's completed report.
The scene owner reads the completed tick after dispatch. Its detached diagnostic
retains the error after entity retirement, with a target only if that generation is live at
capture. Navigation revalidates the copied entity against the current Scene
before applying a selection.
Native consumers rebuild against the extended scheduler report and evaluator
interface. Existing evaluators inherit the empty advisory implementation.

Recovery follows the lifetime that admitted the work. Navigation and gameplay
capability admission reject unavailable services or full request storage with
typed errors. An admitted query retires on cancellation or stale inputs and
keeps provider failures on the requesting task. Cooperative scheduler yields
use the next admitted slice. A failed callback follows the owning node's
terminal or fallback policy. Native sensing suspends the failed listener for
its activation lifetime. A rejected query output remains on the owning task
through its next decision evaluation. These failures leave unrelated Scene
owners and their budgets active.

Positive finite per-agent and global evaluation/work/command/submission limits
are validated before registration. Deterministic admission requires interval one
and reserves the complete work, command and evaluation allowances for every
registered agent within the global envelope; oversubscribed registration fails
explicitly instead of accepting agents that would later be skipped. The host
binds all active controllers before entering fixed simulation. Each
consecutive deterministic tick evaluates that admitted population once in stable
authored `AgentId` order; priority, cadence skips and starvation promotion apply
only to best-effort mode. An undrained deterministic command batch fails admission
of the next tick with `SchedulerBudgetExhausted`, rather than silently skipping
its agent or borrowing future tick capacity. `AiWorkBudget` is cooperative: a provider
must consume before every bounded node/query/command step and check cancellation
between steps. It does not preempt arbitrary C++ code or bound the elapsed time
of a single step. A slice is reserved before invoking callbacks; repeated calls
in the same tick cannot renew allowances. A single-occurrence cooked Behavior
Tree can reserve its bounded priority, traversal and service work before
starting the tick. If the allowance is insufficient, the graph preserves its
continuations and does not advance its evaluation tick. The scheduler still
owns cadence. Other cooked shapes need separate budgeting contracts before
they can use this entry point. Incomplete command batches retain their
bounded storage and fence further evaluation until drained; no command or decision
catch-up extends the tick. Hosts provide an executor with immutable frozen inputs
and preallocated resumable state/intents; its owner-only commit queues Scene
commands at the safe point instead of mutating ECS from a worker.

Best-effort `SubmitWorker` accepts only precomposed `AiWorkerSliceLease` work
implementing `IAiBudgetedTaskJob`. Its finite cost is charged from the executing
owner slice before admission, and the worker receives its own non-copyable
allowance. Over-budget attempts produce a typed `SchedulerBudgetExhausted` task
failure. Per-agent retained-work and per-tick submission limits and the shared
service capacity also apply; cancelled running jobs retain capacity until terminal.
Completion remains a candidate in the existing continuation mailbox: only owner
evaluation advances task state. Deterministic full-rate mode deliberately rejects async
worker submission with `SchedulerWorkerUnsupported`; the host uses bounded owner
slices so worker completion timing cannot affect declared deterministic flow.

This is an additive public contract owned by `HoroAI`; scene composition methods
belong to `HoroAISceneIntegration`. Existing tree, state-machine and task-service
callers retain their contracts. Hosts opting into scene-wide scheduling must bind
one executor per exact live agent, forward coalesced wakes, call the two declared
phases and recompose/rebind after restore or scene replacement. Scheduling state,
worker leases and outstanding intent batches are transient and never serialized.

## Debugging And Visualization

The owner can opt an admitted EQS execution into a bounded preview. The preview
samples stable generator indices across the generated list and reports completed
test decisions, normalized contributions, and the ranked winner prefix. Live and
authoring previews count each evaluated candidate once by final score status,
including candidates outside the sample. Cache hits and read-authorized outputs
omit this breakdown. Native snapshot consumers must rebuild for the added counters.
The preview omits
raw provider readings, context values, actor handles, and provider error text.
An explicit owner grant allows generated world points to be drawn. Reads mark
retired authority as stale and suppress point geometry in that state. The copied
snapshot is presentation data and carries no authority to navigate an entity.

[ADR-110](../../adr/110-navigation-editor-surface-and-command-ownership.md)
maps navigation tooling onto the shared editor architecture. A persistent
`NavigationDefinitionDocument` and ordinary `SceneDocument` commands own authored
definition/Scene intent. The dockable `NavigationTab` is a closed-by-default query
and action projection; ADR-106 `NavigationBakeService`/`OperationStore` owns every
accepted bake, so panel hide/close never cancels work or publishes an artifact.

Live inspection uses a bounded backend-neutral `INavigationInspectionQuery` over
immutable world/topology/overlay/profile generations. Viewport overlays consume
neutral debug primitives and own presentation state only. UI callbacks and provider
extensions receive no mutable runtime/provider/native object; authorized debug
actions use typed application/runtime commands at declared safe points. Navigation
surfaces use the shared design system and localization catalogs.

- NavMesh visualization overlay (walkable areas, obstacles, off-mesh links)
- Path visualization (active paths with waypoints)
- Perception visualization (sight cones, hearing radii, known stimuli)
- AI debug panel (blackboard inspector, behavior tree state, active path)
- NavMesh generation diagnostics (build time, coverage percentage)

The closed-by-default `GameplayAiTab` reads bounded immutable, generation-scoped
runtime snapshots. Hiding/closing it stops polling and releases leases only; it
cannot cancel tasks, EQS work, simulation or PIE. Authorized developer mutations
are typed, permissioned runtime commands committed at fixed-tick safe points, never
direct widget writes. Provider UI remains inert metadata/host-rendered schema.

## Simulation Lifecycle And Fixed-Tick Phase Ordering

AI simulation executes as a fixed-timestep pipeline within the engine's fixed
update loop, defined by [Runtime Lifecycle Architecture](./runtime-lifecycle.md).
The four AI/navigation stages below implement the corresponding ADR-021 coarse
groups; they are not a complete engine tick or a second scheduler. Gameplay
command staging and the Animation/Character/Physics owners continue in the
canonical Runtime Lifecycle order. Authoritative Animation pose/root motion is
prepared before Character movement and the single Physics step; post-Physics
Animation overrides follow Character finalization. A variable-rate presentation
bridge consumes only the subsequent committed publication:

```text
PerceptionSensePoll
        |  (Raw sensory stimuli buffers)
        v
  BlackboardSync
        |  (Committed agent knowledge & alerts)
        v
AiDecisionEvaluate
        |  (High-level action & movement intent)
        v
 NavIntentCommit
        |  (Pathfinding queries, steering & avoidance velocity)
        v
 Gameplay command staging
        v
Authoritative Animation pose/root motion + frozen Character query evidence
        v
CharacterControllerLocomotion: bounded query movement + staged commands
        v
 Physics: apply commands and step once
        v
 Character support/root finalization (no second movement)
        v
 Typed post-Physics Animation overrides
        v
 Deferred structural commit + atomic subsystem/transform/event publication
        v
  RenderExtraction  (variable-rate presentation bridge; not a numbered phase)
        |  (Immutable presentation snapshot)
```

### Phase Contracts And Invariants

The first four contracts describe AI/navigation work inside the host's fixed
tick. The fifth describes the Character owner boundary, not an immediately
adjacent scheduler phase: authoritative Animation preparation precedes Character
movement, and Physics completion precedes finalization. The numbering below is
explanatory, not a new engine phase enumeration. `RenderExtraction` is the
following variable-rate presentation bridge.

1. **`PerceptionSensePoll`**:
   - Gathers bounded spatial candidates and admitted Gameplay hearing, damage, touch/proximity and team deliveries into staged per-agent stimulus buffers. Team topology and relay selection remain Gameplay-owned.
   - Operates as a read-only pass over current spatial/Physics evidence and captured Gameplay event batches; Audio-renderer queues do not authorize hearing or team observations.
   - Editor Play and authoritative headless composition can supply an explicit Gameplay producer on the sensing lane. It captures admitted deliveries against the current Scene view and the spatial snapshot published for that tick. The view-bound batch expires on structural publication, and an absent producer or batch leaves native sensing active.
   - A native provider fault in a current Scene suspends its exact listener instance until activation is replaced. The sensing owner withdraws that listener's observations and publishes the corresponding decision wake. Healthy listeners and other recipients continue within their budgets. Queries return the original provider fault when the recipient has no healthy listener. Scene or policy failures still fail the poll.
   - Invariant: Does NOT mutate agent blackboard state, behavior tree node states, or world transforms.
2. **`BlackboardSync`**:
   - Ingests staged stimulus buffers into each agent's `BlackboardState`.
   - Evaluates stimulus decay over time, updates last known target locations, adjusts agent alert levels, and processes incoming team/squad broadcast events.
   - A rejected EQS destination write remains attached to the exact task and is reported with its original cause when that task resumes. The owner does not retry the rejected output or interrupt publication for unrelated agents. Rebuild native consumers of the updated `DecisionQueryTask` type.
   - Invariant: All blackboard mutations are completed within this phase; blackboards become read-only during subsequent decision evaluation.
3. **`AiDecisionEvaluate`**:
   - Evaluates behavior trees, finite state machines, or utility AI models against current blackboard state.
   - Selects agent actions, targets, and tactical states.
   - Lua decision callbacks report an instruction cutoff as scheduler budget exhaustion, an allocation refusal as task capacity exhaustion, and an invalid result or runtime script error as a callback failure. The decision graph owns fallback selection. Decision VMs omit `pcall` and `xpcall` so the host can enforce the instruction cutoff through the entire callback. Existing decision scripts using these functions should express recoverable conditions through ordinary return values or graph branches.
   - Invariant: Pure decision evaluation. Does NOT directly manipulate physics bodies, apply forces, or invoke rendering commands. Emits high-level movement/action intent.
4. **`NavIntentCommit`**:
   - Translates movement intent into concrete navigation actions: submits asynchronous pathfinding requests, follows active waypoints, and evaluates the selected local safe-velocity capability.
   - Computes desired kinematic horizontal/vertical velocity vectors for character locomotion.
   - Invariant: Submits desired velocity to character controllers without stepping the physics world directly.
5. **`CharacterControllerLocomotion`**:
   - Consumes admitted movement intent and pre-Physics Animation/root-motion evidence. The Character owner performs bounded query movement and stages its root/Physics commands.
   - The Physics owner applies commands and steps once. Character support, attachment and authoritative collision-root transforms are finalized from the completed results without a second move.
   - Invariant: AI and Navigation neither step Physics nor publish partial Character transforms. The host publishes committed subsystem state after post-Physics Animation overrides and deferred structural changes.

### Animation And Physics Owner Boundaries

Animation is not a single AI-owned phase after locomotion. The canonical
[Runtime Lifecycle simulation tick](./runtime-lifecycle.md#simulation-tick)
prepares authoritative pose/root motion before Character movement and composes
typed Animation overrides after Physics and Character finalization. Variable-rate
pose interpolation cannot emit authoritative root motion or step Physics.
AI emits typed intent/parameters; the composed host retains these owner boundaries.
This mapping does not change an ADR's acceptance status or qualify a product AI
dispatcher merely because the stage names appear in documentation.

### Variable-Rate Presentation Bridge — `RenderExtraction`

This bridge is not a fixed-tick phase.

- Extracts immutable presentation snapshots from previous and current simulation ticks using interpolation factor $\alpha$.
- Executed during variable-rate frame updates, completely decoupled from fixed-tick simulation loops.
- Invariant: Strictly read-only presentation extraction.

## Network Authority And Host Roles

The execution of AI simulation phases is strictly governed by the host process's network role:

```text
[ Dedicated Server (Authoritative Host) ]
  ├── Phase 1: PerceptionSensePoll
  ├── Phase 2: BlackboardSync (SERVER-PRIVATE)
  ├── Phase 3: AiDecisionEvaluate (SERVER-PRIVATE)
  ├── Phase 4: NavIntentCommit & Avoidance
  └── Canonical host tick: Animation preparation, Character movement,
      one Physics step, Character finalization, post-Physics overrides,
      deferred changes and atomic publication
           │
           │ (Replicated Public Transforms, Velocities, Action Tags)
           ▼ [ Network Transport Layer ]
[ Client Host (Presentation-Only Peer) ]
  ├── Network Jitter Buffer & Snapshot Ingestion
  ├── Transform Interpolation (alpha)
  ├── Client Animation presentation from committed replicated state
  └── RenderExtraction Bridge -> Viewport Presentation
  (NO perception queries, NO blackboards, NO decision trees)
```

### Host Role Matrix

| Host Role | Authority Scope | Executed Phases | Network Replication Output |
|---|---|---|---|
| **Standalone** | Full local simulation and presentation authority. | AI/navigation stages within the canonical host fixed tick, then variable-rate extraction of committed state. | None (local single process). |
| **Dedicated Server** | Authoritative simulation owner for all AI agents. | AI/navigation stages and the host's admitted canonical Animation/Character/Physics pipeline; no presentation extraction. | Replicates entity `NetworkId`, transform, velocity, and public animation tags. |
| **Client** | Presentation-only consumer for server-replicated AI. | Client animation update plus the variable-rate extraction bridge; no authoritative AI phases for server-owned agents. | Receives replication; submits no AI authority. |

The configured dedicated host verifies the selected cook generation, then builds its
runtime providers from the selected Scene, typed asset dependencies and explicitly
admitted gameplay catalogs. Animation and prefab dependency tables come from their
own payload codecs. Unreferenced presentation payloads stay outside the runtime
providers. Headless AI health reports bounded counters from the last committed
decision tick for the published authority world.

### Authority, Privacy, And Security Boundaries

- **Clients Never Run Authoritative AI**: Connected clients NEVER run `PerceptionSensePoll`, `BlackboardSync`, `AiDecisionEvaluate`, or `NavIntentCommit` for server-owned AI agents. Clients receive replicated transform, velocity, and state tags from the server.
- The configured headless host selects the AI owner policy from the individual
  world in the validated network mode plan. Its listen-server client world
  keeps authored AI bindings inactive for Scene identity and structural
  lifetime. It receives an empty controller catalog and no execution
  capabilities. Controller admission, Blackboard instances, and Perception
  providers belong to the authority world. Host diagnostics for Blackboard,
  Decision failures, and Perception also require the authoritative world.
  A client world keeps this boundary even when it shares a listen-server
  process with the authority or receives declared state for the same object.
  Client animation in the configured headless host reads only its explicitly
  selected public presentation source. Without that source, the graph uses its
  authored defaults. The server or standalone gameplay animation source is
  never inherited by a connected client World, including in a listen server.
  Its graph evaluates and publishes in the Presentation domain, which disables
  authoritative clip notify workspaces and publications.
  Headless composition can bind explicitly declared scalar fields of individual
  authored, replicated Scene actors to their client graph parameters. The
  binding receives values from the authenticated Spawn and Snapshot routes
  after the Scene transaction succeeds. Missing fields supply no graph
  override. Reads use the exact Scene entity incarnation, and the
  presentation inputs expire with replication admission or World retirement.
  A schema can select world-space Character linear velocity axes in metres
  per second. The headless authority resolves the authored actor's enabled
  controller and reads its achieved velocity from the matching completed
  Character and Physics tick. An idle controller contributes zero movement for
  that tick. An unavailable sample rejects the publication.
  These fields affect the client's selected graph inputs without writing
  Physics state. Updates carrying only velocity or action tags validate the
  same Scene safe point and cancellation tokens as pose updates. They leave
  the Scene revision and any Character presentation pose untouched.
  Existing transform-only declarations use the same field identifiers and
  values. Rebuild native consumers of the observed Scene capture factory.
  A schema can also declare a signed AnimationActionTag field and select one
  authoritative graph and action slot. Explicit action bindings assign
  positive tags. Idle or unlisted actions publish zero. The client can bind
  the tag to an integer presentation-graph parameter. The tag carries no
  action handles, queues, clip time, or request history.
  Existing Scene animation configurations retain the authoritative default.
  Rebuild native consumers for the appended configuration field.
- **Server State Privacy**: Agent perception memories (e.g. sight awareness meters, target tracking scores) and `BlackboardState` internal representations (behavior tree execution nodes, patrol indices, threat scoring matrices) are **server-private**.
- **No Private State Serialization**: Network replication protocols MUST NOT synchronize private perception data or blackboard state to clients. Only publicly observable gameplay attributes (positions, rotations, locomotion speeds, equip states, public audio cues) are sent over the wire. This prevents client-side wallhacks, radar exploits, and unnecessary bandwidth consumption.

## Simulation Execution Modes

The engine supports two explicit simulation scheduling modes for AI:

| Simulation Mode | Scheduling Contract | Primary Use Cases | Allowed Host Roles |
|---|---|---|---|
| **Deterministic Fixed-Tick** | Strict lockstep execution. Every active agent is evaluated on every fixed tick in stable authored `AgentId` order for its entity binding. Time-slicing skips, frame-rate dependent heuristics, and random job interleavings are forbidden. | Lockstep multiplayer, replay recording and bit-identical playback, automated AI regression testing. | Standalone, Dedicated Server, Headless Test Harness |
| **Best-Effort Bounded Time-Slicing** | Distance- and significance-based Level of Detail (Simulation LOD). Agents near players update at full frequency; distant agents update at fractional rates (e.g. 1/2, 1/4 rate) with bounded maximum latency guarantees. Job queues are amortized across workers within fixed per-tick execution budgets. | High-density open-world scenes, large-scale RTS/RPG titles, single-player games exceeding per-tick CPU budgets. | Standalone, Dedicated Server |

Client hosts in networked multiplayer run neither mode for remote AI; they perform presentation-only state interpolation.

The replay evidence comparator validates bounded, contiguous fixed-tick windows
before comparing them. The manifest declares each boundary as deterministic,
nondeterministic, or omitted and identifies its schema and content. Canonical
AI state uses the existing record encoder. The selected decision subject uses
the existing versioned trace and its exact consumed Blackboard observation.
Comparison reports the first differing tick and, when both sides recorded it,
the first differing subsystem boundary with its publication identities.

The deterministic Scene owner can arm one selected agent for its next fixed
tick. The scheduler records the trace during that agent's original budgeted
decision step. After intent dispatch and the committed Scene tick, the owner
can detach the trace and canonical AI population for off-owner comparison.

The configured standalone headless product can opt in with
`--ai-replay <agent-id> <fixed-tick>`, using the cooked Scene and its
native gameplay decision bindings. Both arguments are positive decimal
identities. The host stages the capture during fixed preparation and publishes
it only when that fixed attempt commits. After the run, the command reports
the selected trace identity and the canonical AI state hash. A selection that
produces no committed evidence is reported as an error.

The headless digest uses the reference-capable canonical AI record. The opted-in
host records the original root Scene entity bindings at activation. A Blackboard
entity reference must match the current Scene incarnation and a live original
binding. Its encoded identity is the authored Scene definition ID followed by
the authored object ID, both unsigned 64-bit big-endian values, with generation
one for the original authored occurrence. References to stale, gameplay-spawned,
or mounted entities fail capture until those owners can supply stable identities.

`--ai-replay-output <absolute-new-directory>` also writes a neutral
`evidence.json` report under an existing caller-controlled parent. The
headless host stages the report beside its destination and publishes the
complete directory without replacing any existing entry. The version 1
report carries the stable Scene and agent IDs, fixed tick, canonical AI
digest and its record revision, and the semantic decision records from the
original versioned trace. Stable 64-bit identifiers are decimal strings.
Blackboard values and process-local handles stay out of the report. The report
also records authored Scene input and the available Perception, EQS, Physics
and Character observations. The portable manifest lists coverage per boundary,
names the nondeterministic providers, and lists uncaptured inputs and state
beside the affected boundaries. The comparer verifies those declarations against
the recorded sections.
The Scene input digest covers the encoded definition and exact payload bytes loaded
for its declared dependencies, including collision materials. Reusing an asset
ID with different payload bytes yields an incompatible replay profile. This
identity covers the root Scene and its declared dependencies. Independently
published runtime groups and streamed cells are outside this input scope.
Reports with the earlier Scene input or manifest schema must be regenerated for
comparison.
The Perception input digest covers frozen spatial participants, their global
positions and disclosure policy before sensing. Provider outputs and private
state are listed as omissions. For built-in point queries, the report records
the selected agent's terminal result and its later successful Blackboard write
at their respective ticks. The verified cooked query inventory identifies the
comparison profile. Gameplay evidence records fixed callbacks and authored
transform submissions in command order. The source profile uses the active
native module's descriptor, SDK build identity and verified private image bytes,
or the admitted Lua source and behavior identity. Native replay preparation
requires a host-controlled writable module directory for its private sibling.
Module-private state, deferred Scene publication, and external Gameplay inputs
remain explicit omissions. Input
playback requires an additional input recording.

An independently granted native path scope can run alongside cooked decisions.
When present, replay reports the Navigation coordinator's terminal path outcomes
with the selected cooked asset and query profile. The manifest labels this
boundary `nondeterministic` because worker completion can move between ticks.
The comparer checks profile compatibility and leaves these outcomes out of
deterministic equality. Motion intents that consume best-effort feedback retain
their independent scheduler timing contract.

Canonical Physics replay records the bound executable and solver build, platform
ABI, current floating-point controls, world settings, compiled collision filters
and surface identity. Comparison rejects a different configuration before
examining body motion. A host without verified solver identity reports a typed
replay capture error. Older Physics records must be regenerated for comparison.

Use `--ai-replay-window <agent-id> <first-tick> <tick-count>` to capture up to 32
consecutive fixed ticks for the selected agent. The output is published only once
the complete window commits. A multi-tick report uses version 2 and contains
the original version 1 evidence records in tick order.

Use `horo-engine --compare-ai-replay <recorded evidence.json> <replayed evidence.json>`
to compare single ticks or windows with matching coverage and content identities.
The command reads bounded files without opening a project and prints the first
differing boundary and its publication revisions. Exit code `0` indicates equality
within the declared coverage, `1` indicates divergence, and `2` indicates invalid
or incompatible evidence. Reports written before comparison metadata was added
must be regenerated for this command.
Portable Decision compatibility includes the original plan digest, root graph,
and authored Blackboard schema identity and version. Comparison and divergence
location both use the declared v4 trace fields. Additional JSON metadata has no
effect on Decision equality or the selected divergent record.

Use `horo-engine --ai-replay-timeline <evidence.json> [max-events]` for a
privacy-filtered JSON projection. It orders events by fixed tick, then boundary
and source ordinal. Query outcomes and Blackboard writes retain their shared
operation identity. The export includes bounded counts, stable identities and
publication digests. Each Decision summary includes the cooked plan digest that
identifies the scope of its node occurrences. The Gameplay summary includes the
fixed callback count and whether the pass queued Scene commands. The export
excludes raw Blackboard values, positions, paths and provider payloads. The event
limit defaults to 512 and accepts 1 to 4096. The `droppedEvents` field counts every
projected event beyond that limit.
For a diverging boundary, the comparison also prints a JSON address with the
tick, agent, boundary and first differing record ordinal. Its two redacted
operation summaries identify the respective decision node, query, or movement
recipient. When the evidence only identifies a publication or state hash, a
null ordinal points to that boundary's summary row. When comparing two Decision
records or summaries, `changedFields` identifies the differing trace fields.
This distinguishes changes to Utility scores and Blackboard generations even
when both redacted summaries look identical. The list excludes extension names
and values. A missing record has a null operation on that side and no field list.

When native Perception polls the selected agent, the timeline also includes the
post-poll stimulus memory. Each row carries the authored source, listener,
sense and stimulus type, its first and last sensed ticks, and the sensed flag.
The sample counts source identities it cannot project back to the authored
Scene and reports an unavailable read separately from empty memory. These
observations are diagnostic. When a spatial publication diverges and both
captures contain available post-poll memory, `relatedStimulus` links the
first changed disclosed observation to its `perception-stimulus` timeline
address. If the disclosed observations match but the unresolved source counts
differ, the link points to the stimulus summary with a null ordinal. The
spatial comparison still depends on the publication evidence.

At the Scene safe point, the live agent inspection API copies the selected
agent generation, Blackboard schema and revision, directly owned task, and
Perception memory identity and age. Hosts pass an explicit set of Blackboard
keys approved for display. Other rows keep their type and identity with no
value. Opaque values, revoked reads, and diagnostic messages stay out of the
snapshot. A fresh capture refuses a retired agent or a foreign Scene.
Editor Play samples the selected live entity only on completed Decision ticks.
It retains up to eight snapshots and samples at most once every four fixed ticks.
Pausing does not add duplicate samples, and a changed or stale selection clears
the previous history. In the Game panel, AI agent inspector shows the selected
agent's task, failures, stimulus ages, and typed Blackboard rows. Rows can be
filtered by key identity or type. Comparing with a retained tick highlights
changed disclosed values from the same Blackboard generation. A comparison
selection addresses the exact agent generation and retained tick as new
snapshots arrive. An evicted tick cannot select another snapshot. The Play host
uses the default redacted Blackboard view. Pass
`--play-ai-inspect-key <schema-id> <key-id>` for each explicitly approved
key in the selected cooked Play Scene. The selection is carried across editor
restarts only within the same project. Navigation registration shows the
selected entity's live profile, filter, and enabled state when the host has
admitted Navigation.
The selected agent's failure identity comes from its own completed Decision tick.
The aggregate scheduler report continues to expose the first failure for the Scene.
Running tasks in the selected cooked decision include their graph and node
identity. The inspector copies these directly from the live task lifecycles
after a completed Decision tick, retains at most 32, and counts any additional
tasks.
For cooked Editor Play, `--play-ai-perception-policy <project-relative file>`
selects the same project Perception schema used by standalone. The policy
must identify the exact committed Scene and admitted native sense generation.
Sensing runs before Decision using the Play fixed quantum. The inspector reads
memory after the completed tick and exposes ages and identities without
sensed coordinates or provider payloads.
The selected Play agent also gets a read-only Decision trace sample at the
inspector's fixed-tick cadence. The host publishes it only after the full
Play tick commits. Deterministic and best-effort plans use the same path.
An armed tick without an evaluated observation clears the current trace when
that tick commits. Between sampling ticks, the current trace retains its
original tick label. The Game inspector shows active nodes, state-machine
transitions and any omitted record count using the versioned Decision trace.
Local model-backed Utility decisions emit the same evidence for their selected
action or authored fallback. The trace omits model feature values and the
inspection request grants no canonical replay capture.
Read-only inspection is available for cooked Decision Play sessions.
The saved Environment Query document can inspect a selected agent's exact
committed query, including deterministic lattice and authored-point plans.
Candidate and stage rows come from bounded execution capture. When the
configured query cache supplies an exact result, passive inspection retains
that hit and shows the recorded counts and winner scores. Requests for a full
trace may explicitly select evaluation instead of result reuse.
A Play Decision diagnostic in Build Output keeps its own typed source target
while its row remains retained and the reporting Scene remains current.
Activating a row revalidates the saved graph before opening its node. A failure
without graph or node evidence can reveal its exact authored Scene object.
Evicted rows, retired Scenes and unavailable targets produce explanatory
feedback.
`--play-ai-debug` grants the visible Game inspector control over its exact
selected agent generation. Pause skips that agent's next decision slice
without consuming the scheduler budget. Step permits a single ordinary slice
and stays pending across quiet or deferred ticks. Scene commit consumes it only
after the scheduler charges an evaluation slice to the selected generation.
The Game inspector shows the pending request and disables duplicate Step input
while Resume remains available.
When a trace shows the same authored node in multiple nested calls, its rows
show the cooked occurrence so the calls can be distinguished.
Resume clears the hold. One breakpoint targets a node in an exact cooked
occurrence and plan. A matching committed visit holds the agent from the next
fixed tick. Closing the inspector or changing the selected generation releases
the hold and discards the breakpoint. Gameplay, Perception, and other agents
continue on the normal fixed-tick schedule.

### Project AI settings

The canonical project document can declare `settings.ai` with
`schemaVersion: 1`. The application resolves it through
`HoroEngine::ProjectSettings` and validates scheduler budgets with the same
validator used to create a Scene scheduler. Projects that omit `settings.ai`
continue to use the host's defaults. Renderer selection and editor-local
visualization preferences stay outside the AI policy.
The Game panel exposes the admitted Play Scene's active policy as soon as the
Scene is ready. Agent selection and Decision sampling are independent of this
read-only view. The policy is removed when its Scene retires.
For best-effort scheduling the panel also names the cooked Decision timing
contract selected by the Scene owner.

The optional `scheduler` object accepts `maximumAgents`,
`evaluationsPerTick`, `workUnitsPerTick`, `commandsPerTick`,
`workerSubmissionsPerTick`, `pendingWorkers`, and `starvationTicks`.
Omitted limits retain the runtime defaults. The `mode` accepts
`deterministic` or `bestEffort`. Best-effort may provide a
`simulationProfile` with increasing `fullDistanceMillimeters`,
`reducedDistanceMillimeters`, and `suspensionDistanceMillimeters`, plus
`reducedIntervalTicks` greater than one and a positive `demotionDelayTicks`.
Editor Decision Play admits deterministic scheduling and eligible best-effort
profiles. It rejects incompatible profiles before admitting Decision providers.
The headless network-product launcher captures the same project source before
world composition and applies its budgets to the authoritative cooked Decision
scheduler. The launcher's current cooked Decision path requires deterministic
timing. Release Scene cooking validates the AI policy from the exact captured
project document before publishing any cooked generation.
For best-effort scheduling it uses the same retention validator as Scene
startup and rejects a cache byte limit smaller than one retained entry's
metadata. Deterministic scheduling leaves query caching inactive.

The optional `perception.maximumWorkUnitsPerTick` sets the project ceiling for
native Scene Perception. Editor Play and headless launch reject a selected Scene
policy above that ceiling before binding its sensing providers. A Scene within
the ceiling keeps its authored per-tick budget.

The optional `query.maximumWorkUnitsPerTick` caps the combined work issued to
environment queries on each authoritative tick. Active queries are grouped by
exact agent generation and each group shares one per-agent allowance. The next
tick starts after the first group that spent shared work. Within each group,
the order resumes after its first query that spent work, using the stable
binding order even when other queries retire. Waiting queries do not take the
leading budget position. Detached built-in point queries, including those with
Navigation, Physics or contributed tests, bound candidate storage and
reduction work by the captured authored point count or enclosing lattice
square. This bound intersects the caller and provider limits. Live surface
generators use their pinned provider capacity. Replay
comparison binds the effective budget and the version of the work accounting
and ordering rules. Replays recorded with older rules require a matching build.

Visibility excludes the querier's own enabled resident rigid body, including a
body published by a structural attachment. The Scene owner resolves that body
from the querier's current entity generation and typed body slot.

The Scene owner may reuse successful blocking visibility batches during the
same fixed tick. Reuse requires identical ordered local rays, effective Physics
filters (including the excluded body), and the exact live Physics publication.
The retained data contains only ordered visibility bits. Each caller applies
them to its own candidates and keeps its own work charge, query result, and
Blackboard authority. The owner discards the bounded batch storage at the end
of the tick. Failed or deferred provider work is never retained.

The Play agent inspector reports the stable IDs, capability requirements and
current availability of the agent's admitted Perception providers. The
inspector reads an owned snapshot and does not invoke those providers.

The optional `development` object declares boolean `liveMutation` and
`replayCapture` permissions. Both default to false in an authored AI policy.
Editor Play requires both the project permission and the explicit
`--play-ai-debug` request for live mutation when an AI policy is present.
The Game panel's active AI policy shows read-only Decision debugging,
an explicit request denied by the project, or granted controls. It also shows
whether the running Scene has a live EQS query source and whether the project
allows its inspection. Inspecting a specific query requires a matching cooked
query and an eligible selected agent in the current Scene.
For the standalone development CLI, authored settings must grant
`replayCapture` before an explicit AI replay request can proceed. Legacy
projects without an AI policy retain the explicit development command.
The permission check denies both operations for a packaged execution profile.
Build the packaged headless executable with
`-DHORO_NETWORK_PRODUCT_PROFILE=Packaged`. That executable rejects AI replay
capture before loading a Scene or binding providers, even when project settings
grant development access. Its terminal surface has no live mutation command.

### Scene decision scheduling tiers

An authored best-effort simulation profile enables this scheduling mode for
cooked decisions in headless authority and Editor Play, including Scenes with
no reactive Perception watches, query work, or external feedback. Deterministic
headless replay rejects the profile. Without gameplay relevance observations
the scheduler keeps the full cadence.

For standalone and dedicated headless runs with explicit cooked controllers,
`--ai-simulation-anchor <scene-object-id>` samples an authored Scene object's
current transform as the simulation anchor. It requires a best-effort profile.
The authority samples only its live scheduled agents and measures distance in
the same Scene-relative frame, including parent transforms. If an anchor or
agent pose becomes unavailable, its distance becomes unknown and the agent
returns to full cadence. A custom authoritative relevance source can supply
streaming membership, pins, and urgent events.

An authority can separately instantiate `AiReducedPopulation` with an explicit
stable identity manifest and a bounded transfer budget. It stores stationary
positions in signed world millimetres and proposes promotion when a reduced
agent enters the inclusive axis-aligned radius around the supplied anchor.
Proposals are produced in stable identity order into caller-owned storage. The
provider reuses the bounded slot selection while the exact world anchor and
population revision remain unchanged. A moved anchor or committed transfer
refreshes that selection. The provider neither constructs canonical agents nor
runs their graphs or tasks.
Hosts install `MakeReducedPopulationStructuralParticipant` to transfer a
manifest identity through the existing AI and Scene publication fence. Promoted
agents require an active canonical controller and Blackboard, and demotion
captures the last committed world position from the host's pose authority.
The structural participant binds the reduced manifest on its owner lane.
A transfer rejects replacement of that manifest or a change to its revision
during pose capture, even if the replacement has the same agent identities.
A rejected Scene transaction leaves both representations unchanged, and
re-promotion creates a fresh canonical runtime generation. The reduced population
ceiling is 1,048,576 identities and the transfer limit is at most 65,536 per
batch. Full agents have their own Scene and scheduler budgets.
Prefab-generated agent identities skip the fixed reduced manifest. This keeps
future promotions available and advances the Scene's generated identity counter
only when the structural change publishes.

The headless product selects a committed population with
`--ai-reduced-population <cooked-scene-uuid> <promotions-per-frame>` alongside
`--ai-simulation-anchor`. The selected Scene contains independent assetless
agent templates with distinct Scene and AI identities and controllers already
admitted for the authority. A controller declared only in the selected
population is admitted from that immutable Scene with an explicit cooked plan
selection. Controllers shared with the initial Scene or selected prefabs must
agree on the authored decision binding. The headless structural owner reserves the
template's authored object and AI identity together. Streamed baselines cannot
claim either identity. The simulation anchor cannot use a Scene object identity
reserved for a reduced population template. Ordinary group creation using either
identity must match the independent cooked template's exact object, agent and
controller binding.
The product proposes nearby agents at the structural
cutoff, limits the batch to free scheduler and canonical AI slots, and yields the command slot to
pending structural work. On a mounted World it retains global positions and
projects them through the current origin before creating entities. An agent
already suspended by the scheduler can return to the reduced population when
it remains outside the outer axis-aligned suspension radius. Unknown poses
keep the agent canonical, as do attached children. The same structural budget
limits both directions, with retirements given priority. The Scene transaction
captures the last world position upon retirement.

Standalone may run a selected native Gameplay module alongside a live mounted
World. At the lifecycle cutoff, the paired Gameplay owner drains pending
commands first. World attachment or retirement can then publish through Scene,
after which the reduced population samples the committed anchor and queues
eligible transfers. Each publication keeps its own structural receipt and
budget. Live cell decoding still requires approved schemas for any opaque
Gameplay components or behaviors.

Hosts can compose an `AiDecisionSimulationProfile` through
`AiTaskSchedulerSettings` in best-effort mode. The Scene-configured scheduler
accepts the latest `AiDecisionRelevance` for an exact registered agent through
`SetRelevanceAtSafePoint`. `SetRelevanceBatchAtSafePoint` admits bounded,
strictly ordered exact-generation updates as a unit. Duplicate, stale or revoked
registrations reject the entire input before any relevance facts are stored.
Omitted agents retain their last facts. The host supplies integer millimetres
from the nearest simulation anchor, active gameplay or streaming region membership, gameplay
pins, and committed urgent stimuli. Missing distance evidence preserves full
cadence. The camera and renderer are outside the input contract.

The headless authority may associate an agent's relevance observation with an
exact mounted cell occurrence and residency fence. The host checks that the cell
is structurally published in the current Scene before counting it as an active
simulation region. It rechecks that evidence even when the source omits the
agent on subsequent ticks. Detachment removes the region's contribution, and a
replacement cell or agent generation cannot inherit the old observation.

With a simulation profile, the scheduler compiles accepted relevance facts into
compact tier rows. It classifies the rows as a batch before applying transitions
to exact live registrations. The row capacity matches the configured scheduler
limit, up to 65,536 agents. A row stores the requested tier, the active tier,
demotion timing and trusted wake state. Reusing a scheduler slot starts with
fresh Full state. This approximation changes scheduling cadence and optional
work only. The Scene remains the owner of the agent, its controller and its
Blackboard.

| Admitted tier | Work and retained state |
| --- | --- |
| Full | Runs the registered cadence and accepts owner wakes. Gameplay pins and urgent stimuli select this tier regardless of distance. |
| Reduced | Uses the slower of the registered cadence and the profile interval. Gameplay events can advance evaluation. Routine polling follows the reduced cadence. |
| Event-only | Suppresses periodic evaluation and admits gameplay wakes. Retained intents can finish publishing under the existing command budget. |
| Suspended | Drops uncommitted intents, cancels optional workers, and suppresses pending worker publication before mailbox pumping. The agent registration, schema, blackboard, and canonical controller state remain owned by the Scene. |

Closer relevance and gameplay pins promote on the next decision boundary. A
demotion requires the same candidate tier for the profile's positive fixed-tick
delay. A suspended registration can wake to event-only on committed perception
or an explicit owner request and is reclassified from the latest facts. Its
executor retains canonical state and retires transient callback identities when
its optional work is cancelled. A running cooked graph restarts from its authored
root on promotion, using the same Scene agent and Blackboard binding. A graph
that already completed keeps its terminal result. If its transient graph cannot
be reset, execution closes and the Scene still owns the canonical state.
Deterministic scheduling rejects a relevance profile and keeps every admitted
agent at its reserved full-rate cadence.

Rebuild C++ consumers implementing `IAiScheduledDecision` with the appended
`SuspendForRelevance` virtual hook. Implementations whose `Cancel` is resumable
can use the default. Implementations with terminal cancellation override the
hook to discard only optional work. Native gameplay module registration and
serialized controller data keep their existing formats.

## Gameplay AI Profiles And Simulation Budgets

Gameplay decision cadence and perception query fidelity are configured through
typed `GameplayAiProfile` definitions. Navigation/crowd scale, quality, execution
mode and fallback are selected independently through ADR-109
`NavigationCrowdProfile`; dynamic-obstacle policy is owned by ADR-108.

```cpp
enum class AiLodSchedulingPolicy : uint8_t {
    FullRate,
    DistanceBands,
    PriorityAged,
};

struct GameplayAiProfile {
    std::string_view profileName;
    uint32_t         maxPerceptionQueriesPerTick;
    uint32_t         perceptionWorkerThreads;
    AiLodSchedulingPolicy lodSchedulingPolicy;
    float            highFrequencyRadius;      // Distance (m) for full-rate evaluation
    float            mediumFrequencyRadius;    // Distance (m) for 1/2 rate evaluation
    float            lowFrequencyRadius;       // Distance (m) for 1/4 rate evaluation
};
```

### Standard Engine Profiles

| Feature / Budget Parameter | `LowCpu` | `MediumCpu` | `HighCpu` | `DedicatedServer` |
|---|---|---|---|---|
| **Target CPU Threads** | 2–4 | 6–8 | 12+ | 16+ |
| **Perception Queries / Tick** | 16 | 128 | 512 | 1,024 |
| **Perception Workers** | 1 | 2 | 4 | 4 |
| **LOD Scheduling Policy** | `DistanceBands` | `DistanceBands` | `DistanceBands` | `PriorityAged` |
| **High-Frequency Radius** | 15 m | 25 m | 35 m | 0 (unused) |
| **Medium-Frequency Radius** | 35 m | 60 m | 90 m | 0 (unused) |
| **Low-Frequency Radius** | 60 m | 120 m | 180 m | 0 (unused) |

These values fully initialize every `GameplayAiProfile` field; each column name
is its `profileName`. Built-in profiles are exact defaults; larger hosts use
validated project-defined profiles rather than interpreting `+` as an unbounded
runtime value. `FullRate` disables time-slicing and ignores zero-valued radii.
`DistanceBands` requires strictly increasing positive radii. `PriorityAged`
requires zero radii and uses the weighted fair queue plus deadline aging defined
by ADR-024.

`maxPerceptionQueriesPerTick` caps all costly spatial and physics queries admitted
by `PerceptionSensePoll`. ADR-024's `maxSightRaycastsPerTick` is the LOS-raycast
subset and must not exceed the aggregate cap. Event receipt is free of this query
budget; any resulting LOS, overlap, or spatial lookup consumes one admitted query.

### AI Schedule And Profile Verification

- Lifecycle tests assert exactly six ordered fixed-tick phases and a read-only
  post-commit `RenderExtraction` bridge.
- Host-role tests prove that dedicated servers do not depend on extraction and
  that clients cannot submit authoritative AI work for server-owned agents.
- Profile fixtures initialize every field from the canonical table and reject
  invalid perception worker counts, radius/policy combinations, and sight-raycast
  budgets above the aggregate perception-query cap. ADR-109 fixtures separately
  validate every navigation crowd scale/quality/mode/fallback envelope.
- Shipping replication schema tests reject private blackboard and perception
  memory fields.

### Graphics Decoupling Invariant

**Architectural Rule**: Graphics backends (`OpenGL`, `Metal`, `Vulkan`, `NullRenderer`) grant **zero** AI capacity, perception query fidelity, or gameplay authority.

- Selecting a higher-end graphics API (e.g. Vulkan vs OpenGL) does NOT increase AI agent limits or perception budgets.
- Headless dedicated servers running with `NullRenderer` operate with full CPU/memory capacity and are not artificially throttled by presentation-tier checks.
- AI/navigation budgets come exclusively from validated project/host-role profiles;
  CPU and memory measurements inform those authored choices but do not silently
  change authoritative capacity at runtime.

## Navigation Resource Guidance

Navigation scaling depends on measured CPU/worker/memory costs, not graphics
features. ADR-109's `NavigationCrowdProfile` is the authority for logical/provider
agent capacity and avoidance work/memory; ADR-108 owns dynamic-obstacle budgets.
`GameplayAiProfile` does not duplicate either. Navigation cache, query scratch and
path queues remain separate finite validated host/project settings. Tuning changes
require workload, platform and measurement evidence, not a renderer label.

## Navigation Boundary And Integration Verification

| Case | Required result |
|---|---|
| Api-only consumer uses SceneMath | Builds through Foundation without invented SceneMath target |
| Runtime linked without a concrete provider | Builds; host injection supplies capabilities |
| Runtime-only server without builder/graphics | Real queries and optional crowd only when selected; no bake or graphics link requirement |
| Pinned Recast/Detour source/options/modules | Exact commit/fingerprint, no floating/system source; Detour runtime and Recast bake baselines with TileCache/Crowd opt-in only |
| Direct/transitive vendor include or public vendor type | Boundary negative fixture fails; no ABI leak |
| Concurrent queries, obstacle edits, and carving | Immutable revisions; no shared mutable vendor instance races |
| Unrelated region changes / contributing tile changes | Unrelated cache entries may survive; affected entries and late paths cannot publish stale topology |
| Agent removed, slot reused, or scene replaced during query | InvalidHandle; no mutation of replacement agent |
| Cell eviction while a query holds a lease | Logical removal immediately prevents new/late use; bytes freed only after readers retire and remain budgeted until then |
| World-cell staging fails or wst forced eviction occurs | Shared transaction/rollback and residency authority preserved |
| Null versus real-provider admission, cancellation, publication | Same phase/order contract; Null never returns fake geometry success |
| Different worker completion orders in deterministic mode | Same declared-tick output; no timing-dependent result selection |
| Queue/result capacity exhausted or shutdown begins | Typed admission rejection/cancellation; no orphan job or operation |
| Authoring geometry/settings/dependency/target changes | Correct versioned cook-key invalidation and stable AssetId |
| Cooked version/digest/indices invalid | Typed failure before tile installation |
| Provider allocation failure / destruction | Tracked bounded failure; no leaks, partial publication, or hook-lifetime violation |
| Origin rebase with a query in flight | Dynamic coordinates converted/rejected consistently; static topology identity unchanged |
| Flying/swimming/space or traffic/lane request | Explicit distinct-capability unsupported result; never coerced into a grounded agent profile/area flag |

These are required downstream runtime/CI tests, not tests implemented by this ADR-only change.

## Related Documents

- [ADR-013: Environment Query Ownership, Item and Scoring Model](../../adr/013-environment-query-ownership-item-and-scoring-model.md)

- [ADR-010: Job Waiting and Operation Store Ownership](../../adr/010-job-waiting-and-operation-store-ownership.md)
- [ADR-017: Prefab Asset and Spawn Contracts](../../adr/017-prefab-role-ownership-and-capability-tiers.md)
- [ADR-018: Command Dispatch and World Streaming Diagnostics](../../adr/018-command-registration-permissions-threading-and-packaged-build-policy.md)
- [ADR-023: World Index and Cell Format](../../adr/023-world-index-and-cell-format-architecture-decision.md)
- [ADR-026: Large-World Precision](../../adr/026-large-world-precision-and-floating-origin-strategy.md)
- [Asset Pipeline](./asset-pipeline.md)
- [World Streaming](./world-streaming-architecture.md)
- [Header Visibility and Ownership](../foundation/header-visibility-and-ownership.md)
- [ADR-016: Navigation Target Ownership and Dependency Boundary](../../adr/016-navigation-target-ownership-and-dependency-boundary.md)
- [ADR-104: Default Navigation Provider and Recast-Detour Adoption](../../adr/104-default-navigation-provider-and-recast-detour-adoption.md)
- [Navigation Bake UI Reference](../../../mock-studio/designs.md#architecture-runtime-navigation-bake)

- [ADR-021: Gameplay AI Ownership, Scheduling and Behavior Boundary](../../adr/021-gameplay-ai-ownership-scheduling-and-behavior-boundary.md)
- [ADR-022: AI Fixed-Tick Order, Authority and Simulation Budget](../../adr/022-ai-fixed-tick-order-authority-and-simulation-budget.md)
- [ADR-024: Perception Ownership, Sense Policy and Budget Decision](../../adr/024-perception-ownership-sense-policy-and-budget.md)
- [ADR-025: AI Decision Assets and Shared Gameplay Behavior Boundary](../../adr/025-ai-decision-assets-and-gameplay-behavior-boundary.md)
- [Runtime Lifecycle Architecture](./runtime-lifecycle.md): Fixed-tick simulation loop and interpolation model
- [Multiplayer Replication Architecture](./multiplayer-replication-architecture.md): Server authority, RPCs, and property replication
- [Networking Architecture](./networking-architecture.md): Network transport and I/O threading
- [Gameplay Behavior Authoring](../extensions/gameplay-behavior-authoring.md): Behavior tree and state machine authoring
- [Physics Architecture](./physics-architecture.md): Collision geometry and character controller locomotion
- [World Streaming Architecture](./world-streaming-architecture.md): NavMesh tile streaming
- [Scene Runtime](./scene-runtime.md): Agent entity and component model
- [Concurrency And Jobs](../foundation/concurrency-and-jobs.md): Parallel crowd and perception jobs
- [Save Game And Persistence](./save-game-and-persistence.md): durable perception-memory capture and staged restore
- [ADR-114: Canonical Runtime World Persistence Boundary](../../adr/114-canonical-runtime-world-persistence-boundary.md)
- [ADR-137: Terrain and Foliage Ownership, Data, Tier and Lifecycle](../../adr/137-terrain-foliage-ownership-data-tier-and-lifecycle.md)
- [ADR-141: Terrain/Foliage Cross-System Ownership and Readiness](../../adr/141-terrain-foliage-cross-system-ownership-and-readiness.md)
- [Navigation Bake UI Mock Reference](../../../mock-studio/designs.md#architecture-runtime-navigation-bake): non-normative
  static UI reference
- [Debug Console And Overlays](./debug-console-and-overlays.md): AI debug visualization

### Bounded analytic primitive capture

`CaptureNavigationPrimitiveGeometry` is a tooling-only application conversion of
Physics-owned box, sphere, capsule and explicitly bounded plane descriptors into
owned canonical navigation triangles. The caller supplies exact area/material
semantics and body-world placement. Scale is resolved by Physics before poses;
rounded facets obey a declared chord-error bound. Invalid, overflowing or collapsed
geometry, capacity exhaustion and cancellation fail without partial output.

The content hash includes canonical world geometry and source area/material
semantics. This function does not discover Scene eligibility, select providers,
prove material asset validity or grant source/publication authority. Infinite
planes require explicit finite world bounds. No existing persisted format changes
in this additive geometry layer; Scene bindings follow in a dependent change.

### Explicit local collider source policy

`NavigationSourceComponent` binds an exact object-local collider slot to one Scene
surface and explicit area/filter identities. Runtime validation rejects missing
or duplicate local collider bindings, invalid schema/generation, absent Scene
surfaces, mixed filters on one surface, and per-object/whole-capture overflow.
Disabled bindings retain their identity and reference invariants.

The extended borrowed `NavigationSceneComponentView` defaults to empty sources;
existing callers retain their behavior. Callers supplying bindings must also
supply their exact same-object collider inventory. This contract does not prove
static geometry eligibility or resolve definition semantics, and does not add
runtime discovery. Persisted Scene/editor adoption follows separately; this
Runtime-only layer changes no persisted schema.

### Persisted explicit collider sources and editor adoption

Scene schema3 retains explicit `navigationSources` without generated geometry or
provider bytes. Scenes without these bindings keep schema1 (or schema2 for
Character); older schemas cannot carry the new field and unsupported future
schemas fail closed. Existing source is read without migration or inferred source
intent. Only writing the new feature raises the envelope. Readers supporting only
schema1/2 must reject schema3 rather than drop the authored policy.

The canonical Scene decoder owns strict field/type/count/duplicate validation.
Editor transaction admission resolves local collider and Scene surface references
before history publication. Duplication remaps only the duplicated surface;
collider/area/filter identity is retained. Source bytes count toward history
capacity. Definition area/filter removal uses the existing reviewed grouped
repair/undo/redo workflow, including exact source-field impacts. Existing Scene
callers acquire the additive value field; no separate compatibility model or
parallel codec is introduced.

### Canonical Scene collider geometry and region selection

The application geometry capture resolves complete stable object/surface graphs,
parent/world transforms and exact static body/collider ownership before selecting
explicit source bindings. It resolves actual definition profiles, areas and
filters, bounds graph depth and aggregate storage, and checks cancellation.
Canonical right-handed Y-up metres are required. Unknown components, unexpanded
prefabs and unqualified shape artifacts fail explicitly rather than disappearing.

LocalBounds scopes clip against the surface owners exact affine local box;
ObjectSubtree uses authored ancestry. Planes require explicit finite bounds.
Enabled include regions form a geometric union and exclusions subtract their
exact affine boxes, preserving winding without duplicate overlap. Stable region
intent and original geometry both participate in content identity, including
empty selected geometry and its original footprint. Fragment/storage/work budgets
bound both count and write passes; project callers share the work budget across
Scenes. This synchronous tooling layer performs no I/O, cache writes, provider
selection or runtime-world construction. Existing source/cooked formats and
callers are unchanged; complete project bake composition follows separately.

### Structured validation-only bake jobs

`NavigationBakeExecutionMode` makes BuildAndPublish and ValidateOnly distinct job
contracts. Existing callers default to BuildAndPublish. ValidateOnly admits only
required PartitionGather and Validation work and owns an OperationKind::Validation
operation; it rejects tile-builder work, publication work and commit receipts
before admission. Progress and accepted/terminal child counts remain observable,
and cancellation/failure drain children before terminal publication. This runtime
job layer performs only host-supplied work and selects no source/provider; the
application source/cook fence and command adapters follow separately. No persisted
format or existing caller migration changes in this additive job contract.

### Scene-qualified bake content and explicit empty replacement

NAV-003.10 qualifies each authored surface, modifier, build partition and tile key
with `NavigationBakeScopeId`. Scene producers preserve the entire 128-bit Scene
asset UUID. The default value denotes a definition-local non-Scene domain; it
never selects a Scene. A capture cannot mix Scene and non-Scene domains. Matching
surface/profile/grid values in different Scenes have different dependency keys,
input fingerprints and canonical tile bytes, preventing cache aliasing.

Scoped tiles use HNT2 and complete nonempty scoped closures use HNS4. The formats
persist the full UUID and verify that the declared ordered partition table agrees
with every decoded tile. A scoped closure requires producer provenance; mixed
scoped/unscoped content, zero Scene identities and mismatched versions fail
closed. Unscoped HNT1/HNS1/HNS2 encodings and their dependency domains remain
unchanged. Readers predating these versions reject them; producers recook source
rather than rewriting cached or promoted bytes in place.

Complete source removal is represented by a validated empty input and HNS3
provenance with zero partitions and tiles. It retains source/revision and project
policy evidence. Empty legacy HNS1/HNS2 output is invalid. A source clipped to no
triangles can retain its ownership observation; bound empty partitions still
resolve their filters and retain explicit empty tile ownership. This permits a
later complete replacement to remove old topology without inferring missing data
from a failed or partial capture.

`LoadNavMeshAsset` now receives `NavMeshAssetLoadOptions` for bounds, borrowed
release expectation and exact requested scope. Callers migrate the former trailing
`limits, expectation` arguments to `{.limits = limits, .expectation = expectation}`
and rebuild. Scene-aware callers must also supply `.scope`; there is no first
partition selection or cross-scope fallback. All bytes and release evidence are
validated before selected tile bytes enter the payload cache. A nonempty closure
without the exact requested scope returns `NoNavigationData`. Existing Scene
activation remains explicitly definition-local until its host supplies the exact
persistent Scene identity; this change does not infer one from runtime handles.
The public header is owned by NavigationApi; native/provider types remain private.

### Validation-only and selected-surface bake service

Every `NavigationBakeRequest` carries the complete authored scope-qualified surface
catalog, including disabled or currently empty surfaces, plus the complete captured
input/tile/source closure. Callers migrate by supplying `authoredSurfaces` from the
same authored capture. The service never infers the catalog from surviving geometry.
A present rebuild selection must be bounded, nonempty, unique and contained in that
catalog. Selection controls builder admission, not capture or replacement coverage.

The worker verifies all unselected current output before invoking any selected
builder. Retained or durable prior publication cannot lose an unselected tile;
verified cache reuse must match the current dependency identity. Missing, stale or
removed unselected output reports `BakeSelectionIncomplete` without publication.
An empty selected surface may remove its old topology; a complete empty replacement
publishes HNS3 and never silently retains old tiles.

`ValidateOnly` uses the existing structured job Validation operation and capture/
validation stages. It verifies the same layout, source authority and unselected
content without tile builds, cache writes, durable publication or a success receipt
for a previous generation. BuildAndPublish remains the default execution mode.
Mode, exact immutable source-validation owner, authored catalog and selection all
participate in request joining. Diagnostics retain validation semantics and full
Scene-qualified tile ownership in the explicitly versioned persisted record.

File-backed hosts supply an owned `INavigationBakeSourceValidation`; in-memory
callers remain protected by their explicit source authority. Workers verify that
capture before gathering, at validate-only completion and under the final source
publication lease before selector adoption. The service performs no filesystem
source discovery during host admission or owner-thread polling. Cancellation,
revocation and source changes preserve the last valid published generation.

### Complete project bake-input capture

`CaptureNavigationProjectBakeInput` binds one exact registered navigation definition
to the complete retained project source snapshot. It captures every registered
Scene through the same Scene graph, Physics collider, affine clipping and region
path used by the geometry boundary. Registered physical material payloads and the
construction-validated project profile remain part of the same owned evidence.
Capture checks retained source bytes before and after assembly; publication must
still use the service's final source-validation lease.

Each surface preserves its full Scene UUID. Producer/contribution IDs use versioned
canonical full-key hashes, including persistent object/component/collider/body
binding and surface ownership. Reserved zero values and collisions with different
full keys fail instead of aliasing. The result retains those full keys and exact
material identities alongside the immutable NavigationApi snapshot and sorted
complete tile closure. Disabled and empty authored surfaces remain in the catalog.

Source counts, vertices, triangles, retained source bytes and region work are
charged across Scenes, rather than resetting the project budget per Scene. Tile
grids use each resolved profile's authored voxel/tile geometry and finite vertical
clearance. LocalBounds surfaces retain their full transformed coverage; subtree
coverage retains the original source footprint even after complete exclusion.
Grid/count/storage excess fails before truncating a candidate. Capture performs no
provider discovery, cache writes or world publication.

Enabled modifiers, links or other unsupported source capabilities currently return
typed unsupported diagnostics instead of being omitted. This boundary provides
complete admitted collider inputs; it does not claim those unsupported authored
features have acquired a bake implementation. Native regression coverage composes
the actual Recast builder, shared service/cache, exact-scope asset loader and
file-backed final source fences without introducing an editor dependency.

### Shared navigation command operation owner

`NavigationBakeApplication` owns one active project command and its last bounded
result on its construction lane. Explicit host configuration supplies the source
capture callback, existing operation store, scheduler, service/cache/output
namespace and compatibility. Creation does not capture source, discover providers
or start work. Capture executes on an owned scheduler I/O job; owner-lane `Pump`
submits the complete input to the existing bake service only after that capture
job has reached its durable terminal record. This avoids nested worker waits and
publishes callback output through the scheduler's terminal synchronization.

The invocation retains cancellation, the original absolute deadline and an owned
thread-safe authority-revocation view. The returned source owner remains attached
to final service validation. Stable content revisions and settings compatibility
come from exact captured policy/definition/Scene/package bytes; invocation identity
is confined to request generation. A fresh ValidateOnly result never exposes an
older publication as its own success. Only successful BuildAndPublish attaches
its actual immutable published generation.

All facade operations reject other lanes. Lifecycle is explicitly Open, Closing
or Closed. `Close` stops admission and requests cancellation, then returns busy
until accepted capture/bake work drains through `Pump`; successful close is
idempotent. The destructor requires that explicit completed close and performs
no implicit error-producing shutdown. The operation store and scheduler outlive
the application and its complete drain. CLI/MCP adapters consume this shared
operation owner rather than introducing independent capture or publication flows.

The concrete application target edge is `HoroNavigationBakeAutomation` to
`HoroNavigationBakeService`. Automation owns capture-to-service orchestration;
BakeService retains authoritative cook/cache/publication ownership and never
links back to Automation. This forward application dependency is declared in the
CMake dependency policy. Concrete providers remain explicitly injected by hosts;
CLI/MCP presentation dependencies do not enter either application target.

`HoroNavigationBakeJobs` owns the public `NavigationBakeJobs.h` contract and
the bake scheduler implementation. Bake service consumers receive this target,
Navigation API, Assets, and the header-only Scene identity contract. Integrators
compose native file authorities at the host boundary. Existing Navigation
Runtime consumers retain access to the bake job contract through its public
link, and bake-only consumers can link `HoroEngine::NavigationBakeJobs` directly.
The dedicated jobs test and generated public-header consumer exercise that
smaller configuration.

`HoroNavigationProjectSettings` owns the navigation policy codec and store.
Its codec, provider admission and native publication tests run in
`HoroNavigationProjectPolicyTests`. Editor session and Scene workflow coverage
runs in `HoroNavigationProjectSettingsTests`.
`HoroEngine::EditorNavigationDocument` owns the immutable definition snapshot,
save ticket and document lifetime. It links Navigation and Asset Identity.
`HoroEngine::EditorModel` publishes that document target for existing callers
and owns the workflow coordinating it with Scene transactions. Standalone
document save and receipt tests run in `HoroEditorNavigationDocumentTests`.
Native bake automation and mounted Scene navigation consume that target and
declare any other project contracts separately. The general `ProjectSettings`
target retains the navigation contract for existing consumers alongside AI and
network settings. The native bake identity includes the policy implementation.
