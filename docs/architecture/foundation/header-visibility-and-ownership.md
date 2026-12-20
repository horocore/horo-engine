# Header Visibility And Ownership

`AudioRepeatedPlayback.h` is owned by `HoroAudioPlayback`. Its explicit
`HoroAudioCommands` dependency exposes the normalized command/batch contract to
consumers through staged headers. The migration and processing-owner boundary
are recorded in [Resident repeated playback](../../guides/audio-repeated-playback.md).

## Purpose

`HoroPlatformFileApiPathInternal` is a non-installed header-only interface owned
by Platform. It shares only native filesystem path spelling with the concrete
filesystem asset provider through a staged `NativeFileApiPath.h`; it exposes no
Windows handles, filesystem errors, global source roots or installed SDK headers.
Assets consumes it privately in the build tree. Read admission and path authority
remain owned by the existing caller and platform contracts.

This document defines the enforceable C++ header boundary for Horo's production
targets. It preserves stable `#include <Horo/...>` spelling without allowing a
consumer of one module to discover every header in the repository.

## Classifications

### Collider presentation and Scene transactions

`HoroEngine::EditorColliderPresentation` owns `ColliderEditTypes.h` and
`ColliderPresentation.h`. Callers that work with detached collider geometry,
picking or preview transforms can link that target directly.
`HoroEngine::EditorSceneTransactionContracts` owns `SceneTransactionContext.h`
and `SceneTransactionPolicy.h`, including the existing error descriptors.
The Scene and Physics edit preparation targets continue to expose the contracts
through their existing headers. The viewport interaction profile compiles both
public surfaces independently before running the pointer gesture tests.

### Gameplay type identities

`HoroEngine::GameplayTypeIdentity` owns `ComponentTypeId.h`, `BehaviorTypeId.h`,
and `GameplayTypeIdentityErrors.h`. Scene cell schema descriptors use these
headers through `HoroEngine::SceneCellSchemas`. `GameplayAuthoringModel`
re-exports the identity target for callers using `SerializedComponent.h`,
`BehaviorTypes.h`, or `GameplayErrors.h`. The isolated schema test builds
with the identity target and exercises the existing parsers and error codes.

### PLT-001.5 Android storage boundary

`HoroEngine::Platform` solely owns the additive `Horo/Platform/AndroidStorage.h`
logical roots, opaque process-local document handles and bounded storage service.
The generated standalone public-header consumer verifies the staged contract.
`AndroidStorageAdapter.h` remains target-private and is visible only to the
explicit Android storage regression target. Android AssetManager/native file
descriptors never appear in public Horo headers. Existing callers need no migration;
opt-in host composition and grant/owner lifetime are documented in
[Android Platform Host](./android-platform-host.md#plt-0015-adapter-and-host-migration).

### AUD-003.3 playback boundary and migration

`HoroAudioApi` owns the additive `Horo/Audio/AudioVoiceControls.h` intent/cursor
values. `HoroAudioPlayback` solely owns `Horo/Audio/AudioVoicePlayback.h`, with
explicit one-way public dependencies on AudioDsp and AudioApi. AudioCommands
carries the Api value without depending on Playback or a backend. Api gains no
DSP dependency; native APIs and private registry implementation remain hidden.
Generated standalone consumers compile all four owning target surfaces.

Existing registry/resampler callers remain source-compatible. Opt-in hosts link
AudioPlayback, retain the canonical registry, and transfer exclusive ownership
at a quiescent boundary; ordinary control APIs may not race callback checks or
rendering. The AudioCommandPayload extension requires exhaustive visitors to
handle AudioVoiceControlRequest. Normalization and critical classification are
migrated here; there is no second compatibility control state machine.

### RUI-005.8 Navigation Input Boundary

`HoroEngine::RuntimeUiInput` solely owns the additive
`Horo/Runtime/Ui/UiNavigationInput.h` contract. It composes the existing Input
router, Runtime UI focus graph and action queue through their public contracts;
Input and Runtime UI retain their existing one-way dependencies. The text-input
adapter stays target-private. No existing caller changes signature.

Hosts opting into navigation compose `DefaultUiNavigationActions` into their
Input action map, copy the eight digital action IDs into the adapter descriptor,
provide the separate signed `ui.navigate` action and explicit Input player
assignment, then bind their existing presented focus graph and matching action
queue. They pump once per committed snapshot before gameplay capture, rebind
after publishing a complete UI or binding replacement, and suspend/stop input
before retiring its borrowed owners. The adapter does not create a UI service,
renderer, device assignment or second focus graph. The generated staged header
consumer and `HoroRuntimeUiNavigationPublicHeaderConsumer` exercise this boundary.

Input's existing value-only `ReadAction` remains source-compatible. New consumers
use `ReadActionEvidence` for canonical source and typed admission status; legacy
consumers can query `LastActionStatus`. A full 4,096-entry exact gamepad transition
ledger refuses an action atomically with `CapacityExceeded`, preserving prior
consumers and rolling back that action's key, pointer, wheel and gamepad admission.
The next committed frame releases the ledger. Keyboard and pointer ledgers use
fixed bitsets. These are runtime storage changes with no profile/wire migration.

Every header has exactly one classification:

| Classification | Location | Visibility |
|---|---|---|
| SDK/public | `include/Horo/` | The owning target and consumers that link it. |
| Internal-shared | Owning module source tree | Only explicitly named internal targets; never installed or transitively exposed by a public target. |
| Target-private | Owning module source tree | The target implementation only. This is the default for `src/` headers. |

Public placement is a compatibility commitment, not merely a convenient include
path. Moving a source header into `include/Horo/` requires a stable owner, a narrow
contract, Doxygen documentation, migration notes, and consumer coverage.

## Editor Composition Headers

`HoroEngine::EditorServiceRegistry` owns `EditorServiceRegistry.h` and can be
used without linking the editor feature composition. `HoroEngine::EditorWorkspaceLayout`
owns `EditorWorkspaceEvents.h` together with the layout identities in its event
payloads. `HoroEngine::EditorAssetImportModal` owns `AssetImportModal.h` and
operates on the importer catalog and publication capability supplied by its
caller. All three keep the existing include spelling. Standalone compile probes
use the declared owners and staged headers.

Consumers of screen navigation link `HoroEngine::GuiScreenHost`. A caller that
registers built-in project startup routes links `HoroEngine::EditorStartupScreens`.
`StartupScreenFactories.h` carries those factory declarations. Existing callers
can include `DefaultScreenFactories.h` through `HoroEngine::Gui`. A caller that
provides Asset Import source previews uses `SetPreviewTextures` with the existing
UI-thread texture capability.
The preview still borrows its texture owner and releases textures before that
owner shuts down. Its source-preview test runs through the texture contract.

Sequence timeline state is available from `SequenceTimelineState.h`. Editor
command producers use `SceneTransactionContext.h`, `PhysicsInspectorTypes.h`,
`NavigationDefinitionSnapshot.h`, and `NavigationInspectorEdit.h` for detached
requests and leases. Existing owner headers expose the same types. The owning
targets stage both include paths and their public-header consumers compile each
header independently.

`HoroEngine::EditorSceneEditPreparation` owns `InspectorBehaviorTarget.h` for
the exact attachment selection and its size limit. Workspace command producers
can include it directly. Preparation callers can get these values through
`InspectorBehaviorBinding.h`.

`CinematicTime.h` owns the curve and sequence time types. `CameraViewContext.h`
owns the view identity and transition admission data. Workspace composition
uses `HoroEditorPlaySceneCompositionInternal` for the injected scene factories
and collision receipt. The concrete Play controller, camera preview, and
streaming preview headers enter the compilation units that own or use them.

## GAI-002.4 Sight Integration Boundary

`HoroEngine::AISightIntegration` solely owns the additive public
`Horo/AI/PerceptionSight.h` contract and depends on `AISceneIntegration` and
`Physics`. Core `HoroAI` and `RuntimeScene` gain no Physics dependency. No private
Physics header or native solver type is exposed. `PerceptionSpatialBroadphase.h`
remains owned by `AISceneIntegration`; its additive `ListenerPosition` accessor
supplies the exact frozen position used for candidate gathering. Existing callers
need no signature migration. Opt-in host wiring and lifecycle migration are
documented in the sight section of
[Navigation and AI Architecture](../runtime/navigation-and-ai-architecture.md).
Generated `HoroAISightIntegrationPublicHeaderConsumer` and
`HoroAISceneIntegrationPublicHeaderConsumer` compile each staged public header;
`HoroAISightTests` consumes only declared public dependencies.

## AUD-002.8 Streaming Service Boundary

`HoroEngine::AudioApi` owns the additive `Horo/Audio/AudioStreamingService.h`
contract. Decoder/source providers migrate their callback state to Foundation's
type-checked `BorrowedCallbackContext`; the reason, affected callers and unchanged
ownership obligations are recorded in
[the migration guide](../../guides/audio-streaming-provider-migration.md).
Hosts opting into package streaming supply a retained cooked-generation opener,
the process JobSystem, exact decoder facts and explicit budgets. The service
does not select packages or a device. Its sole callback port is borrowed by one
render epoch and detached before control retires the stream. The generated
`HoroAudioApi` public-header consumer checks the staged header and its declared
Foundation/Assets dependencies.

The existing `HoroEngine::AudioCook` header `AudioCooker.h` additionally owns
`MakeCookedAudioStreamSource`. The host explicitly binds an immutable bounded
cooked provider and retains no mutable publication pointer. The adapter verifies
AST and Audio schemas on a worker and owns decoded-generation payload lifetime.
There is no AudioApi-to-AudioCook dependency or source-import fallback. Existing
cook callers need no migration; generated AudioCook public-header consumers and
filesystem/archive streaming regressions cover the additive composition route.

## PLS-002.5 Product Composition Boundary

`HoroEngine::PlatformServices` owns the additive
`Horo/PlatformServices/PlatformServicesComposition.h` host contract. No existing
frontend caller or provider ABI/profile bit changes. Hosts opting into product policy
supply an immutable configuration, verified product evidence, a fresh generation and
one exact exclusively owned backend factory. `PlatformProjectConfiguration::SelectedServices`
now exposes the already validated selected manifest claims; it is not a second policy
registry. Existing provider lifecycle callers must use a configuration whose profile
matches the admission owner. Generated `HoroPlatformServicesPublicHeaderConsumer` and
`HoroPlatformServicesExtensionPublicHeaderConsumer` targets verify the staged headers;
the standalone composition test target links only PlatformServices and test support.

## ERR-001.5 Host Translation Boundary

`HoroEngine::HostErrors` solely owns the additive public
`Horo/Hosts/ErrorTranslation.h` contract. It depends publicly only on Foundation
and privately on the existing JSON library; GUI, CLI, MCP and Python protocols
introduce no reverse Foundation dependency. Its generated
`HoroHostErrorsPublicHeaderConsumer` verifies the staged header boundary.
EditorServices declares a public HostErrors dependency for the additive
`NotificationEvent::errorDetail` and `PublishApplicationError` contract. The
generated EditorServices public-header consumer verifies that dependency.
Source callers of existing notification methods keep their behavior. Binary
consumers rebuild for the additive event layout; adopting hosts explicitly create
the registry-backed mapping scope described in Error And Diagnostics.

## AUD-007.9 Focus Policy Boundary

`HoroEngine::AudioCommands` solely owns the additive
`Horo/Audio/AudioFocusPolicy.h` contract. No existing Audio command or backend
caller changes signature. Hosts that opt into focus/suspend behavior resolve a
typed profile, prepare transitions on the Audio control owner, stage them in
FIFO lifecycle capacity, and commit only exact callback/device acknowledgement.
Editor, scene, platform and native backend types do not enter the header. The
generated `HoroAudioCommands` public-header consumer verifies its staged include
boundary; no concrete host adapter is implicitly installed.

## EXT-002.8 Process Observer Boundary

`HoroEngine::Extensions` owns the additive public
`Horo/Extensions/ProcessObserverRegistry.h` contract. Existing process runners,
data-bus consumers, and extension callers require no migration. Opt-in host
composition creates the registry with an explicit event allowlist, supplies
admitted `horo.process.observe` handles and executable module leases, and
marshals content-free notifications to the registry's owner thread. This does
not publish an OS process runner or new native authority. The generated
`HoroExtensionsPublicHeaderConsumer` compiles the header through its owning
target's staged include view.

## CHR-007.2 Character Metrics Boundary

`HoroEngine::Physics` owns the additive `Horo/Physics/CharacterMetrics.h` contract.
Existing Character callers retain their behavior: `CharacterFixedTickInput::metrics`
defaults to null. An opting-in host retains the capture through one synchronous
owner-thread tick, then publishes it through an exact-world, revision-scoped
`CharacterMetricBinding` created with handles registered outside the tick path.
The host closes the binding before world replacement. No native Physics or
profiler backend type enters the public contract. The generated Physics
public-header consumer compiles the new header through its owning target.

## RUI-012.3 Template Dependency Boundary

`HoroEngine::UiTemplateGraph` owns the additive
`Horo/UiTemplates/UiTemplateDependencyGraph.h` and `UiTemplateErrors.h` contracts.
This load-time authoring/cook target depends on Foundation, Assets and Packages
for stable template asset IDs, semantic digests, and pinned package identities/
versions. `HoroEngine::RuntimeUi` retains its Foundation/Assets-only dependency
direction and gains no template authority. Existing UI document and runtime
callers need no migration. Authoring/cook callers explicitly link the new target,
prepare an immutable, verified catalog and package lock, then resolve exact
accepted template revisions at load time.
The resolver neither selects packages nor loads assets; it returns a detached
dependency closure and rejects missing, stale, cyclic or incompatible inputs.
The generated `HoroUiTemplateGraphPublicHeaderConsumer` target checks the
staged public-header boundary independently of repository-wide include paths.

## NET-002.7 Inbound Dispatch Boundary

`HoroEngine::NetworkRuntime` owns the additive
`Horo/Network/InboundMessageDispatcher.h` public contract. Existing transport,
codec and session callers retain their signatures. Hosts opting into typed inbound
dispatch construct this route after selecting the transport and codec snapshot,
then install only host-admitted active sessions and weak application handlers.
They must stop/revoke the route before destroying the borrowed transport or codec
snapshot. `NetworkTransportEvent` now carries an explicit zero-based `channel`;
the existing GNS baseline supplies channel zero, so current callers retain their
wire behavior. The NetworkRuntime public-header consumer covers the new header.

## NET-004.9 RPC Gameplay Dispatch Boundary

`HoroEngine::NetworkRuntime` solely owns the additive
`Horo/Network/RpcGameplayDispatch.h` contract. The existing inbound handler
signature remains valid; handlers requiring sender authority override the new
`HandleAdmitted` callback, which receives evidence from the registered session.
Hosts opt in by binding an accepted RPC descriptor generation, admitted peers,
live object roles, exact serializers, module-owned handlers and an explicit
exact-generation code lease covering callback and serializer destruction. They register the
dispatcher with `InboundMessageDispatcher`, call its fixed-step Gameplay drain,
and revoke it before borrowed world or module owners are destroyed. No existing
transport or message codec caller needs migration. The explicit
`HoroNetworkModePublicHeaderConsumer` and generated public-header consumer check
the staged target boundary.

## REL-002.3 Update Discovery Boundary

`HoroEngine::UpdateDiscovery` owns the additive
`Horo/Release/UpdateDiscovery.h` and `UpdateDiscoveryErrors.h` contracts. There
are no existing discovery callers to migrate. Product hosts link this target,
persist channel/check policy, and queue source access away from startup. The
target depends only on `HoroEngine::UpdateManifest`; transports and application
composition remain outside its public interface. Generated standalone public
header consumers verify both headers and their declared dependencies.

## AIA-001.3 Model Provider Boundary

`HoroEngine::ModelProvider` owns the additive `Horo/Agent/ModelProvider.h`
streaming, discovery, feature admission, cancellation and configuration contract.
`HoroEngine::ModelProviderAdapters` owns the additive
`Horo/Agent/ReferenceModelProviders.h` host factories and privately links curl and
JSON for real Ollama and OpenAI-compatible HTTP adapters. No existing caller
migrates. Future editor-agent hosts register these factories explicitly at the
composition root, resolve cloud credentials only at dispatch, and keep tool
execution and approval outside the model adapter. Runtime gameplay AI and
packaged game/server targets do not link either target. Generated standalone
public-header consumers cover both headers without exposing HTTP or SDK types.
The host opts into tool capability only after confirming support for its selected
model; default configuration advertises streaming and optional provider usage.

## TRF-002.2 Import Boundary

`HoroTerrainImport` owns `Horo/Terrain/TerrainSourceImport.h` and depends on
`HoroTerrainApi`; runtime Terrain consumers continue to link `HoroTerrainApi` alone.
The new header is additive: there are no callers to migrate. Hosts that import
Terrain sources link `HoroTerrainImport`, pin any optional decoder contribution for
the synchronous invocation, then publish a detached candidate against the exact
current source revision. Format and codec types do not enter TerrainApi or runtime
headers. The generated public-header consumer compiles the header through the new
target's staged include view.

## TRF-002.3 Tile Cook Boundary

`HoroEngine::TerrainCook` owns the additive `Horo/Terrain/TerrainTileCook.h` contract
and depends on `HoroEngine::TerrainImport` for detached canonical source values.
There are no existing tile-cook callers to migrate. Assets/application hosts supply
the exact source, dependency artifacts, target/toolchain envelope and finite profile;
they retain sole authority for scheduling, cache storage and atomic publication.
The cook produces independently hashed neutral tile payloads and a complete sorted
manifest, without a cache root, runtime state, native handle or global registry.
Generated public-header consumer coverage checks the staged target boundary.

## TRF-004.3 Foliage Placement Cook Boundary

`HoroEngine::TerrainCook` also owns the additive
`Horo/Terrain/FoliagePlacementCook.h` contract. Existing tile-cook callers do not
change. The host supplies an exact integer placement source, validated foliage
definition, capability set, finite limits and target/toolchain envelope. Terrain
Cook returns a detached generation; the owner publishes it against an exact
content revision, and no renderer or runtime-native handle crosses this header.
The standalone public-header consumer checks the owning target's staged include
view.

## TRF-004.4 Foliage Cluster Cook Boundary

`HoroEngine::TerrainCook` owns the additive `Horo/Terrain/FoliageClusterCook.h`
contract. Existing placement and tile callers retain their signatures. Cluster
hosts supply a complete borrowed snapshot of cook-issued placements, verified
geometry artifact digests and conservative unscaled geometry radii enclosing every
admitted LOD and wind envelope. The synchronous cook owns all returned records and
canonical bytes; it never retains those input pointers. A narrowly declared friend
lets the cluster cook recheck placement integrity without exposing mutable placement
storage or changing placement identity/PRNG semantics.
Placement adds read-only target/toolchain/tier evidence, captured from the existing
request, so downstream cook rejects incompatible provenance rather than treating an
opaque placement fingerprint as proof of a matching target. Existing callers keep
their signatures and canonical placement output identities.

Schema-v1 payloads use network-order fixed-width integers, stable typed identities,
source/definition/capability/content provenance, conservative integer bounds and
canonical stable-instance-ID order. They are neutral source artifacts, not native
instance buffers, GPU offsets, selected LODs or draw commands. Complete replacement
membership is explicit; unchanged sources retain their exact cluster IDs and bytes,
while the aggregate revision advances independently. Assets remains the storage,
cache and publication authority. Runtime decoding/consumer activation is not claimed
by this cook slice. Hosts verify independently loaded bytes against a trusted cluster
entry before consuming them, and retain detached roots across owner replacement or
close. The explicit cluster consumer plus generated TerrainCook header consumers
exercise the same staged owning-target boundary.

Count and byte admission uses the captured Terrain tier limits. Byte accounting is
a conservative owned-capacity estimate including neutral records, canonical bytes,
cluster objects and sorting workspace; allocator bookkeeping is not a portable payload
format. Work units count source/record visits, merge outputs and cluster visits.
Geometry bounds use a scaled sphere with outward integer rounding on every axis.
No geometry/capability absence selects a renderer, drops instances or invents fallback.

## REL-002.4 Update Transfer Boundary

`HoroEngine::UpdateTransfer` owns the additive `Horo/Release/UpdateTransfer.h`
and `UpdateTransferErrors.h` contracts. There are no prior transfer callers to
migrate. The product host supplies transport-observed response evidence and
persists checkpoints only after private-file durability. This target depends on
`HoroEngine::UpdateManifest` and contains no concrete network or filesystem
backend. Generated standalone public-header consumers verify both headers.
`HoroEngine::UpdateDownload` separately owns the additive
`Horo/Release/UpdateDownloadSession.h`, `UpdateHttpDownload.h`, and
`UpdateStageReady.h` host adapters.
It depends on UpdateTransfer and Platform, keeps native durable file writes and
the private cURL HTTPS implementation out of the transfer policy target, and has
no prior callers to migrate. Generated standalone header consumers check both
headers and their declared dependencies. cURL is linked privately by the
download adapter; consumers receive only Horo contracts.

## REL-002.5 Update Activation Boundary

`HoroEngine::UpdateActivation` owns the additive
`Horo/Release/UpdateActivation.h` and `UpdateActivationErrors.h` contracts.
It depends on UpdateDownload and Platform, and exposes only Horo-owned paths,
typed package evidence, and host process coordination. There are no prior
activation callers to migrate. Generated public-header consumers check this
boundary and its declared dependencies.

## DFR-002.2 Import Boundary

`HoroEngine::Assets` owns the additive `Horo/Assets/PreFracturedSource.h` FBX
normalization contract. `HoroEngine::DestructionCook` owns the additive
`Horo/Destruction/PreFracturedImport.h` semantic validation and detached
candidate contract, linking `HoroEngine::DestructionApi` and Assets. Existing
`core.mesh` FBX import callers do not migrate: that flattened preview path remains
unchanged. Fracture authoring callers use the new cook target, capture the import
owner revision before preparation, and explicitly accept only the completed
candidate. The generated Assets and DestructionCook public-header consumers
enforce both boundaries. Neither header publishes ufbx, native Physics, or Render
types.
The authoring owner must call `Invalidate()` on source changes to cancel older
preparations before accepting any later candidate; acceptance itself also rotates
the revision and cancellation token. Shutdown closes acceptance but retains the
last immutable snapshot for existing readers.

## DFR-002.5 Collision Artifact Migration Notes

`HoroEngine::DestructionPhysicsCook` owns `Horo/Destruction/ChunkCollisionCook.h`
and depends publicly on `DestructionCook` and `DestructionCollisionArtifacts`. The
`DestructionCollisionArtifacts` target owns `ChunkCollisionArtifact.h`, depends on
DestructionApi/Physics, and contains only the source-free bundle codec. Assets/tooling compositions
link this adapter explicitly; DestructionApi and DestructionRuntime acquire no Physics
cook dependency. `HoroEngine::Physics` owns `PhysicsCompoundCook.h` and its qualified
flat convex compound loader/cache extension. The generated public-header consumers
cover Physics, DestructionCook, DestructionCollisionArtifacts and DestructionPhysicsCook independently.

Chunk mesh cook schema 2 retains solver-neutral collision regions. Schema 1 derived
meshes must be recooked from the existing source/recipe; there is no runtime migration
or implicit enclosing hull. The mesh, graph and dependent Physics fingerprints change,
while authored chunk IDs remain intact. Region IDs hash canonical geometric membership
and remain independent of piece-array order, materials and Physics target. Duplicate
region IDs reject. Imported concave chunks need explicit offline convex normalization;
collision cooking rejects them rather than changing their shape.

The new adapter accepts exact DFR content/mesh digests, Physics target/settings, explicit
per-chunk Physics material slots and finite budgets. Render material slots are never
collision authority. One chunk emits a flat Physics compound, including a one-leaf
compound, so its stable region/material table has one representation. Each leaf uses
Physics convex cooking; the compound envelope embeds verified cooked leaf bytes and
an exact upstream generation/settings digest. Assets remains physical publication and
package authority. One deterministic bundle packages all chunk descriptors/bytes beneath the owning
asset. The loader verifies complete content, mesh, target, settings and every embedded
compound before returning an immutable closure. Runtime consumes catalog descriptors and compound bytes through
`PhysicsCookedShapeCache`; it does not retain or consult the mesh/source/recipe.

No existing caller signature changes. New consumers must retain borrowed request spans
for synchronous cooking and publish through `ChunkCollisionCookOwner` on its owner
thread. Failure/cancellation publishes nothing; content, mesh, target, settings/material
or owner-generation changes reject stale completion. Invalidation cancels old tokens;
replacement and idempotent shutdown preserve reader snapshots and cache leases. This
artifact integration does not change Physics world/body activation contracts.

## REL-001.6 Release Pipeline Boundary

`HoroEngine::Application` owns the additive `ReleaseJobTracker.h` and
`ReleasePipelineExecutor.h` contracts. `HoroEngine::ReleaseService` owns
`ReleaseService.h` and depends only on Application and Foundation. Hosts that
submit release jobs create one process-lifetime service, inject a thread-safe
facts provider and worker factory, and query the service's typed snapshots;
presentation sessions do not own a job. `HoroEngine::ReleaseProcess` owns
`ReleaseProcess.h` and adapts stage-scoped child invocations to the existing
Platform process runner. Existing preflight, profile and target-matrix callers
retain their existing input contracts. Final detached release verification is
opt-in at the Application manifest and candidate boundaries. The host supplies
publisher trust explicitly, and the installed host shares the same signature
document and cryptographic owners. Application has no dependency on Security or
Platform. Stage workers implement typed handoffs and keep temporary resources
until completion or acknowledged cancellation. The generated standalone
public-header consumers verify ownership and transitive dependencies.

## REL-001.22 GitHub Releases Host Boundary

`HoroEngine::ReleaseGitHub` owns the provider-neutral release publication
adapter's GitHub identity contract. `HoroEngine::ReleaseGitHubCli` owns the
additive `GitHubReleaseCliClient.h` host adapter and depends on ReleaseGitHub
and Platform for bounded, shell-free GitHub CLI invocation. Existing
manifest-only callers keep their commit interface. A client publishing
detached final metadata implements `CommitVerified` and verifies both
finalized metadata identities before channel promotion. Hosts compose the
CLI client with their process runner and authenticated `gh` environment.
The generated standalone public-header consumer verifies its transitive
dependency boundary.

## MCP-001.2 Session Boundary

`HoroEngine::McpSession` owns the additive `Horo/Mcp/McpErrors.h`,
`McpSession.h`, `McpInProcessAdapter.h`, and `McpLocalTransport.h` public
contracts. There are no prior MCP session callers to migrate. Future executable
hosts link this target at their composition root, supply the controller and
approved admission snapshots, and retain ownership of process I/O; domain
targets do not link MCP. The generated standalone `HoroMcpSession` public-header
consumer verifies each header with only declared public dependencies.

## PCG-2.4 Cooked Plan Boundary

`HoroEngine::PCG` owns the additive `Horo/PCG/PCGCookedPlan.h` contract. Callers
retain the exact immutable registry snapshot used by `ValidatePCGGraph` through
`CompilePCGGraph`, then may release the graph source and registry: the resulting
plan owns its nodes, pin schemas, routes, defaults, capability requirements, and
canonical bytes. No existing PCG caller changes signature. Future evaluators must
consume the validated cooked plan, not source graph references or runtime handles.
The generated PCG public-header consumer covers the new sole-owned header.

## DFR-002.3 Offline Generator Boundary

`HoroEngine::DestructionCook` owns the additive
`Horo/Destruction/OfflineVoronoi.h` contract. Authoring and asset-cook callers link
that target, capture normalized source bytes and an exact source revision, and provide
an explicit seed, recipe revision, limits, tier, and pinned toolchain fingerprint.
`GenerateOfflineVoronoi` returns a detached candidate. The authoring owner compares
the captured owner/source/recipe generation at `Accept`; generation alone never
publishes a durable asset or changes a runtime world. Existing pre-fractured import
callers do not migrate. The generated DestructionCook public-header consumer covers
the additive header without exposing Physics, Render, editor, or parser types.

## PCG-1.5 Provenance Boundary

`HoroEngine::PCG` owns the additive `Horo/PCG/PCGProvenance.h` contract. PCG evaluation
callers should capture this immutable value from exact graph, input and provider-owner
snapshots, then use its seed and output-hash functions and compare it against a newly
captured current value before reusing derived results. Existing identity, graph and
generation-plan callers have no signature migration. Future evaluators must carry the
provenance root through evaluation and target preparation; the existing generation-plan
seed alone is not a substitute for a complete input snapshot. The generated standalone
PCG public-header consumer compiles the new header through its sole owning target.

## PLS-002.3 Migration Notes

`HoroEngine::Extensions` owns the additive `ExtensionPlatformProvider.h` candidate
handoff and the 1.2 tail of `ExtensionAbi.h`; existing 1.1 modules negotiate their
original host-table prefix without source changes. A provider module that opts in
requires the new callback and version-1 factory descriptor. The new
`HoroEngine::PlatformServicesExtension` composition target owns
`Horo/PlatformServices/PlatformProviderAdmission.h` and publicly links only
Platform Services and Extensions. Hosts adopting provider packages construct
that bridge beside their two existing registries and call owner-thread retirement
finalization before releasing the bridge. Importer-only callers do not migrate.
The generated public-header consumers cover both newly owned headers.

## EXT-002.11 Migration Notes

`HoroEngine::Extensions` owns the new
`Horo/Extensions/BackendServiceRegistry.h` public contract. Backend-only service
adapters link Extensions directly and publish typed service implementations only
from an application composition root. This is the first callable backend-service
registry, so no existing caller signature changes. Future callers replace direct
provider pointers or reusable factories with one-shot calls resolved through an
exact `ApplicationCapabilityProviderLease`; provider-native ABI tables remain
private to their host adapter. The generated Extensions public-header consumer
compiles the new header through its sole owning target.
The lifecycle API returns a typed retirement disposition: a bounded drain can
complete, defer to the outermost re-entrant call, require owner-thread finalization,
or retain the provider and require restart after the shared deadline. Composition
must finalize owner-thread retirements on the recorded provider thread; no deadline
path destroys live provider code. Each registration supplies an opaque shared code
lease, and the reverse-ordered retirement coordinator retains that lease through
`Shutdown()`, service destruction, and any process-lifetime restart quarantine.
Registry and registration owners are non-assignable lifetime boundaries; retirement
operations return their infallible typed disposition directly rather than wrapping
it in an error result with no failure state.
The service object and code lease transfer as one ordering-safe storage value from
the public registration boundary onward. Every rejection, allocation unwind,
successful shutdown, and quarantine path destroys the service before releasing the
code that contains its deleter. Composition permits only one quarantined registry
per process and treats any attempted replacement as a fail-fast restart violation.

`Horo/Vfx/VfxQualityPolicy.h` is owned by `HoroVfxApi`. It adds backend-neutral
immutable capability/policy evidence and pure admission decisions; consumers keep
linking `HoroEngine::VfxApi`, and no include spelling or existing caller migrates.

## Android Lifecycle Boundary

`HoroEngine::Platform` owns `Horo/Platform/AndroidLifecycle.h`. The header exposes
only portable lifecycle observations, generations, snapshots, typed results and
the bounded owner-thread controller. GameActivity, JNI, `ANativeWindow`, Vulkan
and OpenXR types remain target-private. The callback-shaped adapter lives under
`src/platform/android` and is never staged through public usage requirements.
There are no prior Android lifecycle callers to migrate; future Android product
composition consumes this contract while portable Runtime consumers remain free
of Android SDK dependencies. The generated standalone Platform public-header
consumer enforces that boundary.

## Physics Determinism Boundary

`Horo/Physics/PhysicsDeterminismPolicy.h` is owned by `HoroPhysics`. It introduces
the first versioned canonical structural-command key and named seed-stream policy.
Existing Physics structural-command callers migrate from one admission-ordered
sequence to the complete tick/world/scene/target/source key; no second legacy
ordering authority remains. Consumers continue linking `HoroEngine::Physics`, and
native solver identities or random providers are not exposed.

## Physics Debug Snapshot Boundary

`Horo/Physics/PhysicsDebugSnapshot.h` is owned by `HoroPhysics`. It adds an
opt-in completed-tick value model and `PhysicsWorld::CaptureDebugSnapshot` without
changing existing tick or query callers. The world projects current private
Horo identities and its published event/tick evidence into the new source
contract; future backend-neutral producers can fill the remaining unavailable
categories. No compatibility adapter or native solver type is exposed.
Standalone public-header consumer coverage is generated for the new header by
the ownership registry.

## PHY-004.9 Query And Event Capability Boundary

`HoroEngine::Physics` owns `Horo/Physics/PhysicsQueryEventCapability.h`.
It introduces an owner-thread, world-generation-bound client interface over the
existing immediate query descriptor and copied completed-tick event records.
Existing direct `PhysicsWorld::Query` callers continue to compile; hosts that
hand query/event access to another client should issue and revoke this capability
and carry its exact publication identity. No gameplay host, module permission or
solver header is introduced in the public include graph. The generated
`HoroPhysicsPublicHeaderConsumer` compiles the new contract with only the Physics
target's declared public dependencies.

## CLI-001.6 Process Boundary Migration Notes

`HoroEngine::CliHost` remains Foundation-only. Its existing `CliDispatcher.h`
now carries portable cooperative and escalation tokens plus a remaining-deadline
value; the invocation's progress destination is a bounded mailbox. Existing
adapters that use a process runner should be composed by an application target
that links both CliHost and Platform. They cap `ExternalProcessRequest::timeout`
to the remaining CLI deadline, copy the escalation token into the request, and
pass the cooperative token to their injected `IExternalProcessRunner`. Native
handles and termination policy stay private to Platform. No public header changes
owner or include spelling; the generated CliHost and Platform header consumers
continue to compile independently.

Long-lived protocol adapters may supply an `IProcessByteChannel` to the same
runner on an owned worker. The runner preserves raw stdout and partial stdin
writes without blocking on pipe capacity. The adapter bounds its own queues
and can refuse stdout to terminate the process tree. Stderr remains separately
bounded by the existing line capture. Existing line-oriented callers leave the
channel empty and keep their original behavior.

## Build-Tree Contract

`cmake/HoroPublicHeaderOwnership.cmake` assigns each public header to one real
production target. `cmake/HoroTargetBoundaries.cmake` materializes a separate
include view under `build/target-includes/<target>/public` and places only the
owning target's registered headers in that view.

Each build-tree entry forwards to one registered source header. The compiler
records the source header in its dependency graph, so changing its contents
rebuilds affected translation units without regenerating CMake. Public Horo
headers use qualified `Horo/...` includes for other Horo contracts so they
resolve through the declared dependency views.

Each header inventory scan walks the tree once and filters the results to the
supported suffixes. Navigation bake
provenance uses the same suffix filter for private implementation headers.

World, Asset Registry, Asset cook, Terrain authoring, and portable AI targets
declare their header paths in per-owner lists under `cmake/public-headers/`.
Each list contains one `Horo/...` path per line. An isolated Ninja profile regenerates when a list
for one of its targets changes. Before refreshing the graph, Ninja validates the
complete repository inventory, including owners outside the profile. It reuses
a successful validation while the public header paths, registry, and ownership
lists match. A valid change to an inactive owner's list keeps the existing graph
current.

Exact, non-installed internal include views use the same forwarding helper.
SDK exports and packaged headers retain their source contents.

Production targets publish their own view with a build interface. Their declared
`PUBLIC` dependencies publish additional views transitively. Production usage
requirements must not contain the repository-wide `include/` or `src/` roots.
Implementations may read source headers privately, but that path is not inherited
by consumers.

Configure is the first enforcement gate:

- an unowned public `.h`, `.hh`, `.hpp`, `.hxx`, `.inl`, `.ipp`, or `.tpp`
  header is rejected;
- duplicate ownership is rejected;
- a registered path that does not exist is rejected;
- broad source/public include roots are removed from target usage requirements.

With testing enabled, CMake generates one isolated translation unit for every
registered public header. Each generated consumer links only the owning target,
so missing public dependencies or private-header leaks fail during compilation.

## Change Procedure

When adding or moving a public header:

1. Identify the real target that owns the contract.
2. Register the header in the target's list under `cmake/public-headers/` if
   the ownership registry delegates to one. Otherwise, add it to the target
   declaration in `cmake/HoroPublicHeaderOwnership.cmake`.
3. Declare every dependency needed by the header as a target `PUBLIC` dependency.
4. Keep backend, GUI, platform-native, and third-party implementation types out
   of the contract unless the owning architecture explicitly permits them.
5. Build the generated public-header consumer target and every affected real
   consumer.
6. Record caller migration when ownership or include spelling changes.

If another production target needs a header currently under `src/`, do not expose
the source root. Either promote a deliberately stable contract to `include/Horo/`
or create a narrow non-installed internal interface with explicit consumers.

## ARC-001.2 Migration Notes

The initial boundary migration keeps all existing `Horo/...` include spellings.
No caller source rewrite is required. The observable change is intentional:
linking an unrelated Horo target no longer makes every public header available,
and linking EditorModel, EditorServices, Gui, InputSdl, or viewport targets no
longer exports the repository `src/` tree.

Callers that previously compiled through accidental include fan-out must link the
actual owning target. White-box tests that need implementation details must use a
narrow test-private include path or an explicit internal interface rather than
depending on production transitivity.

Implementation targets with complete include declarations use
`NO_PRIVATE_SOURCE_ROOT` when registering their header boundary. CMake keeps
their owning directories and explicit dependencies available without adding
the repository-wide private `src/` include path. RenderSurface, RenderGraphData,
RenderSceneData, ShaderContracts, Editor presentation surface and workspace
dock routing use this boundary. Their public header names and owners are
unchanged.

## RUI-003.5 Migration Notes

`HoroEngine::RuntimeUi` now owns the backend-neutral
`Horo/Runtime/Ui/UiTextLayout.h` contract. Text-layout callers must link
`HoroEngine::RuntimeUi`; the new owner-thread engine consumes borrowed shaped
cluster evidence and publishes immutable positioned results without retaining
source text, renderer handles, or platform state. There are no existing text
layout callers to migrate. The generated `HoroRuntimeUiPublicHeaderConsumer`
and focused Runtime UI text-layout tests cover the public boundary and its
bounded wrapping, overflow, lease, and shutdown behavior.

## RUI-009.1 Migration Notes

`HoroEngine::EditorServices` owns the new `Horo/Editor/UiCanvasDocument.h`
contract and publicly depends on `HoroEngine::RuntimeUi` for the backend-neutral
authored document model. Existing source-open callers continue to use
`SourceFileOpenService`; `.uicanvas` paths now resolve to `DocumentKind::UiCanvas`
through the shared workspace identity registry, while session-local instances,
dirty state, durable fingerprints, and close/reload decisions remain editor-owned.
There are no existing UI Canvas callers to migrate. The generated
EditorServices public-header consumer compiles the new contract through its sole
owner, and the UI Canvas persistence and workspace tests cover the typed boundary.

Legacy editor white-box tests use the non-installed `HoroEditorTestInternals`
interface as an explicit migration boundary. It is test-only and may expose the
source root to its listed consumers while their historical `editor/...` include
spellings remain. New tests should prefer a narrower test-private include path;
do not link this interface from production or SDK examples.

The new `Horo/Navigation/NavigationDynamicRegistry.h` contract is owned by
`HoroEngine::NavigationRuntime`, with `NavigationApi` providing its neutral
identity, area, math, and result dependencies. It introduces no caller migration;
consumers include the header through the runtime target and are covered by the
generated `HoroNavigationRuntimePublicHeaderConsumer` target.

`HoroGui` currently exposes Dear ImGui types in several established public
headers, so `HoroThirdParty::ImGui` remains a truthful public usage requirement.
It may become private only after those signatures migrate to Horo-owned types.
`HoroEditorGlobalDockContract` owns `Horo/Editor/IGlobalDockPane.h` and
publishes its localization and ImGui dependencies. `HoroGui` exports the
contract for existing consumers. Standalone pane implementations link the
contract directly and its generated public-header consumer verifies the seam.
`ProjectAssetImportCommitter` remains target-private behind an out-of-line
`AssetImportModal` destructor; do not reintroduce its `src/` include in the public
modal header.

## AUD-001.2 Migration Notes

`HoroEngine::AudioApi` now owns `Horo/Audio/AudioIdentity.h` and
`Horo/Audio/AudioErrors.h`. New audio consumers must link that target instead of
copying untyped integers or depending on a concrete device backend. There are no
existing audio API callers to migrate. The handle registry remains target-private;
only stable IDs and generation-safe client handles cross the public boundary.

## ERR-001.3 Migration Notes

`HoroEngine::Foundation` owns the new
`Horo/Foundation/ErrorCodeRegistry.h` public contract. Consumers that build or
query the host-validated registry link Foundation directly; the header exposes
only Foundation error and module-descriptor identities and does not publish an
application, platform, renderer, or third-party dependency. Existing error
producers keep their textual `ErrorDomainId` and `ErrorCode` values while module
composition migrates descriptor ownership into `ModuleDescriptor::errorDomains`.

## ERR-001.4 Migration Notes

`HoroEngine::Foundation` owns the new
`Horo/Foundation/ValidationResult.h` public contract. Cook and import validators
that previously returned a bare `vector<Diagnostic>` should create a bounded
`ValidationResultBuilder` from the active immutable error registry, submit every
finding through a module-owned descriptor, then return
`Result<ValidationResult>`. Existing non-validation `Result<T>` APIs and
`Error::diagnostics` callers do not change.

## ERR-001.6 Migration Notes

`HoroEngine::Foundation` owns the new
`Horo/Foundation/Assertions.h` contract. Foundation runtime assertions migrate
to `HORO_ASSERT` for debug-only programmer preconditions and `HORO_INVARIANT`
for checks required in every build. Existing valid `Result` callers keep their
source unchanged; invalid `Value()` or `ErrorValue()` access now fails through
the always-on invariant boundary in every configuration. Boundary input remains
typed `Result`/diagnostic validation. The generated Foundation public-header
consumer compiles the new header through its sole owning target.

## GAM-001.5 Migration Notes

`HoroEngine::Foundation` owns the canonical
`Horo/Foundation/AssetCookTargetId.h` public contract shared by Assets and
GameplayApi. Existing asset-pipeline consumers may keep including
`Horo/Assets/AssetCook.h` and using `Horo::Assets::AssetCookTargetId`; that name
is an alias to the single Foundation-owned type, so persisted cook-target text
and the existing 16-bit envelope limit remain compatible. Gameplay descriptors
use the same type but admission retains its narrower 96-byte project-module
boundary. New direct consumers link Foundation and include the owning header;
they must not introduce a second parser or stringly typed target identity. The
generated Foundation public-header consumer and Assets/Gameplay callers cover
the ownership migration.

## CIN-001.4 Migration Notes

`HoroEngine::CinematicModel` owns the new `Horo/Cinematic/CurveSampling.h`
contract. Cinematic consumers must link `HoroEngine::CinematicModel`, retain the
immutable key storage borrowed by `ScalarCurveView`, and validate once before a
curve enters frame-hot evaluation. Callers replace accumulated forward-only curve
state with direct `Sample(time)` calls and choose explicit clamp, repeat, or
ping-pong behavior for each boundary. Legacy non-finite values, duplicate times,
and non-monotonic cubic tangents are rejected rather than normalized silently.

## CIN-002.3 Migration Notes

`HoroEngine::CinematicRuntime` owns `Horo/Cinematic/SequencePlayer.h`,
`Horo/Cinematic/SequencePlayerErrors.h`, `Horo/Cinematic/SequenceEvaluation.h`,
and `Horo/Cinematic/SequenceEvaluationErrors.h`. Runtime hosts that own sequence-player
registries link this target directly. Model-only asset, cook and curve consumers keep
linking `HoroEngine::CinematicModel`; the runtime state machine does not widen that
lower-level public surface or introduce an Editor/GUI dependency. Detailed call-site
migration is documented in `docs/guides/cinematic-sequence-player-migration.md`.

## CIN-001.5 Migration Notes

`HoroEngine::CinematicModel` owns `Horo/Cinematic/TransformTrack.h`. Consumers
compile a `TransformEvaluationPlan` at activation from exact generation-checked
bindings and retain the immutable scalar-key storage borrowed by its curve views.
Frame and editor-preview evaluation share the same random-access API and caller-
owned output storage. Root tracks require a canonical `WorldCoordinate64` anchor;
children remain local-space, so callers must not subtract the active origin again.
Scene replacement requires a new plan rather than carrying cached bindings across
the scene-generation fence.

## CIN-001.6 Migration Notes

`HoroEngine::SceneModel` owns `Horo/Runtime/Scene/PropertyBindingRegistry.h` and
`Horo/Runtime/Scene/PropertyBindingErrors.h`. Host composition registers inert
typed component/property descriptors, then freezes one deterministic snapshot before
activation. Accessors validate the owner-provided component instance and must not
retain its pointer. `HoroEngine::CinematicModel` consumes that registry through
`Horo/Cinematic/PropertyTrack.h` and the stable `Runtime::SceneObjectId` contract
from `HoroEngine::Runtime`; it does not duplicate reflection metadata or use
string paths in cooked/runtime track identities. Property plans borrow immutable
curve keys and caller-owned target snapshots, and scene/component generation changes
require revalidation before a setter is invoked. Missing or rejected bindings are
returned as typed diagnostics for editor and runtime adapters rather than silently
skipped.

## PLS-001.2 Migration Notes

`HoroEngine::PlatformServices` owns
`Horo/PlatformServices/PlatformRequest.h` and
`Horo/PlatformServices/PlatformRequestErrors.h`. It has only the public Foundation
dependency and is deliberately separate from `HoroEngine::Platform`, whose operating-
system adapters do not own online-provider requests. No existing caller is migrated.
Future frontend/provider targets consume this boundary by linking PlatformServices;
they must not duplicate request state, retain a provider object in the handle, or rely
on repository-wide include visibility.

## PLS-002.2 Migration Notes

`HoroEngine::PlatformServices` additionally owns
`Horo/PlatformServices/PlatformServiceInterfaces.h` and
`Horo/PlatformServices/PlatformServicesBackend.h`. These are the first published
backend bundle and service interfaces, so no existing caller signature changes. Future
composition roots must inspect and validate the complete capability snapshot before
calling `Activate`; they consume unavailable services through typed failures instead of
nullable pointers. Private provider adapters implement the Horo interfaces while SDK
types, native handles, allocator ownership, callbacks and credentials stay behind the
ADR-131 extension boundary.

## PLS-003.2 Migration Notes

`HoroEngine::PlatformServices` additionally owns
`Horo/PlatformServices/PlatformStableIdRegistry.h`. Project/cook composition must pass
the root project salt and detached ledger candidate to
`BuildPlatformStableIdRegistry`, publish only a successful immutable snapshot and use
the service-specific typed resolution functions for authored keys. Callers must not
derive IDs with `std::hash`, register provider-native values as aliases, erase
tombstones or retain a mapping after its registry fingerprint/revision changes.
Provider adapters validate mappings through opaque digests; concrete provider values,
SDK types and reverse maps remain private. The generated PlatformServices public-header
consumer compiles the registry header through its sole owning target.

## PLS-003.3 Migration Notes

`HoroEngine::PlatformServices` additionally owns
`Horo/PlatformServices/AchievementDefinitionRegistry.h`. Project and cook composition
build a complete immutable definition snapshot against one captured ADR-132 project and registry
fingerprint. Every active achievement stable ID requires exactly one typed definition;
tombstoned, unknown, duplicate, malformed, incomplete, stale or unbounded candidates
fail before publication with field-level diagnostics. Published authority and progress
semantics are immutable across ordinary replacement, while localization keys and hidden
presentation may change. Provider-native identifiers, SDK values and account identity
remain outside this public definition contract.

## PLS-003.4 Migration Notes

`HoroEngine::PlatformServices` additionally owns
`Horo/PlatformServices/PlatformDefinitionRegistries.h`. The shared
`ProgressionAuthorityMode`, `ProgressionValueKind` and `LeaderboardOrdering` now live
in `PlatformServiceInterfaces.h`, their lowest backend-neutral owner, so achievement,
stat and leaderboard definitions use shared types without depending on one another.
Project/cook composition builds stats first, then
leaderboards against that immutable stat snapshot, and presence independently; all
three candidates reference the same captured ADR-132 ledger fingerprint. Public
callers consume only typed definitions and immutable spans. Provider-native mapping,
runtime subject/session handles and raw account identities remain private or
generation-scoped and never enter these durable definition registries.

## PLS-003.5 Migration Notes

`HoroEngine::PlatformServices` additionally owns
`Horo/PlatformServices/PlatformProjectConfiguration.h`. GUI, CLI, headless and cook
composition roots now consume the same immutable typed project-policy snapshot rather
than interpreting provider names or capability flags independently. Provider selection
is exact or explicit Null; an unavailable exact provider never falls through to another
installed contribution. Package/trust composition supplies the selected trusted module
identities, and validation admits only bounded inert contributions from those modules.
Constructing or validating policy performs no discovery, registration, lifecycle call,
SDK initialization or ambient-state mutation. Existing callers require no signature
migration because this is the first published project configuration contract.

## PLS-003.6 Migration Notes

`HoroEngine::PlatformServices` additionally owns
`Horo/PlatformServices/PlatformProviderManifestCook.h`. Cook composition passes
validated immutable ledger, definition and policy snapshots with one exact mapping
revision. The synchronous cook owns both output buffers; no borrowed snapshot or
adapter value survives in them. Hosts recheck the captured source revisions and
atomically publish the two outputs together. Existing callers have no signature
migration. Provider adapters retain native values and produce their private manifests
from the canonical mapping handoff; SDK loading is outside this cook boundary.

## PLS-004.3 Migration Notes

The leaderboard/stat service contract adds typed ranked-page, around-subject and
friends-page queries, explicit finite bounds, signed/unsigned score values, per-kind
capability facts and best-effort frontend cancellation. Provider adapters can now
request cancellation in `PlatformRequestStore` by Horo request ID/generation without
knowing the terminal value type. They must update to
`PlatformServicesBackendInterfaceVersion` 1.1, advertise only query kinds they
implement, preserve the authored score ordering and competition-rank tie semantics,
and validate result pages before terminal publication. Old 1.0 adapters are rejected
by the exact-version activation check; they must not infer support or fall back to a
different provider/query kind. The existing public header owner remains
`HoroEngine::PlatformServices`, whose generated consumer target covers the changed
interfaces.

## PLS-006.2 Migration Notes

`HoroEngine::PlatformServices` additionally owns
`Horo/PlatformServices/PlatformUserSession.h`. `PlatformProviderGeneration` and the
exhaustive `PlatformServiceKind` move to this lower backend-neutral owner so the live
subject and session snapshot can fence service calls without depending on the backend
bundle declaration. `PlatformServiceInterfaces.h` includes the new owner and retains
its existing request signatures.

The provisional aggregate `PlatformSubjectHandle{nonce, generation}` and
`PlatformSessionSnapshot{subject, signedIn}` are intentionally replaced. Callers obtain
a handle only from a validated Active snapshot, branch on `PlatformSessionPhase`, and
revalidate the handle plus `PlatformAccessPolicyRevision` before user-scoped commit.
There is no compatibility `signedIn` boolean, public nonce accessor, serialization or
native account value. Existing provider test fixtures must build detached candidates;
production identity brokers supply cryptographic random nonce evidence and retain the
provider-private authenticated binding outside this public target.

## XRA-001.2 Migration Notes

`HoroEngine::XRCoreApi` owns the typed XR identities, tracking, capability evidence,
contract versions, loader-preflight evidence and error descriptors. It links Foundation.
Consumers of these contracts can migrate their CMake dependency to XRCoreApi with the
same source includes. XRApi links XRCoreApi publicly, so existing XRApi consumers
retain their headers and symbols. Standalone header consumers compile both surfaces
through their staged owner boundaries.

There is no production XR caller to migrate. Future XRRuntime and XROpenXR targets
must consume these Horo types without duplicating them, serializing process-local
identity values, or exposing OpenXR headers, handles, result integers, extension
names, or platform-native types through the public boundary.

## XRA-004.2 Migration Notes

`HoroEngine::XRApi` owns view render plans, multiview scene extraction and light
projection. It links `HoroEngine::RenderApi` for canonical Horo render values.
XR producers replace fixed eye arrays and native swapchain
image values with one bounded `XRViewRenderPlan`; private bridges retain all native
handles. Consumers must revalidate exact session, configuration, origin, and acquired
image generations before Renderer use. There is no existing production XR rendering
caller to migrate.

## TRF-001.2 Migration Notes

`HoroEngine::TerrainApi` owns `Horo/Terrain/TerrainIdentity.h` and
`Horo/Terrain/TerrainErrors.h` with a Foundation-only public dependency. Future
Terrain Runtime, cook, render-extraction, Physics, Navigation and World Streaming
adapters must link TerrainApi explicitly; linking an adjacent subsystem does not
publish Terrain identities transitively. The generated TerrainApi public-header
consumer verifies that no native backend, editor, service-locator or repository-wide
include path leaks through this boundary.

There are no existing production Terrain callers to migrate. Persisted content uses
only the fixed-width stable identity or dataset-plus-tile-coordinate encodings.
`TerrainRuntimeHandle` and `RuntimeFoliageInstanceHandle` are process-local and must
be resolved again after replacement, world unload or shutdown; they are deliberately
excluded from the serialization surface.

## TRF-001.5 Migration Notes

`HoroEngine::TerrainRuntime` now owns `Horo/Terrain/TerrainAsyncJobs.h`. Its public
dependencies are TerrainApi and Foundation; the new target does not publish a
repository-wide source root or native Render/Physics/Navigation headers. Host
compositions that schedule terrain cook, load or edit-preview work must link
TerrainRuntime explicitly and inject their JobSystem, exact runtime/registry
revision fence and capability grants. Existing TerrainApi metadata callers do
not change. No production TerrainRuntime caller exists yet to migrate.

Future producers pass owned immutable candidate inputs to `SubmitCook`,
`SubmitLoad` or `SubmitEditPreview`, then call
`Advance` on the Terrain owner lane at a safe point. They retain candidate and
provider leases until `IsDrained` and consumer retirement acknowledge release;
they do not publish from worker callbacks or reuse a stale result after
`ReplaceFence`. The dedicated public-header consumer is
`HoroTerrainAsyncJobsTests`.

## CIN-001.3 Migration Notes

`HoroEngine::CinematicModel` now owns `Horo/Cinematic/SequenceAsset.h` and has the
deliberate public dependency on `HoroEngine::Assets` required by stable external
`AssetId` references. Consumers that parse, validate, or plan sequence assets must
link CinematicModel directly; linking Assets, Runtime, EditorServices, or a future
cinematic runtime does not implicitly publish the sequence schema.

There was no implemented sequence schema caller to migrate. New persisted sources
use exact schema `1.0`; no legacy schematic `SequenceAsset` structure is accepted as
a compatibility path. Older same-major sources require an explicit migration before
parsing, while newer minor or major versions require a compatible engine. Cook and
reload consumers resolve stable asset identities through an exact registry/provider
snapshot rather than persisting paths, runtime handles, or native backend values.

## Audio Backend Contract Boundary

`HoroEngine::AudioApi` owns the public discovery, format, capability, timing and
borrowed planar-block values. `HoroAudioBackendContract` is a separate,
non-installed interface exposing only `src/audio/backend/include`, not `src/`.
Audio control and concrete adapter targets must link it privately when they are
implemented; it is not a public dependency of AudioApi or an SDK extension ABI.
Its current explicit consumer is `HoroAudioBackendContractTests`. AudioApi tests
also assert that this internal header cannot be found through public usage
requirements. No existing production adapter needs a migration yet.

## Physics Identity Boundary

`PhysicsWorld.h` adds explicit process and detached-world lifecycle ownership to the
same target. Its opaque implementation keeps all Jolt types, allocator hooks, serial
jobs and filter objects private. Public consumers require only the existing
Foundation/Assets boundary; no RuntimeScene or graphics dependency is introduced.
`PhysicsWorldSettings.h` owns validated immutable policy and content identity.
There are no production Physics lifecycle callers to migrate; later scene activation
must prepare privately and bind/publish only at its aggregate commit boundary.

`HoroEngine::Physics` owns `Horo/Physics/PhysicsIdentity.h` and
`Horo/Physics/PhysicsErrors.h`, with a Foundation-only public dependency.
World-scoped Physics handles wrap Foundation's zero-based slot identity rather
than exposing solver IDs. Owner preflight checks representation and world only;
the owning registry must still establish occupancy, generation and lifetime.
There are no existing production Physics callers to migrate. Scene activation
retains its own scene-to-world binding rather than introducing a reverse
Physics dependency on RuntimeScene. The initial target implements only these
contracts; native composition and runtime operations remain separate work.

`PhysicsWorldDescriptor.h` and `PhysicsCapabilities.h` extend the same target with
inert world policy, bounded plan capacity and owner-published capability evidence.
Their validation does not construct a world or establish native/determinism
qualification. Requested fixed delta remains a double value after validation;
profile/solver integration must separately qualify its rate and conversion.
Public consumers continue to depend only on Foundation, with no new native or
SceneRuntime include paths.

`PhysicsPose.h`, `PhysicsShapeDescriptor.h`, `PhysicsBodyDescriptor.h` and
`PhysicsConstraintDescriptor.h` add owned, inert runtime values on the same
Foundation-only boundary. They reuse Scene Math, with no native math, scale
multiplier, renderer handle or RuntimeScene dependency. Their registered public
headers are compiled by the standalone Physics consumer. No existing caller needs
migration; future scene authoring keeps stable IDs and candidate plan indexes
separate from these published-world handle requests.

The initial geometry vocabulary is analytic box/sphere/capsule/static plane;
constraint parameters are fixed/distance only. Cooked hull/mesh/height-field/
compound artifact requests and other joint policies remain separate work, never
primitive or fixed-joint fallbacks. Descriptor validation checks representation,
owner identity and common numeric policy, not native availability, handle
liveness, shape/motion compatibility, filter/material admission or publication.
The enclosing operation must retain leases and bind/revalidate origin/schema
generations at its structural safe point. These descriptors are not self-contained
queued commands or complete native creation operations.

Body speed preflight follows the normative Physics architecture's `500 m/s`
limit rather than proposed ADR-084's conflicting `50 m/s` text. Geometry-dependent
size, dynamic-contact radius, local-cluster bounds and native qualification are
not established by common descriptor validation.

`PhysicsCookedShapeDescriptor.h` extends this boundary with exact asset-local
subresource, cook cache key, payload and Physics target digest references. This
adds the deliberate one-way public `Physics -> Assets` dependency for the existing
`AssetId`; it does not duplicate Assets identity in Foundation or import a native
solver/renderer dependency. The ownership registry and dependency policy encode
the same boundary, and the standalone Physics consumer compiles the new header.
No existing caller is migrated. The earlier Foundation-only statements above
describe the initial identity/analytic slice, not this additional reference surface.

`[PHY-009.2]` adds `Horo/Physics/PhysicsMetrics.h` to `HoroEngine::Physics`.
The header exposes only bounded Horo measurement values, exact Physics world/revision
identity and Foundation Telemetry handles already registered by process composition.
It adds no solver SDK, renderer, editor, platform clock, metric store or profiler
backend dependency. Existing Physics producers migrate by supplying one immutable
post-publication snapshot and pre-bound handles; metric dimensions are never resolved
on the fixed-tick path. The generated standalone Physics header consumer verifies the
same ownership boundary.

Reference validation does not read an artifact, recompute a target key or establish
geometry readiness. Full target encoding and envelope verification remain the
owning cook/runtime work; opaque digest equality alone cannot prove a correct
canonical preimage or admit native bytes. Optional digest fields distinguish
missing evidence from an explicitly supplied all-zero digest representation.

`HORO_BUILD_PHYSICS_NATIVE` selects the private pinned Jolt library or an omitted
implementation of the target-private build compatibility check. `Physics` links
the native target privately; no native include paths, types or compile definitions
are public usage requirements. The ordinary Physics test consumer rejects native
SDK visibility at compile time. A separate native-boundary test deliberately
links Jolt to verify binary ABI mismatch rejection and unchanged factory/allocator
state. The check itself never registers types or initializes a world; explicit
activation and world teardown remain the scene lifecycle owner's responsibility.

## Gameplay AI Blackboard Boundary

`HoroEngine::AI` owns `Horo/AI/AIIdentity.h`, `Horo/AI/BlackboardSchema.h`, and
`Horo/AI/BlackboardInstance.h` with a Foundation-only public dependency. The
instance contract reuses the existing strong agent/schema/key identities and typed
schema values. Its public storage, snapshots, write batches, generation fences,
revisions, and diagnostics contain no RuntimeScene, editor, MCP, network, platform,
or backend-native types. The owning Scene adapter creates and tears down instances;
only its `BlackboardSync` safe point applies staged mutations.

`BlackboardInstance.h` is registered to the existing AI target and compiled by the
generated standalone public-header consumer. This slice introduces no production
caller migration and no second schema/value authority. Future AI runtime composition
must consume this contract instead of duplicating string-keyed storage or exposing
mutable instance memory to worker tasks.

`Horo/AI/DecisionAssetValidation.h` extends the same Foundation-only AI boundary
with stable decision-asset/node/provider identities, typed schema requirements,
source-located validation findings, and immutable plans that own their admitted
blackboard schema snapshot. Node descriptors and asset catalogs remain inert
borrowed metadata; package and script providers are not invoked during validation.
Future Behavior Tree, state-machine, and utility asset adapters map their semantic
nodes into this contract and must not add display-name or widget lookup fallbacks.
Invalid recompilation is rejected by `DecisionAssetPlanStore` without replacing the
last valid plan, so existing runtime callers require no migration until a concrete
decision-graph asset family adopts the adapter seam.

`[GAI-002.7]` adds `Horo/AI/PerceptionMemory.h` to the Foundation-only `HoroAI`
public boundary. It owns fixed-capacity, per-agent, scene-incarnation-scoped stimulus facts,
not `RuntimeScene` objects or raw entity pointers. `HoroAISceneIntegration` owns the
separate `Horo/AI/AIScenePerceptionSource.h` conversion and live-generation query
adapter. Both headers are registered to their actual targets and exercised by the
generated public-header consumers. This is a new contract with no production caller
migration; future sense producers and scene activation must compose these APIs
instead of adding a reverse RuntimeScene dependency to HoroAI.
`[GAI-002.3]` adds `Horo/AI/PerceptionSpatialBroadphase.h` to the existing
`HoroAISceneIntegration` public boundary, not Foundation-only `HoroAI`: scene
generation validation belongs at the integration edge. Its snapshot owns finite
listener/source values and an immutable spatial index; workers retain it without
borrowing a RuntimeScene. The header is registered to that one target and checked
by its generated public-header consumer. No existing production caller migrates
in this slice; later perception composition must publish after the structural
safe point and pass the same revision to bounded sensing workers.
`Horo/AI/EnvironmentQuerySchema.h` is owned by the same Foundation-only AI target.
It defines bounded, versioned EQS authoring metadata and inert native/script/package
descriptor snapshots. Stable query, result, item, context, generator, test, stage,
and property IDs are independent of editor labels and source-vector order; explicit
stage execution order is part of semantic meaning. Authoring capture retains unknown
stages and missing contributions for degraded editing, while plan admission rejects
every unavailable, incompatible, or unsupported stage before execution. AssetRegistry
binding, cooking, scheduling, and provider execution remain in their owning later
composition boundaries; this header adds no backend or scene dependency.
`[GAI-004.3]` retains admitted context dependencies in that existing Foundation-only
plan and adds `Horo/AI/EnvironmentQueryContexts.h` to `HoroAISceneIntegration`.
The new header is the RuntimeScene-facing capture boundary, not a reverse dependency
from `HoroAI`; it owns no mutable Scene pointer in published values. The generated
public-header consumer covers its declared AI and RuntimeScene dependencies. Existing
schema callers need no migration; later EQS executors must submit the plan's
requirements through this scene integration seam rather than resolving contexts
independently in each consumer.

## PCG Identity Boundary

HoroEngine::PCG owns Horo/PCG/PCGIdentity.h and Horo/PCG/PCGErrors.h.
The public contract contains only durable authored identities and exact graph-revision
associations, with a Foundation-only dependency. Its canonical encodings cannot
represent pointers, container positions, runtime registry handles, callbacks,
filesystem paths, or backend-native values. Existing callers require no migration
because this is the first published PCG API slice.

`[PCG-1.3]` adds `Horo/PCG/PCGPointSchema.h` to the same Foundation-only owner.
Consumers now use its canonical immutable schema, typed columnar point snapshots and
exact provider-neutral tier limits instead of publishing free-form per-point maps.
The contract uses only Foundation and Horo Scene Math values; Scene, target-owner,
renderer, editor, platform and native backend authority remain outside HoroPCG.
Rejected replacement candidates do not mutate or invalidate the last good snapshot.

`[PCG-1.4]` adds `Horo/PCG/PCGRegistry.h` to `HoroEngine::PCG`. The header publishes
only inert descriptors, closed Horo capability/profile values, bounded host-owned
registry mutation and immutable generation-fenced queries. It does not publish
RuntimeScene, Editor, Render, Platform, service-locator, callback, filesystem or native
backend types. Existing consumers require no migration because no earlier PCG registry
surface existed. Future PCG hosts must compose this registry explicitly instead of
using static registration, ambient discovery or backend-name fallback.

## Animation Identity And Component Boundary

`HoroEngine::AnimationApi` owns `Horo/Animation/AnimationErrors.h`,
`Horo/Animation/AnimationIdentity.h`, and `Horo/Animation/AnimationComponents.h`.
Its only public dependencies are Foundation and Assets for typed results/errors,
generation-safe slots, and the canonical persistent `AssetId`. RuntimeScene,
Physics, Render, editor, platform, native animation middleware, pose buffers,
callbacks, and service-locator types remain outside this public boundary.

This ANI-001.2 slice introduces inert identity and component values plus bounded
association validation. It does not create an animation runtime, load an asset,
allocate pose storage, issue a lease, evaluate a graph, consume root motion, or
register a scene component. No production caller requires migration because this
is the first published Animation API slice. Future animation runtime, scene cook,
physics handoff, cinematic, and render-extraction targets must link AnimationApi
explicitly instead of duplicating IDs or persisting process-local handles. The
generated standalone public-header consumer verifies this staged dependency
boundary.

ANI-001.3 adds `Horo/Animation/SkeletonAsset.h` to the same owner. Import, cook,
scene conversion and future runtime evaluators consume one immutable validated
snapshot whose joint order is canonical and parent-before-child. Stable joint and
socket identities remain independent of dense positions and advisory names. Reload
validates the same persistent skeleton identity before publication; cancellation or
shutdown rejects the detached candidate without replacing the last good snapshot.
No Physics, Render, RuntimeScene, editor, filesystem, parser, or native animation
dependency is added to the public boundary.

ANI-001.4 adds `Horo/Animation/SkeletalMeshSkinning.h` to the same owner. It
publishes immutable, bounded skeletal-mesh skinning data and an explicit stable
mesh-joint-to-skeleton-joint remap bound to one skeleton publication generation.
Validation canonicalizes LOD, section, palette, and influence order before
publication and rejects lifecycle, reload, version, stale-generation, range, and
limit failures transactionally. Renderer buffers, backend handles, mutable pose
palettes, import parsers, scene instances, and filesystem state remain outside
the public boundary; existing AnimationApi consumers require no migration.

ANI-001.5 adds `Horo/Animation/PoseStorage.h` to the same owner. Runtime
composition creates one bounded arena for an exact runtime and immutable publication,
then performs allocation-free owner-thread pose mutation and hierarchy evaluation.
External consumers receive move-only immutable leases instead of mutable spans or
recyclable pointers. Frame reset, cancellation, reload, and shutdown preserve exact
runtime, skeleton, frame, slot, and semantic pose generations. The contract adds no
RuntimeScene, Physics, Render, job-system, platform, editor, service-locator, or
backend-native dependency; those future adapters must consume AnimationApi explicitly.

## World Streaming Source Geometry Boundary

The portable `HoroEngine::WorldPartitionModel` target owns the existing
`StreamingSourceDescriptor.h`, `StreamingDesiredState.h` and
`StreamingSourceRange.h` paths and their pure validation and range evaluation.
Runtime consumers continue to get those contracts through
`HoroEngine::WorldStreaming`. Modules that only author source geometry can link
the portable model without the residency service. `HoroEngine::EditorWorldSourceGeometry`
owns `WorldSourceEdit.h` and `WorldSourceGeometry.h`. Callers of
`PartitionedWorldWorkspace.h` keep the existing public declarations through its
geometry dependency. The World Composition profile builds the isolated geometry
tests and generated public-header probes for these owners.

## World Streaming Origin Frame Boundary

`Horo/WorldStreaming/OriginFrame.h` is owned by `HoroWorldStreaming`. It exposes
only Horo Foundation scene-math, strong-identity, result, and World Streaming
error contracts. The header owns canonical-to-local conversion and immutable
frame lease semantics; it has no Scene Runtime, renderer, physics, native,
editor, or GUI dependency. Trigger policy, participant coordination, and backend
adapters remain outside this public identity boundary.

`[WST-002.8]` adds `Horo/WorldStreaming/StreamingSourcePrefetch.h` to the same
`HoroWorldStreaming` owner. It reuses the existing source descriptor, exact
canonical coordinate and bounded path-volume contracts without exposing a camera,
character controller, Scene Runtime, network, renderer, platform clock or native
backend type. Hosts retain source registration and clock ownership; the public
function only projects immutable caller-supplied evidence. The generated public
header consumer continues to verify the Foundation/Assets-only staged boundary.

`[WST-003.5]` adds `Horo/WorldStreaming/SharedAssetResidency.h` to the existing
`HoroWorldStreaming` owner. The public boundary uses the already declared Assets
dependency for stable `AssetId` and World Streaming's own revision, fence, service
and owner identities. It does not expose an asset-cache implementation, raw cached
object, allocator, filesystem, renderer or native provider type. Hosts and cache
adapters migrate by presenting exact cache allocation revision/byte facts and by
routing actual retirement acknowledgements back to the authority; consumers do not
become cache owners. Existing public consumers retain the same target dependency.

ANI-001.6 adds `Horo/Animation/AnimationClip.h` to the same owner. Asset and runtime
composition replace ad hoc floating-point cursors and untyped wrap flags with exact
nanosecond-tick time, reduced sample-rate metadata, stable generation-fenced clip and
additive-reference identities, and immutable canonical joint tracks. Load/cook may
allocate while validation and canonicalization run; directed traversal and sampling
are bounded, allocation-free, and write only caller-owned pose storage after complete
preflight. The public boundary adds no RuntimeScene, renderer, physics, filesystem,
job-system, codec, middleware, callback, or backend-native dependency.

## Destruction Identity Boundary

`HoroEngine::DestructionApi` owns `Horo/Destruction/DestructibleDescriptor.h`,
`Horo/Destruction/DestructionCommand.h`, `Horo/Destruction/DestructionIdentity.h`,
`Horo/Destruction/DestructionRegistry.h`, `Horo/Destruction/DestructionStateMachine.h`
and `Horo/Destruction/DestructionErrors.h`.
Its public dependencies are limited to
Foundation and Assets for typed results/errors, the shared SHA-256 value and the
path-independent `AssetId`. Physics, Render, RuntimeScene and native provider headers
remain outside the public boundary.

This `[DFR-001.2]` slice introduces identity values and validation only; it does not
create a runtime world, registry, fracture artifact, physics body or render resource.
No production caller requires migration because the destruction target did not
previously exist. Future cook/runtime targets must consume this owner rather than
duplicate identities, expose native handles or infer stable identity from names, paths
or table positions. The standalone Destruction API test consumer verifies the staged
header dependency boundary.

The `[DFR-001.3]` slice adds immutable typed health, behavior, cleanup, replication,
feature-tier and finite-limit descriptors plus allocation-free admission validation.
Consumers migrate from duplicated numeric limits or provider selection to the exact
provider-neutral tier profile and typed failures. The header introduces no Physics,
Render, RuntimeScene, platform or native provider dependency.

The `[DFR-001.4]` slice adds `Horo/Destruction/DestructionStateMachine.h` to the same
owner. DestructionRuntime composition creates the immutable state from an admitted
descriptor and serializes candidate commits at its owner safe point. Producers prepare
generation- and revision-fenced commands against immutable snapshots; they do not
mutate scene components, retain backend handles or publish detached work directly.
Exact retries are idempotent, conflicting command reuse is rejected, and replacement,
cancellation and shutdown preserve the last published snapshot until a legal successor
commits. Existing prototypes with mutable health/state fields must migrate to this
single-owner contract rather than dual-write both representations.

The `[DFR-001.5]` slice adds fixed-size impact, explosion, collision, damage and
script commands with exact authority, capability, generation, revision and fixed-tick
evidence. Callers validate the immutable value before queue admission, then lower it to
the existing state-machine command without changing its identity. Durable terminal
results preserve successful, rejected, cancelled, unsupported and failed dispositions
as closed types. Producers must migrate from provider handles, callback mutation and
message parsing to this contract; rejected or stale private work is discarded and is
never published as a partial fallback.

The `[DFR-001.6]` slice adds the explicit fixed-capacity registry, immutable value
snapshots, bounded queries and capability projections. The composition owner copies
only current backend-neutral publication evidence into the registry; membership never
owns a destructible or extends Scene, Physics, Render, artifact or authority lifetime.
Consumers link `HoroEngine::DestructionApi`, retain snapshots for read-only work and
revalidate generation/state/capability revisions before live operations. Ad-hoc global
registries, mutable record exposure, native handles and silently widened queries have no
compatibility path.

## DFR-003.2 Migration Notes

`HoroEngine::DestructionRuntime` owns the new
`Horo/Destruction/DestructionDamageRuntime.h` contract and publicly links only
`HoroEngine::DestructionApi`. The generated runtime public-header consumer checks this
boundary. Hosts that process typed damage or post-step collision commands should link
the runtime target and replace direct health/state-machine mutation with detached
`Prepare` and owner-safe `Commit`, publishing the returned value with their aggregate
Scene/Physics/Render transaction. The API exposes only Horo identities, typed commands,
revisions and results, with no native Physics handle or callback.

`DestructibleDescriptorData` is now contract version 2. Producers of version-1
descriptors must explicitly migrate to version 2 and set
`behavior.minimumDamageIntervalTicks` (zero preserves the prior no-cooldown behavior)
before validation. Version-1 data is rejected; there is no second legacy policy path.
Existing `HoroEngine::DestructionApi` consumers continue linking their current target
for the identity, descriptor and state-machine contracts.

## DFR-006.4 Replication Boundary

`HoroEngine::DestructionReplication` owns
`Horo/Destruction/DestructionReplication.h` and publicly depends on the existing
`DestructionApi` and `NetworkApi` owners. NetworkApi does not depend on Destruction:
the DFR adapter contributes an inert Network-owned descriptor and bounded typed
serializers at host composition, then encodes owner-captured semantic values. The
generated public-header boundary and `HoroDestructionReplicationTests` exercise this
new consumer dependency. Hosts migrate DFR replication contributions to this target;
they must not mirror the state by generic property paths, native body handles or a
second Network-owned destruction authority. The schema is exact version 1.0; future
semantic field changes require a new ID/version and explicit compatibility migration.

## NAV-002.7 Migration Notes

`HoroEngine::NavigationApi` additionally owns `Horo/Navigation/NavMeshData.h`.
The public contract depends only on existing Foundation, SceneMath and NavigationApi
types; it exposes no Recast/Detour header, handle, flag, allocator, codec or filesystem
type. The generated staged public-header consumer therefore continues to enforce the
backend-neutral boundary.

Earlier borrowed polygon topology remains a provider activation seam and is not a
persisted format. Cook, cache, cell-packaging and runtime-loading work must migrate to
the versioned `NavMeshData` contract rather than serialize that activation descriptor.
There is no byte-level legacy migration: unsupported or corrupt derived output is
invalidated and recooked from authoritative navigation source. Provider-private payloads
are optional exact-match accelerators and never replace portable metadata as semantic
authority.

## NAV-003.2 Migration Notes

`HoroEngine::NavigationApi` additionally owns
`Horo/Navigation/NavigationBakeInput.h`. The header composes only existing
Foundation-owned math/digest values and NavigationApi-owned profile, registry and
source-geometry contracts; it adds no Assets, RuntimeScene, Physics, provider,
filesystem, job-system or editor dependency. Generated isolated public-header
consumers verify the same staged Foundation-only dependency boundary.

Bake callers migrate from iterating raw source snapshots directly to
`NavigationBakeInputSnapshot::Create`, passing one exact revision fence plus stable
surface/profile/source bindings and modifier volumes. Tile builders consume only the
canonical partition, triangle and modifier spans. Final publication calls
`ValidatePublication` with the current complete revision/source evidence and operation
state. Existing geometry callers remain source-compatible because the new coordinate
convention defaults to canonical right-handed Y-up metres; noncanonical producers must
declare axes and metres-per-unit explicitly rather than pre-swizzling undocumented data.

## PCG-2.2 Migration Notes

`HoroEngine::PCG` additionally owns `Horo/PCG/PCGGraphAsset.h`; the target remains
Foundation-only and backend-neutral. The graph source uses the existing PCG stable
identity and operational-tier contracts, while new edge and exposed-input identities
remain distinct authored domains. Public-header consumer coverage compiles the new
header through the staged owner boundary.

Provisional graph containers must migrate to `PCGGraphAsset::Create` and the canonical
`HPCG` schema instead of persisting vector indexes, labels, addresses or native node
objects. Callers provide an immutable catalog projection and explicitly choose reject
or inert-preservation behavior for unavailable node types. There is no implicit legacy
decoder: schema 1.0 requires a host-composed bounded migrator and every migrated value
passes the ordinary schema 1.1 validation before publication. Assets continues to own
the enclosing asset identity, bytes, revision transaction and physical storage.

`[PCG-2.3]` adds `Horo/PCG/PCGGraphValidation.h` to `HoroEngine::PCG`. The public
surface consumes only the existing immutable graph-source and registry contracts and
publishes bounded typed validation output; no compiler, evaluator, target subsystem or
backend type crosses the boundary. Callers that previously inferred readiness from
source validity must now retain an exact registry snapshot, call `ValidatePCGGraph`,
and hand the returned generation-fenced dependency order to the later compiler. There
is no compatibility path for ambient runtime discovery or best-effort fallback.

## Runtime Save Operation Boundary

`[SAV-001.6]` adds `Horo/Runtime/Save/SaveOperation.h` to `HoroEngine::Runtime`.
The public contract reuses the application-owned Foundation `OperationId` and exposes
only typed save stages, exact bounded progress, immutable terminal evidence,
cooperative cancellation and completion observation. It owns no scheduler, storage,
filesystem, cloud, scene, editor, UI or backend capability. The generated standalone
Runtime public-header consumer compiles the contract through its registered owner.

Runtime save producers create the move-only controller only after application
operation admission, retain it until exactly one terminal result is published and
hand copyable handles to polling or callback consumers. Existing ad hoc save-job IDs
must migrate to the application `OperationStore` identity instead of creating another
operation store. Callers request cancellation without waiting; producers observe it
before entering `BeginCommit`. Once that atomic gate succeeds, cancellation is too
late and terminal publication reports the actual committed, not-committed or unknown
outcome. Completion callbacks are bounded, run outside the operation lock on the
registering or terminalizing thread and must remain non-blocking. Admission also
preallocates cancellation and abandonment failures plus callback storage. A terminal
transition moves the final snapshot into retained immutable in-state storage before
releasing observers, so destructor-driven abandonment and callback dispatch cannot
lose terminal publication to a later allocation failure. Admission allocation failure
has its own typed identity. Each operation kind has a closed monotonic stage order and
an exact completed predecessor for `BeginCommit`; pre-commit stages cannot be published
after the gate. Handles retain shared state across user callbacks, and producer
replacement detaches prior state before abandonment dispatch so reentrant release or
move assignment cannot invalidate callback evidence or orphan the installed operation.

## Scene Publication And Save Presentation

`HoroEngine::RuntimeSceneService` owns the lifecycle service and stages
`Horo/Runtime/Scene/SceneInstances.h`. Callers that borrow Scene views still
link RuntimeSceneCore. RuntimeScene continues to expose the service and its
existing headers to persistence compositions. Implementers that only need
`IStagedRestoreAggregatePublication` can include
`Horo/Runtime/Save/RestoreAggregatePublication.h` from SaveApi. The transaction
header also exposes this contract to existing Save callers.

Save catalog values and slot metadata are staged by `HoroEngine::SaveCatalog`.
Published operation and archive identities are staged by SaveApi. Callers
using archive metadata or active operation APIs include `SaveArchiveMetadata.h`
or `SaveOperation.h` at the point of use. Presentation callers link
`HoroEngine::SaveManagerProjection`. SaveInteraction exposes the same projection
to command callers. The generated owner checks compile the staged headers for
the Scene service, SaveApi, catalog, and projection.

## Physics Authored Scene Model Boundary

`[PHY-006.2]` introduces `HoroEngine::PhysicsModel` as the owner of the inert,
backend-neutral `PhysicsErrors.h`, `PhysicsFilterIdentity.h`, and
`PhysicsSceneComponents.h` public contracts. `HoroEngine::RuntimeScene` may carry
these authored values and the editor-neutral scene persistence service may round-trip
them, but neither layer links the solver-bearing `HoroEngine::Physics` target or
performs activation. Existing Physics consumers continue to receive the identities
through `HoroEngine::Physics`; direct consumers of authoring-only values should
migrate to `HoroEngine::PhysicsModel`. Generated standalone public-header consumers
cover the new owner as well as the unchanged RuntimeScene and Physics boundaries.

`HoroEngine::SceneIdentity` owns the stable runtime scene identities and the
authored document's `Horo/Scene/SceneObjectId.h`. Physics can name authored body
endpoints through the runtime identity header. Selection and immersive authoring
can include only the document identity header. Existing consumers of
`SceneSourceModel.h` still receive the same `SceneSource::SceneObjectId` definition.
Both headers are compiled independently by `HoroSceneIdentityPublicHeaderConsumer`.

## Runtime Save Participant Ordering Boundary

`[SAV-001.8]` extends the existing `SaveParticipantRegistry.h` contract without
changing target ownership. Dependency edges now carry required/optional policy and
an exact capture, restore or combined phase. Registry snapshots retain their
identity-sorted canonical binding view and additionally publish stable topological
capture and restore plans. Equivalent participant sets therefore produce the same
orders regardless of registration timing, addresses or unordered-container order.
Non-overlapping capture and restore edges to one provider remain distinct, while
overlapping declarations are invalid. Registry allocation failures are typed and do
not advance the published generation without the corresponding membership change.

Existing `SaveParticipantId` dependency initializers retain their required-both
meaning; callers that intended optional or phase-specific behavior must migrate to
an explicit `SaveParticipantDependency` value. The generated Runtime public-header
consumer continues to cover the extended Foundation-only surface.

## RND-010.2 Renderer Memory Boundary

`HoroEngine::RenderApi` owns `Horo/Runtime/Render/RenderMemoryTypes.h`; concrete
backends exchange only its native-free cost plans and admitted placements.
`HoroEngine::RenderFrontend` owns `RenderMemoryBudget.h` and
`RenderMemoryBudgetErrors.h`, which add ledger policy and accounting over those
values. Native heap types, handles and allocation-policy libraries remain private
to concrete backends. Generated standalone consumers verify both ownership layers
without a RenderApi-to-RenderFrontend reverse dependency.

This is a new explicit frontend ledger, so existing callers require no compatibility
shim. Resource realization paths migrate by obtaining a complete backend cost plan,
reserving the owning host/editor/world/service scope before native allocation, and
committing or cancelling that exact attempt. They must not retain a parallel byte
counter or treat payload, padding, reusable slack and whole backing capacity as
additive totals. Pool compatibility IDs are opaque process-local classifications,
not serialized native memory-type values.
Backend implementations migrate `CreateBuffer` and `CreateTexture` to require the
matching admitted `RenderMemoryPlacement`; the frontend supplies that placement only
after the corresponding cost query and reservation succeed. Existing host calls may
retain the finite default memory configuration, while product composition should
provide its explicit envelope and default scope. Editor viewport and GUI textures use
separate explicit scopes in the shared frontend ledger.

## PCG-1.6 Async Operation Migration Notes

`HoroEngine::PCG` owns the additive public `Horo/PCG/PCGAsyncOperation.h`
contract. No existing PCG caller changes signature. A future host evaluator or
asset cook/load producer must register an exact scene/cell/graph fence, submit
owned immutable work through the injected Foundation `JobSystem`, and advance
the result on its owner lane. Existing graph revision alone is insufficient:
capture the exact canonical source digest and current runtime, input and
authority generations. A producer may publish only an immutable PCG candidate;
Scene and other target commits remain separate transactions. Teardown callers
invalidate the appropriate graph, cell, scene or host scope and retain dependent
owners until the nonblocking completion sweep and scope drain checks confirm
worker, child and completion drain. Closed scopes are retired after their
terminal records are released. The generated standalone PCG public-header
consumer covers the new header through
its sole owning target.

## NET-006.2 Relevance provider boundary

`HoroEngine::NetworkRuntime` owns `Horo/Network/ReplicationInterest.h`.
Existing consumers require no changes. The authority scheduler borrows fixed-tick
projections and supplies per-connection visit and candidate limits. Consumers
must use only the completed span, then apply permission and budget policy before
routing. The mode header consumer and runtime tests cover this opt-in contract.

## NET-005.6 Remote presentation boundary

`HoroEngine::NetworkRuntime` owns `Horo/Network/RemotePresentationBuffer.h`.
Hosts can opt in with committed replica poses and alignment snapshots. Recreate
the buffer on scope or epoch replacement. No caller migration or writes to Scene
or simulation are required. The mode header consumer and runtime tests cover
this presentation-only API.

## NET-005.3 Input history boundary

`HoroEngine::NetworkInputHistory` owns `Horo/Network/NetworkInputHistory.h`
and depends on NetworkApi and Input. Hosts opt in explicitly to exchange
canonical gameplay input frames. Existing NetworkRuntime callers acquire no
new Input dependency. The input history tests and standalone header consumer
verify this boundary.

## NET-005.4 Canonical world checkpoint boundary

The optional native target `HoroEngine::NetworkPhysicsPrediction` owns
`Horo/Network/NetworkPhysicsPrediction.h`. It depends on NetworkInputHistory
and Physics. NetworkRuntime, NetworkApi and existing hosts keep their dependency
sets. The standalone public header consumer and real-world prediction tests
cover this [opt-in adapter](../runtime/network-input-history.md#canonical-prediction-checkpoints).

## NET-006.3 Spatial interest boundary

`HoroEngine::NetworkRuntime` owns `Horo/Network/SpatialInterest.h`.
Hosts supply immutable global coordinates at a committed cut. The opt-in provider
has no renderer dependencies. The mode header consumer and runtime tests cover it.

## NET-010.4 Network trace boundary

`HoroEngine::NetworkApi` owns `Horo/Network/NetworkTrace.h`. Its optional
I/O integration uses only Foundation timing and operation identities.
Rebuild consumers of the service limits and callback interface together.
Tracing is disabled by default. The API tests and standalone header
consumer exercise this boundary.

## NET-010.5 Network capture boundary

`HoroEngine::NetworkApi` owns `Horo/Network/NetworkDiagnosticCapture.h`.
The encoder consumes the existing debugger snapshot and caller storage.
No persistence or platform dependency is required. Existing consumers
need no changes. The API tests and standalone header consumer cover it.

## NET-005.8 Prediction diagnostics boundary

`HoroEngine::NetworkInputHistory` owns `Horo/Network/NetworkPredictionDiagnostics.h`.
Input-aware producers opt in to submit bounded diagnostic evidence. The neutral
debugger retains no Input dependency. Existing hosts can omit prediction capture.
The debugger tests and standalone consumers verify both sides.

`HoroEngine::NetworkApi` owns `Horo/Network/NetworkInputLimits.h` so diagnostic
observers can validate receipt spans without linking the input ledger.
`NetworkInputHistory.h` still includes these declarations. Existing callers
keep the same names, bounds and layouts. Consumers of the limits alone can
include the new header directly.

## NET-006.5 World work reservation

`HoroEngine::NetworkRuntime` owns `Horo/Network/ReplicationWorldBudget.h`.
The scheduler forward declares the share. Hosts using the world allocation
include the new header and call `ScheduleReserved`. The mode header consumer
and runtime tests verify the boundary. Rebuild consumers of the scheduler
and decision value types after changing their layouts.

## NET-006.5 Scheduler boundary

`HoroEngine::NetworkRuntime` owns `Horo/Network/ReplicationScheduler.h`.
Hosts opt in per connection after validating the project profile and reserving
work. No existing transport budget changes. The mode header consumer and
runtime tests cover scheduling and malformed inputs.

## NET-006.4 Visibility policy boundary

`HoroEngine::NetworkRuntime` owns `Horo/Network/InterestPolicy.h`.
A successful candidate set now identifies its source cut. Consumers opt in to
filtering with matching immutable role and group evidence. The mode header
consumer and runtime tests cover this additive API.

## NET-006.6 Dormancy boundary

`HoroEngine::NetworkRuntime` owns `Horo/Network/ReplicationDormancy.h`.
Hosts opt in for each exact recipient and object occurrence. Only a successful
queue handoff retires pending work. The mode header consumer and runtime tests
cover the added surface.

## NET-005.7 Local correction presentation

`HoroEngine::NetworkRuntime` owns `Horo/Network/LocalCorrectionPresentation.h`.
Hosts opt in after publishing a complete autonomous correction. Only extraction
receives the returned pose. Recreate on role, Scene or admission change. The
mode header consumer and runtime tests cover this additive presentation API.

## NET-006.8 Optional streaming interest boundary

`HoroEngine::NetworkStreamingInterest` owns `Horo/Network/StreamingInterest.h`.
Hosts with streamed regions link this adapter for visibility and mapping retirement.
NetworkRuntime and WorldStreaming retain their independent dependency boundaries.
Existing non-streaming hosts require no changes. The generated consumer and
streaming interest tests exercise the opt-in adapter.

## NET-008.9 Replication inspection boundary

`HoroEngine::NetworkRuntime` owns `Horo/Network/ReplicationInspection.h`.
Hosts opt in by projecting a page of recipient-authorized objects from the current
read lease at publication. The Net pane sees only fixed-size identity metadata.
Existing replication callers need no changes. Rebuild consumers of the debugger
snapshot and application controls. The mode consumer covers the runtime include.

## NET-005.2 Fixed-Tick Alignment Boundary

`HoroEngine::NetworkRuntime` solely owns the additive public
`Horo/Network/NetworkTickAlignment.h` contract. It consumes NetworkApi connection
and session generations and returns value snapshots; it does not move the host
fixed-step clock, simulation input, canonical state or restore authority into
NetworkRuntime. Existing callers require no signature migration. Hosts that opt
in must supply owner-stamped fixed-tick samples, advance only after committed
local fixed ticks, and treat stale quality as evidence rather than permission to
run extra simulation steps. The generated standalone NetworkRuntime public-header
consumer and `HoroNetworkRuntimeTests` cover the new boundary.

## NET-007.2 Host Mode Composition Boundary

`HoroEngine::NetworkRuntime` solely owns the additive public
`Horo/Network/NetworkModeComposition.h` contract. It consumes the existing
NetworkApi target assessment, PeerSessionLifecycle admission, and RuntimeScene
identities and Runtime fixed-phase contexts through explicit public dependencies;
it publishes no native transport, GUI, renderer or Physics
type. Existing callers require no signature migration. Application roots supply
exact concrete participant factories and retain their code and resources through
composition shutdown. `HoroNetworkModePublicHeaderConsumer`, the runtime mode
tests, and the concrete headless host integration consumer cover this boundary.

## AUD-002.7 Runtime Stream Decoder Header Boundary

`HoroEngine::AudioApi` solely owns the additive public
`Horo/Audio/AudioStreamDecoder.h` and `AudioStreamDecoderErrors.h` contracts.
Existing import-decoder callers have no signature migration: runtime workers opt
into the separate session and supply caller-owned output/scratch and an owned
provider context. No codec-specific or native backend type crosses the public
boundary. The generated `HoroAudioApiPublicHeaderConsumer` and focused
`HoroAudioApiTests` cover the new headers and lifecycle contract.

## Cooked Runtime Prefab Template (PFB-004.1)

`HoroEngine::Prefab` solely owns `Horo/Prefab/CookedPrefab.h`. The immutable
`CookedPrefab` value, portable codec and dense entity/member/reference/dependency
tables require only existing Foundation, Assets and GameplayApi dependencies.
They do not depend on PrefabAuthoring, Application, source resolution, filesystem
paths, native backends or scene mutation. The generated standalone
`HoroPrefabPublicHeaderConsumer` and dedicated `HoroCookedPrefabTests` consume
this contract through its owning target. This is an additive runtime contract;
existing authoring callers require no migration. Future provider and spawn
implementations consume this value rather than extending `PrefabDocument` into
a runtime source authority.

## AUD-004.8 Parameter Automation Boundary

`HoroEngine::AudioCommands` solely owns the additive
`Horo/Audio/AudioParameterAutomation.h` fixed-state contract. Its generated
standalone public-header consumer compiles through staged AudioCommands headers.
Existing voice snapshots keep their signatures. Opting-in hosts prepare and seal
exact scene/runtime/graph bindings off-callback, dispatch the new automation and
cancel FIFO payloads, and apply sampled values to already prepared physical
targets. No editor, native backend, mixer implementation or registry type enters
the header. Hosts must add handling for the two new public command alternatives;
unhandled payloads must receive explicit rejection/reconciliation, never silent
discard. Reset/replacement closes and detaches the old engine before reclamation.

### Audio scoped concurrency model (AUD-003.4)

`Horo/Audio/AudioConcurrencyGroup.h` is an additive `HoroAudioApi` contract.
Its identities, group descriptors and eligibility projections remain backend
neutral and use existing Audio voice snapshots. Existing sound defaults and
voice registry callers require no migration. Admission callers explicitly build
scoped projections and evaluate group constraints before reserving voices; no
implicit group registry or source-policy override is introduced. The ownership
registry stages this header and the generated `HoroAudioApi` public-header
consumer compiles it using only declared Foundation/Assets dependencies.

CLI-001.4 adds `CliOutputPresenter.h` to `HoroCliHost` ownership and deliberately
adds the lower-level `HoroHostErrors` public dependency for its typed translator.
`DiagnosticBundleErrorDomain()` remains in the existing Foundation-owned
`DiagnosticBundle.h`; no header promotion or broad private include path is used.
Consumers rebuild for additive CLI output metadata and partial-result fields.
The generated CLI/Foundation header consumers and
`HoroCliOutputPublicHeaderConsumer` verify staged visibility and explicit registry
construction without ambient registration or application activation.

CLI result presentation consumes inert diagnostic-bundle error metadata defined in
`HoroFoundation`'s private `DiagnosticBundleErrors.cpp`; descriptor addresses refer
to the original Foundation-owned error identities. Registration remains explicit
at the application root. Generated command help is a target-private presentation
translation unit in `HoroCliHost`, sharing the admitted registry metadata.

## Cell attachment manifest adapters

`CellAttachmentManifest.h` is owned by `HoroWorldStreaming` and uses its existing
Assets dependency for stable cooked references. `SceneCellAttachments.h` belongs to
`HoroSceneCellPayload` and joins those values to the existing Scene aggregate contract.
`PhysicsCellAttachments.h` is owned by `HoroPhysicsSceneIntegration`, whose explicit
public dependency now includes SceneCellPayload. This adapter dependency does not
expose Physics-private/native types or add streaming dependencies to Physics kernels.
Consumer coverage includes the SceneCellPayload and PhysicsSceneIntegration staged
header surfaces. Migration is recorded in the cell attachment manifest guide.

## TRF-002.6 Migration Notes

`TerrainStreaming/TerrainResidencyCache.h` belongs exclusively to the new
`HoroTerrainStreaming` (`HoroEngine::TerrainStreaming`) integration target.
It joins Terrain identity contracts with the canonical World Streaming feature
reservation authority. TerrainApi and TerrainRuntime retain their existing
header dependencies; hosts opt into the integration target explicitly.

There are no existing cache callers or serialized formats to migrate. Hosts issue
a unique `TerrainResidencyOwnerId`, compose one address-stable WST authority, and
reserve the candidate peak before allocating validated neutral CPU payloads.
`Insert` transfers payload ownership only on success; `Acquire` takes an exact
revision and explicit reuse peak portion. Every cell, worker, snapshot, replacement
and consumer reader retains a bounded local lease until dependent work retires.
Readers for the same exact WST cell consumer share one authority lease until the
last local reader retires; their distinct local tokens prevent duplicate release.
A repeated local reader uses zero reuse peak rather than consuming a peak twice. Metadata
storage is preallocated at creation and belongs to host composition overhead;
physical payload capacity is covered by the exact CPU charge. Other resource axes
and durable foliage state remain with their own owners.

Pressure handling calls bounded `EvictTo` with a WST-selected CPU target. The local
LRU never changes cell demand or global priority. A pinned or work-limited result
reports `targetReached == false`; the host routes remaining pressure to WST.
Shutdown closes admission, preserves all readers and charges, then drains releases
and eviction before destroying the cache or authority. Cancellation does not revoke
accepted readers; exact old/new payload revisions coexist only within reserved
peaks and retire independently. The public-header consumer verifies the target's
staged dependency surface without broad source/include paths.

## AUD-009.1 additive preview contracts

`Horo/Audio/AudioFrontend.h` belongs exclusively to `HoroAudioFrontend`, with
AudioCommands public and VoiceRender/output protocol private dependencies.
`Horo/Editor/AudioEditorDocument.h` belongs to EditorServices, whose deliberate
AudioFrontend public dependency supplies the typed preview capability.

`HoroAudioFrontendComposition` is a non-installed host-only interface with a
narrow include root under `src/audio/frontend/include`. Application roots and
tests consume detached resource/output composition; editor features never expose
or select backends. Existing APIs and persistent formats are unchanged. Rebuild
consumers for these additive headers. Generated staged consumers and explicit
contract translation units verify visibility; preview tests verify playback and
retirement. No broad source/include path is introduced.

## NET-008.3 Play Topology Profile Boundary

`HoroPlayTopologyApplication` solely owns the additive public
`Horo/Application/PlayTopology.h` contract and declares only Foundation and
NetworkApi public dependencies. JSON stays private; runtime backend factories,
editor/native types and process runners do not enter this header. Store filesystem
paths remain private host composition inputs. The codec and store helper header
is target-private. Existing callers require no signature migration; preview launch
hosts opt into complete capability preflight and revision/generation revalidation
as described in Networking Architecture. The generated staged header consumer and
`HoroPlayTopologyPublicHeaderConsumer` verify this additive target boundary.

## NET-008.4 Multiplayer preview process ownership

`HoroEngine::PlayTopologyApplication` owns `Horo/Application/PlayPreviewSession.h`.
The process runner is forward declared. Only host composition selects the
runner, compatible targets and an independent admission channel. Existing
profile users require no new execution capability. The generated consumer
and `HoroPlayTopologyPublicHeaderConsumer` cover the new contract.

## NET-008.5 Preview workspace ownership

`HoroEngine::PlayTopologyApplication` owns `Horo/Application/PlayPreviewWorkspace.h`.
The native publication implementation stays private to this target. Existing
topology callers need no source changes. Hosts opt in by supplying a private
machine-wide scratch root, a current plan and a fresh run identity. Release
requires terminal evidence for every child. Retained diagnostics identify
abandoned runs. `HoroPlayTopologyPublicHeaderConsumer` covers the new header.

## PKG-001.9 Package Activation Composition

`HoroPackageLifecycle` alone owns `Horo/Packages/PackageLifecycle.h` and
`PackageLifecycleErrors.h`. It explicitly composes PackageSecurity, Extensions,
Assets and Foundation. The generated `HoroPackageLifecyclePublicHeaderConsumer`
compiles both headers with only declared dependencies. Internal candidate and
native composition implementation remain target-private under `src/packages/lifecycle`.
PackageSecurity additionally exposes the sealed install lease in its existing
PackageInstall header; Packages owns the bounded archive-file accessor in its
existing PackageArchive header. Frozen install-pointer migration and explicit
host wiring are recorded in [Package Lifecycle](../packages/package-lifecycle.md).

The additive `ExtensionManager::FailedActivationRetirements()` contract remains
owned by `HoroExtensions`. Composition callers migrate their resource cleanup
checks to include rejected activation owners as well as successful load owners;
`HoroExtensionsPublicHeaderConsumer` verifies the existing owning boundary.

## NET-009.5 Network wire compatibility

`HoroEngine::NetworkApi` owns the additive `Horo/Network/NetworkSchemaManifest.h`.
The immutable descriptor pins and typed target policy are existing API contracts.
Canonical JSON, serializer validation and transport matching remain private.
`HoroNetworkApiPublicHeaderConsumer` checks the staged header inventory.
Only the fingerprint helper has an explicit forwarding header for focused tests.

`HoroEngine::NetworkSchemaRelease` owns the opt-in application adapter
`Horo/Application/NetworkSchemaRelease.h` and the dedicated package assembler
`Horo/Application/NetworkServerRelease.h`. It links NetworkApi and
ReleaseVerification. Neither dependency imports the other. The staged
`HoroNetworkSchemaReleasePublicHeaderConsumer` covers the new contract.
The additive NET-009.11 pair check in `NetworkSchemaRelease.h` shares this
boundary. Its progress and terminal reports carry no filesystem paths.
The release host retains the borrowed manifests and verification receipts.

## NET-006.5 Full update scheduling

NetworkRuntime retains ownership of `NetworkInitialStateStream.h`,
`ReplicationScheduler.h` and `ReplicationStateCodec.h`. The binding supplies a
borrowed request with a connection-local window. The additive virtual callback
defaults to the original capture method. Native hosts must recompile against
the changed interface. The generated NetworkRuntime header consumer and
headless product integration tests cover these contracts.

## NET-009.7 Transport adapter packages

`HoroEngine::NetworkTransportPackage` owns the host-only application header
`Horo/Application/NetworkTransportPackage.h` and explicitly links PackageLifecycle
and NetworkTransportPolicy. NetworkApi, gameplay and packet interfaces acquire
no package dependency. The staged NetworkTransportPackage and NetworkTransportPolicy
consumers cover the public boundaries. Recompile composition owners for the
private activation guard in `TransportBackendComposition`.

## NET-007.3 Player roster

`HoroEngine::NetworkRuntime` owns `Horo/Network/NetworkPlayerRoster.h`.
Hosts supply admission policy and activated peer lifetimes. The generated
NetworkRuntime public header consumer covers this additive API.

## NET-007.6 Authoritative game lifecycle

`HoroEngine::NetworkRuntime` owns `Horo/Network/NetworkGameSession.h` and
its generated standalone header check. This opt-in owner composes the player
roster and replication leases without introducing a transport dependency.

`HoroEngine::NetworkHistoricalQuery` owns `Horo/Network/ServerHistoricalQuery.h`.
Only opt-in consumers link the bridge between NetworkInputHistory and
NetworkRuntime. The standalone public header consumer builds with the
replication capture tests. Neither owner depends back on the bridge.

`HoroEngine::NetworkRuntime` owns `Horo/Network/NetworkPlayerHandoff.h`.
Its standalone header consumer checks the opt-in handoff without introducing
a dependency on a scene loader or a platform service.

`HoroEngine::NetworkApi` owns `Horo/Network/NetworkServiceDiscovery.h`.
Its standalone consumer and the network-only build exercise the value
contract without linking any platform SDK or discovery provider.
