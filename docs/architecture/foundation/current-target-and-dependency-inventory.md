# Current Target And Dependency Inventory

## Purpose

This document records the production CMake target graph that exists today and
compares it with the target architecture in
[System Design](./system-design.md),
[Desired Project Trees](../desired-project-tree.md), and
[Build System](../delivery/build-system.md). It is an evidence snapshot for
planning migration work; it does not authorize the current divergences as new
architecture.

Snapshot:

- repository commit: `763066ddb35188648bed48911214600e5dfa3341`
- inventory date: 2026-08-25
- authoritative declarations inspected: root, `src/`, and `apps/`
  `CMakeLists.txt` files
- generated graphs inspected: macOS headless and combined OpenGL/Metal editor
  configurations with tests and examples disabled
- excluded from the production inventory: test, example, generated utility,
  and third-party targets

## Status Terms

| Status | Meaning |
|---|---|
| Implemented | The documented target exists with production sources and its stated primary responsibility. |
| Partial | Some responsibility exists, but the documented boundary is incomplete, combined with another target, or named differently. |
| Planned | A placeholder path or architecture contract exists, but there is no production target. |
| Absent | No production target or implementation path was found. |
| Transitional | A real target exists but is not part of the documented target set or has a known temporary boundary. |

## Current Production Targets

The current combined macOS editor composition contains 31 first-party library
targets and two executable targets. `HoroEngine::*` names below are CMake aliases;
the unqualified names are the real targets that CMake modifies and builds.

Dependency entries contain first-party direct link edges only. `Public surface`
describes semantic ownership inferred from sources and headers; the current CMake
include directories do not enforce those ownership boundaries, as documented in
[Public Header Inventory And Boundary](#public-header-inventory-and-boundary).

### Foundation, Platform, Application, And Runtime

Platform Services authoring follow-up (2026-11-11):
The terminal `horo-engine` target also privately consumes Foundation-only
HoroProjectMutationGuard for its registered cook command, retaining the shared
project lease from source admission through tracked paired publication.
The terminal `horo-engine` target privately consumes HoroPlatformServicesAuthoring
for its registered read-only `platform-services validate` adapter. It explicitly
selects the HeadlessServer policy and uses the same bounded project-source capture
and revision fences as editor open; no native provider activation is added.
`HoroPlatformServicesAuthoring` (`HoroEngine::PlatformServicesAuthoring`) owns
`Application/PlatformServicesAuthoring.h` and bounded project ledger/policy codecs.
Its direct public dependencies are PlatformServices, Application and Assets; JSON is a
private dependency. Application retains the canonical root parser and captures
optional module source values without depending on PlatformServices. The lower
PlatformServices target owns its canonical ledger encoder/fingerprint and its
inert Foundation settings contribution; it gains no Application dependency.
Both targets have generated public-header consumers. Host Settings and migration
adoption remain tracked in the
[PLS-003 qualification ledger](../../guides/platform-services-authoring-qualification.md).

Shader reload follow-up (2026-11-01): `HoroShaderHotReload`
(`HoroEngine::ShaderHotReload`) owns `Application/ShaderHotReloadService.h` and
the bounded job/mailbox/publication implementation. Its sole direct dependency
is ShaderBuild, which publicly supplies Foundation and RenderApi. RenderApi owns
the additive `Runtime/Render/ShaderHotReloadTarget.h` consumer contract; it does
not acquire an Application dependency. The generated public-header consumers
and the reload-specific consumer compile these boundaries independently.

The non-installed `HoroShaderHotReloadHostInternal` composes immutable source
capture, explicit developer configuration and commands above ShaderHotReload
and Assets; its private recipe dependencies do not select a renderer.
`HoroEditorViewportShaderRecipeInternal` exports only the narrow editor shader
directory and depends on RenderApi. OpenGL candidate validation crosses exactly
`OpenGLProgramValidation.h` through the non-installed
`HoroRenderOpenGLProgramValidationInternal` interface, which links its existing
OpenGL owner. Native functions and handles remain outside the installed API.
Existing applications retain disabled reload until they opt into the trusted
composition described in [the migration guide](../../guides/shader-hot-reload.md).
No existing public value or gameplay SDK 25 boundary changes.

`HoroProjectAssetRegistrySource` (`HoroEngine::ProjectAssetRegistrySource`) owns
`Application/ProjectAssetRegistrySource.h` and the inert retained-root inventory
adapter. Its public dependencies are Assets and ProjectReadFilesApi. EditorServices
privately delegates to this owner while continuing to compose the native read
capability. Assets and EditorModel acquire no native backend dependency. The
ownership registry generates a public consumer for the new header. Existing
editor factory callers and persisted source formats remain unchanged.

Publication lease linkage follow-up (2026-10-16): `HoroFoundation` owns the
existing `ExclusiveFileLock` value-wrapper symbols. Foundation and Platform
privately share exactly `PublicationLockState.h` through the non-installed
`HoroPublicationLockInternal` interface; the interface has no link dependencies.
Platform retains native acquisition, canonical path authority and destruction.
Assets still depends only on Foundation. The additional Foundation-only
`HoroPublicationLockFoundationConsumer` links and exercises the empty and moved
lease states without Platform. Public header ownership and value layout are
unchanged; native hosts relink both updated archives.

Audio API follow-up (2026-09-04): `HoroAudioApi` (`HoroEngine::AudioApi`) is an
always-available headless target with public Foundation and Assets dependencies.
It owns `Audio/AudioIdentity.h`, `Audio/AudioErrors.h` and the additive
`Audio/AudioResamplerPlan.h`. Resampler preparation is control-thread validation;
it does not activate a device or implement a mixer. Header ownership is registered
in `HoroPublicHeaderOwnership.cmake` and exercised by
`HoroAudioApiPublicHeaderConsumer`. Existing consumers need no migration.

The subsequent `HoroAudioDsp` (`HoroEngine::AudioDsp`) target owns private
resampler coefficient preparation and scalar evaluation under
`src/audio/resampling/`. Its only direct first-party dependency is AudioApi.
Its public `Audio/AudioResampler.h` owns single-thread streaming processing;
coefficient and native SIMD internals stay private. Tests receive the exact private directory,
and no repository-wide include root is exported. The additive public boundary is
covered by `HoroAudioDspPublicHeaderConsumer`; existing AudioApi consumers need no
migration or DSP dependency. This is a DSP primitive, not an audio runtime or
device backend.

The additive
`Audio/CoreAudioDSPNode.h` is owned by that same DSP target and its standalone
consumer. Existing callers require no migration; new built-in node consumers link
`HoroEngine::AudioDsp` and retain admitted host state through node use.

| Real target (alias) | Availability | Owner and public/private boundary | Direct first-party dependencies |
|---|---|---|---|
| `HoroFoundation` (`HoroEngine::Foundation`) | Always | Owns Foundation primitives, canonical cross-subsystem asset cook-target identity, immutable host-published error-code registry snapshots, diagnostics, logging, telemetry facade, jobs, configuration, paths, hashing, strings, and shared `Math/**` contracts. Implementation is under `src/foundation/`. | None |
| `HoroCliHost` (`HoroEngine::CliHost`) | Always | Owns inert CLI descriptors, bounded host-policy validation, immutable command registration, deterministic discovery/help, and the bounded typed pre-dispatch parser under `Cli/**`. Parsing consumes only explicit argv, resolved configuration snapshots, path-normalizer seams, and selected stdin. Typed capability-scoped dispatch and invocation-owned human/JSON/JSONL presentation consume the same canonical host error translation. | Foundation, HostErrors (public), nlohmann_json (private) |
| `HoroPlatformErrors` (`HoroEngine::PlatformErrors`) | Always | Owns the shared platform error descriptors. | Foundation (public) |
| `HoroPlatformFileStorage` (`HoroEngine::PlatformFileStorage`) | Always | Owns native publication files, durable reads and writes, and publication and product locks. | Foundation (public); rooted native storage and project owners (private) |
| `HoroPlatformProcessContract` (`HoroEngine::PlatformProcessContract`) | Always | Owns process request and result types and the injected runner interface. Contract-only callers include `ExternalProcessContract.h`. | Foundation (interface) |
| `HoroPlatformProcess` (`HoroEngine::PlatformProcess`) | Always | Owns native Windows/POSIX runners. Existing `ExternalProcess.h` callers retain their types and link. Forwarding a maintenance lease uses the native storage owner. | PlatformProcessContract, PlatformErrors (public); PlatformFileStorage (private) |
| `HoroPlatformDynamicLibrary` (`HoroEngine::PlatformDynamicLibrary`) | Always | Owns the native dynamic-library loader and `DynamicLibrary.h`. | Foundation (public); PlatformErrors (private) |
| `HoroPlatform` (`HoroEngine::Platform`) | Always | Owns credential integration, secure randomness and Android platform adapters. Its public links retain loader, process, file storage and error contracts. | Foundation, SecurityCore, PlatformErrors, PlatformFileStorage, PlatformProcess, PlatformDynamicLibrary (public) |
| `HoroSecurityEnvelope` (`HoroEngine::SecurityEnvelope`) | Always | Owns only unchanged `SignatureAlgorithm` and `DetachedSignatureEnvelope` data under `Security/ArtifactSignatureEnvelope.h`; no verifier, trust store, I/O or crypto provider. | Foundation (interface) |
| `HoroSecureMemory` (`HoroEngine::SecureMemory`) | Always | Owns zeroizing byte storage and the host-injected entropy interface. | Foundation (public) |
| `HoroAgentPolicy` (`HoroEngine::AgentPolicy`) | Always | Owns agent context and tool authorization policy. | Foundation (public) |
| `HoroSecurityCore` (`HoroEngine::SecurityCore`) | Always | Owns credential services and trust verification with an injected provider. | Foundation, SecurityEnvelope, SecureMemory, AgentPolicy (public) |
| `HoroSecurity` (`HoroEngine::Security`) | Always | Supplies the concrete MbedTLS signature provider and re-exports SecurityCore. | SecurityCore (public), mbedcrypto (private) |
| `HoroPackageResolution` (`HoroEngine::PackageResolution`) | Always | Owns package identities, version resolution and bounded lockfile codecs. | Foundation (public), JSON (private) |
| `HoroPackages` (`HoroEngine::Packages`) | Always | Owns canonical package paths, the typed file inventory, immutable archive verification, and content-addressed cache/quarantine under `Packages/**`. JSON, miniz and Unicode normalization remain private. | Foundation, SecurityEnvelope, PackageResolution (public) |
| `HoroPackageSecurity` (`HoroEngine::PackageSecurity`) | Always | Owns publisher verification and the cancellable package restore orchestration under `Packages/**`; restore composes exact lockfile validation, verified cache/quarantine, optional publisher policy, and atomic graph publication without executing package code. | Foundation, Packages, Security (public) |
| `HoroReleaseVerification` (`HoroEngine::ReleaseVerification`) | Always | Owns manifest and inventory validation, candidate verification, distribution and release version contracts. | Foundation, ProjectVersion (public) |
| `HoroReleaseBuild` (`HoroEngine::ReleaseBuild`) | Always | Owns release execution, packaging, provenance, publication and signing orchestration. | ReleaseVerification (public) |
| `HoroProjectCompatibility` (`HoroEngine::ProjectCompatibility`) | Product graph | Owns compatibility decisions, project source documents and project error descriptors. Generated compatibility data is private. | Foundation, ProjectVersion (public); JSON (private) |
| `HoroNetworkProjectPolicy` (`HoroEngine::NetworkProjectPolicy`) | Product graph, network core and project network settings profiles | Owns network settings, endpoint values, protocol identities, replication declarations and transport capability contracts. | Foundation, NetworkPreviewPreferences (public); JSON (private) |
| `HoroProjectNetworkSettings` (`HoroEngine::ProjectNetworkSettings`) | Product graph and project network settings profile | Resolves optional network policy from the project source document. | ProjectCompatibility, NetworkProjectPolicy (public) |
| `HoroProjectAiSettings` (`HoroEngine::ProjectAiSettings`) | Product graph | Resolves gameplay AI policy from the project source document. | ProjectCompatibility, AssetIdentity, AI (public); JSON (private) |
| `HoroProjectSettings` (`HoroEngine::ProjectSettings`) | Product graph | Compatibility interface for consumers of multiple project policies. | ProjectNetworkSettings, ProjectAiSettings, NavigationProjectSettings (interface) |
| `HoroProjectMigrationCore` (`HoroEngine::ProjectMigrationCore`) | Product graph | Owns the migration registry, planning and execution with host-supplied entropy. | Foundation, ProjectCompatibility (public); SecureMemory, SecurityCore (private) |
| `HoroApplication` (`HoroEngine::Application`) | Product graph | Owns host observability and re-exports existing application targets. | Foundation, ProjectMigrationCore, ReleaseBuild (public) |
| `HoroProjectMigrations` (`HoroEngine::ProjectMigrations`) | Product graph | Owns generated concrete migration catalog composition and project migration transactions. | ProjectMigrationCore, ProjectMutationGuard (public), AssetCatalog (private) |
| `HoroSceneIdentity` (`HoroEngine::SceneIdentity`) | Always | Inert interface owning only `Runtime/Scene/SceneIdentity.h`, including persistent scene/object identities and the exact Scene-issued `SceneRuntimeId`. No service, runtime implementation, registration or backend dependency. | None |
| `HoroRuntimeFrame` (`HoroEngine::RuntimeFrame`) | Always | Owns frame scheduling, dispatch evidence, lifecycle, and runtime host contracts. | Foundation (public) |
| `HoroRuntime` (`HoroEngine::Runtime`) | Full engine | Implements Save operations, restore, storage and archive handling. | Foundation, SceneIdentity, SaveApi, RuntimeFrame, SaveCanonicalData, SaveCatalog (public). miniz and codecs (private). |
| `HoroSaveCatalog` (`HoroEngine::SaveCatalog`) | Full engine and Save projection profile | Validates namespaces, bounded slot metadata, and immutable index entries. | SaveApi (public) |
| `HoroSaveManagerProjection` (`HoroEngine::SaveManagerProjection`) | Full engine and Save projection profile | Prepares immutable presentation for Save catalog and published operation snapshots. | SaveCatalog (public) |
| `HoroSaveAutomation` (`HoroEngine::SaveAutomation`) | Always | Owns autosave scheduling and event-driven admission at runtime safe points. | Runtime (public) |
| `HoroSaveInteraction` (`HoroEngine::SaveInteraction`) | Always | Owns the save-manager projection and explicit user save and load command admission. | Runtime (public) |
| `HoroSaveTestCompositions` (`HoroEngine::SaveTestCompositions`) | Always | Provides null and deterministic in-memory save compositions. | Runtime (public) |
| `HoroRuntimeUiCore` (`HoroEngine::RuntimeUiCore`) | Product graph and isolated Runtime UI profiles | Owns authored and cooked documents, retained trees, styles, incremental measure and arrange, paint extraction, and transactional UI scene reconciliation. | Foundation, AssetRuntime, SceneIdentity, CaptionTransport, UiSceneContracts, UiAccessibilityTypes, UiPaintResources (public) |
| `HoroRuntimeUi` (`HoroEngine::RuntimeUi`) | Product graph | Owns Unicode analysis, shaping, and text layout. Preserves the existing entry point for consumers that need Core, glyph resources, and text together. | RuntimeUiCore, UiGlyphResources (public), utf8proc, HarfBuzz, Unicode (private) |
| `HoroAssetRuntime` (`HoroEngine::AssetRuntime`) | Always | Owns byte providers, payload caching, chunk planning, and the archive format. | Foundation, AssetCatalog (public) |
| `HoroAssetCookCache` (`HoroEngine::AssetCookCache`) | Always | Owns deterministic cook keys and the cache view over host storage. | AssetCatalog (public) |
| `HoroAssetImporterCatalog` (`HoroEngine::AssetImporterCatalog`) | Always | Owns importer registration, validation, and immutable snapshots. | AssetCatalog, AssetPreviewContract (public) |
| `HoroAssetCore` (`HoroEngine::AssetCore`) | Always | Owns cook execution, cook generation storage, and archiving directly from verified cook generations. | AssetRuntime, AssetSourcePublication, AssetCookCache (public) |
| `HoroAssetImportMetadata` (`HoroEngine::AssetImportMetadata`) | Product graph | Owns import provenance, metadata codecs, and source-byte helpers. | AssetImporterCatalog (public) |
| `HoroAssetPreviewService` (`HoroEngine::AssetPreviewService`) | Product graph | Owns asynchronous preview scheduling and cache lifetime for supplied providers. | AssetPreviewContract, Foundation (public), AssetCatalog (private) |
| `HoroAssetImportOperations` (`HoroEngine::AssetImportOperations`) | Product graph | Owns initial import and reimport with a supplied importer catalog. | AssetImportMetadata (public), AssetSourcePublication (private) |
| `HoroBuiltinMeshImporters` (`HoroEngine::BuiltinMeshImporters`) | Product graph | Owns built-in OBJ and FBX providers plus pre-fractured FBX source parsing. | AssetImporterCatalog (public), AssetRuntime and ufbx (private) |
| `HoroAssets` (`HoroEngine::Assets`) | Product graph | Re-exports the existing asset tooling and providers. | AssetCore, AssetImportOperations, AssetPreviewService, BuiltinMeshImporters (interface) |
| `HoroAnimationApi` (`HoroEngine::AnimationApi`) | Always | Owns backend-neutral persistent animation asset identities, generation-safe runtime handles, stable validation errors, inert component contracts, immutable bounded skeleton, skinning, and clip assets, exact bounded clip traversal/sampling, plus preallocated frame pose storage with deterministic hierarchy evaluation and move-only immutable leases under `Animation/**`. Renderer resources, presentation palette publication, graph evaluation, and backend integration remain outside this target. | Foundation, Assets (public) |
| `HoroAnimationClipProgramInternal` | Always | Non-installed AnimationApi-owned direct-clip execution-plan bridge; exact Clip lineage and no synthetic Graph asset ID. Uses the existing validator, dependency binder and runtime executor. | AnimationApi (interface) |
| `HoroAnimationHostIdentityInternal` | Always | Non-installed application helper issuing non-reusable animation-runtime owner identities from an explicit root-assigned range; copied factory pins share one owner-thread nonwrapping sequence. Actual factory composition remains a separate obligation. | AnimationApi (interface) |
| `HoroAnimationRuntime` (`HoroEngine::AnimationRuntime`) | Always | Owns explicitly prepared graph instances consuming immutable compiled occurrence/access plans, preallocated typed execution, exact fixed-point cursor residuals, transactional tick commit/abort, copied previous/current local pose publication, replacement and shutdown. No scene activation or backend discovery. | AnimationApi (public) |
| `HoroAnimationCookedAssets` (`HoroEngine::AnimationCookedAssets`) | Always | Owns generation-free Skeleton/Clip/Graph binary payloads and exact dependency commitments. No JSON/source parser or cache owner. | AnimationApi, AssetCatalog, Foundation (public); utf8proc (private) |
| `HoroAnimationClipPayloadBindingInternal` | Always | One non-installed Clip field handoff to the existing canonical asset constructor; no generation issuer or second validator. | AnimationCookedAssets (interface) |
| `HoroAnimationCookedFieldsInternal` | Always | One non-installed canonical portable-field header shared with the offline source codec. No directory exposure. | AnimationCookedAssets (interface) |
| `HoroAnimationAssetSourceCodec` (`HoroEngine::AnimationAssetSourceCodec`) | Always | Owns strict offline Skeleton/Clip source transport; runtime consumes binary payloads. | AnimationCookedAssets (public); cooked-field bridge and JSON (private) |
| `HoroAnimationSourceCodecInternal` | Always | Two non-installed canonical source-codec headers for the cold cook owner. | AssetSourceCodec, GraphSourceCodec, cooked-field bridge, JSON (interface) |
| `HoroAnimationAssetCook` (`HoroEngine::AnimationAssetCook`) | Always | Prepares immutable native Animation semantics from the exact Assets capture for existing cook/Prefab phases. No independent cache or publication authority. | AssetSourceCodec, AssetCore (public); AnimationApi, GraphSourceCodec, cooked assets, narrow source/Clip bridges, JSON (private) |
| `HoroAnimationSceneIntegration` (`HoroEngine::AnimationSceneIntegration`) | Always | Owns Scene activation/discovery, structural Animation candidates and exact fixed-attempt evaluation/prepare/publication/abort. Actual application factory composition remains required. | RuntimeScene, AnimationRuntime, Foundation (public); cooked assets and narrow Animation bridges (private) |
| `HoroAnimationEditorModel` (`HoroEngine::AnimationEditorModel`) | Always | Owns isolated editor clip transport, revision-fenced replacement and atomic prepared pose sampling. Source persistence/history and actual preview scene/mesh/camera composition remain with their separate owners; see the [integration guide](../../guides/animation-preview-session.md). | AnimationApi (public) |
| `HoroInputPresentation` (`HoroEngine::InputPresentation`) | Input or widgets | Owns portable binding values and canonical labels in `Runtime/InputPresentation.h`. | C++ standard library |
| `HoroInput` (`HoroEngine::Input`) | Full and Android qualification | Owns collection, routing and profiles in `Runtime/Input.h` and related headers. It exposes the portable presentation contract. | Foundation, InputPresentation (public) |
| `HoroRuntimeUiInput` (`HoroEngine::RuntimeUiInput`) | Always | Owns public `Runtime/Ui/UiNavigationInput.h` canonical navigation/modality/glyph composition plus the target-private focused-text adapter. Borrows the existing Input router, Runtime UI focus graph and action queue; creates no independent UI owner or device assignment. | Input, RuntimeUiCore (public) |
| `HoroAudioMemory` (`HoroEngine::AudioMemory`) | Always | Owns `Audio/AudioMemory.h`, bounded scratch storage and generation-safe fixed pools with explicit deferred reuse. Aligned allocation details remain target-private. | AudioApi (public) |
| `HoroAudioCommands` (`HoroEngine::AudioCommands`) | Always | Owns `Audio/AudioCommands.h`, `Audio/AudioCommandBuffer.h` and `Audio/AudioCommandStaging.h`: typed intents, normalization/coalescing, bounded MPSC/control/SPSC transport and scene/barrier admission. | AudioMemory (public) |
| `HoroAudioMixer` (`HoroEngine::AudioMixer`) | Always | Owns `Audio/MixerGraphCompiler.h`: detached constrained-DAG compiler, fixed pull executor, prepared insert storage, two-generation publication and acknowledged control retirement. Public-header consumer verifies the additive surface. | AudioDsp, AudioCommands (public) |
| `HoroAudioCook` (`HoroEngine::AudioCook`) | Always | Owns `Audio/AudioCookProfile.h` and `Audio/AudioCooker.h`: immutable exact-target quality policy, deterministic PCM payloads, compatibility manifests and an inert AST cooker contribution. It neither caches nor publishes on its own. | AudioImport, AssetCatalog, AssetRuntime (public) |
| `HoroInputSdl` (`HoroEngine::InputSdl`) | Editor GUI only | Owns the SDL input adapter. It has no dedicated public Horo header; its implementation path is nevertheless exported as a public include directory. | Input (public) |

### Gameplay And Extensions

| Real target (alias) | Availability | Owner and public/private boundary | Direct first-party dependencies |
|---|---|---|---|
| `HoroGameplayApi` (`HoroEngine::GameplayApi`) | Always | Owns module, replication, native AI and gameplay execution registration. The module SDK also exposes the gameplay scene contracts. | GameplaySceneContracts, GameplayAuthoringModel, NetworkApi, SaveApi, AI, VisualAccessibility, Foundation (public) |
| `HoroGameplaySceneContracts` (`HoroEngine::GameplaySceneContracts`) | Always | Owns gameplay service registration and persistence contracts used by RuntimeScene. | Foundation, GameplayAuthoringModel, SaveApi (public) |
| `HoroGameplayRuntime` (`HoroEngine::GameplayRuntime`) | Always | Owns `Gameplay/BehaviorRegistry.h` and `Gameplay/BehaviorRuntime.h` and authoritative behavior execution. | GameplayApi, RuntimeScene (public) |
| `HoroGameplayModuleHost` (`HoroEngine::GameplayModuleHost`) | Always | Owns `Gameplay/GameModuleHost.h` and dynamic project-module loading. Native dynamic loading stays private. | GameplayRuntime (public), Platform (private) |
| `HoroGameplayLua` (`HoroEngine::GameplayLua`) | Always | Owns `Gameplay/LuaBehavior.h` and the concrete Lua behavior adapter. Lua and JSON dependencies are private. | GameplayRuntime (public) |
| `HoroGameplayBuild` (`HoroEngine::GameplayBuild`) | Always | Owns `Application/GameplayBuildService.h` and project gameplay build orchestration, including explicit installed source-library inputs. | Foundation (public), PackageSecurity, GameplayModuleHost, Platform and PackageContentStagingInternal (private) |
| `HoroExtensions` (`HoroEngine::Extensions`) | Always | Owns all current `Extensions/**` headers and combines ABI, manifest, inventory, host, marketplace, and external asset-import adapter responsibilities. Third-party transport/archive/parser dependencies are private. | Foundation, Platform, Assets (public) |

### Scene And Rendering

| Real target (alias) | Availability | Owner and public/private boundary | Direct first-party dependencies |
|---|---|---|---|
| `HoroPhysicsModel` (`HoroEngine::PhysicsModel`) | Always | Owns inert backend-neutral Physics authoring identities, errors, and versioned scene component values. It contains no solver, runtime world, backend selection, or activation behavior. | Foundation, Assets, Runtime (public) |
| `HoroRuntimeSceneService` (`HoroEngine::RuntimeSceneService`) | Full engine | Owns activation, publication, retirement, and child instances. | RuntimeSceneCore (public). SaveApi and RuntimeSceneErrorsInternal (private). |
| `HoroRuntimeScene` (`HoroEngine::RuntimeScene`) | Full engine | Owns saved-scene baseline admission and archive content adapters. | RuntimeSceneService and Runtime (public). RuntimeSceneErrorsInternal (private). |
| `HoroSceneCook` and `HoroSceneRuntimeConversion` | Full engine and Scene source profile | Read, write and build detached definitions for runtime admission. | RuntimeSceneDefinition and the declared Scene and Prefab source owners. |
| `HoroAudioSceneExtraction` (`HoroEngine::AudioSceneExtraction`) | Always | Captures spatial audio frames from a live scene view. | AudioSceneModel, RuntimeScene (public) |
| `HoroNetworkRuntime` (`HoroEngine::NetworkRuntime`) | Always | Owns the bounded session/scene-scoped network-object mapping and immutable diagnostic snapshots under `Network/NetworkObjectMapping.h`; it performs no Scene mutation or transport work. | NetworkApi, RuntimeScene (public) |
| `HoroScenePrimitiveValues` (`HoroEngine::ScenePrimitiveValues`) | Scene authoring and geometry profiles | Owns stable primitive IDs, procedural mesh types, authored recipes, defaults, and recipe validation. | FoundationCore (public) |
| `HoroScenePrimitiveCatalog` (`HoroEngine::ScenePrimitiveCatalog`) | Scene authoring profiles | Owns the registry of built-in primitive metadata and stable-ID lookups. | ScenePrimitiveValues, SceneColliderShapeContract, Foundation (public) |
| `HoroSceneModel` (`HoroEngine::SceneModel`) | Always | Owns the typed scene property binding registry. | Foundation, GameplayAuthoringModel (public) |
| `HoroRenderSurface` (`HoroEngine::RenderSurface`) | Always | Owns adapter and display data, output negotiation, frame pacing, surface state, and resource descriptors. | Foundation (public) |
| `HoroRenderSceneData` (`HoroEngine::RenderSceneData`) | Always | Owns backend-neutral scene data, CPU light culling, authored color conversion, directional shadow fitting, and motion and temporal histories. | Foundation, MeshData, RenderSurface (public) |
| `HoroShaderContracts` (`HoroEngine::ShaderContracts`) | Always | Owns shader manifest validation and canonical artifact and reflection metadata. | Foundation (public); JSON (private) |
| `HoroRenderGraphData` (`HoroEngine::RenderGraphData`) | Always | Owns graph authoring, schedule validation, resource lifetime analysis, synchronization, and neutral execution plans. | Foundation, RenderSurface (public) |
| `HoroRenderMaterialData` (`HoroEngine::RenderMaterialData`) | Always | Owns canonical material values, raster options, and shader-layout validation. | Foundation, RenderSurface, ShaderContracts (public) |
| `HoroVfxRenderData` (`HoroEngine::VfxRenderData`) | Always | Owns particle layout, validated GPU preparation, and immutable VFX snapshots. | Foundation, RenderMaterialData, RenderGraphData, VfxSimulationData (public) |
| `HoroRenderApi` (`HoroEngine::RenderApi`) | Always | Owns frame, resource binding, runtime shader selection, workload, and backend contracts. Exposes the narrower renderer contracts to existing consumers. | Foundation, RenderSurface, RenderSceneData, RenderGraphData, ShaderContracts, RenderMaterialData, VfxRenderData, VfxSimulationData, VisualAccessibility, MeshData (public) |
| `HoroRenderBackendRegistry` (`HoroEngine::RenderBackendRegistry`) | Always | Owns `Runtime/Render/RenderBackendRegistry.h` and backend registration/selection state. | RenderApi (public) |
| `HoroUiPaintResources` (`HoroEngine::UiPaintResources`) | Product graph and Paint Resources profile | Owns logical paint and canvas values, image registry, immutable snapshot leases, and geometry realization. | UiSceneContracts (public) |
| `HoroUiGlyphResources` (`HoroEngine::UiGlyphResources`) | Product graph and Glyph Resources profile | Owns immutable font faces, shared logical text scale, and glyph atlas residency. | UiSceneContracts (public), HarfBuzz (private) |
| `HoroRenderFrontend` (`HoroEngine::RenderFrontend`) | Always | Owns `Runtime/Render/RenderFrontend.h` and frontend submission/resource coordination. | RenderApi, RenderBackendRegistry, RenderGraphInspection, UiPaintResources, UiGlyphResources (public) |
| `HoroRenderNull` (`HoroEngine::RenderNull`) | Always | Owns `Runtime/Render/NullBackendModule.h`; implementation is private and deterministic/headless. | RenderApi, RenderBackendRegistry (public) |
| `HoroXRApi` (`HoroEngine::XRApi`) | Always | Owns backend-neutral XR contract versions, generation-safe live identities, immutable fixed-capacity capability snapshots, coordinate/pose evidence, bounded tracking snapshots, allocation-free pose queries, admission results, and stable error descriptors under `XR/**`. It owns no OpenXR/native state and performs no runtime discovery or activation. | Foundation (public) |
| `HoroTerrainApi` (`HoroEngine::TerrainApi`) | Always | Owns deterministic stable project/dataset/tile/foliage identities, independent Terrain revisions, generation-safe runtime foliage handles, bounded catalog validation, and stable errors under `Terrain/**`. It owns no native Render/Physics/Navigation resource, world-streaming authority, runtime scheduler, or editor state. | Foundation (public) |
| `HoroTerrainStreaming` (`HoroEngine::TerrainStreaming`) | Always | Host-composed Terrain-owned neutral CPU tile/cluster cache under `TerrainStreaming/TerrainResidencyCache.h`; exact WST reservations and bounded reader leases govern realization and deterministic local eviction. Owns no global priority, cell commit or native resource. | TerrainApi, WorldStreaming (public) |
| `HoroTerrainRuntime` (`HoroEngine::TerrainRuntime`) | Always | Owns the bounded owner-lane async cook/load/edit preparation coordinator and exact-fence publication gate under `Terrain/TerrainAsyncJobs.h`. It uses the host-injected Foundation scheduler and owns no native provider or World Streaming cell authority. | TerrainApi, Foundation (public) |
| `HoroPCGTerrainAdapter` (`HoroEngine::PCGTerrainAdapter`) | Always | Owns `PCGTerrain/TerrainInputSnapshot.h`: a headless detached height/normal/slope/layer/mask projection with registry, Terrain-revision, provider, and origin fences. PCG core does not depend on Terrain; the adapter retains no mutable Terrain storage. Existing PCG and Terrain consumers need no migration; consumers of this new projection link the adapter explicitly. | PCG, TerrainApi (public) |
| `HoroRenderOpenGL` (`HoroEngine::RenderOpenGL`) | `HORO_BUILD_RENDER_OPENGL` | Owns the concrete OpenGL backend. OpenGL and GL loader types remain private; no backend-specific public Horo header exists. | RenderBackendRegistry (public) |
| `HoroRenderMetal` (`HoroEngine::RenderMetal`) | Apple and `HORO_BUILD_RENDER_METAL` | Owns the concrete Metal backend. Objective-C++, Metal, Foundation, and QuartzCore types remain private; no backend-specific public Horo header exists. | RenderBackendRegistry (public) |

### Editor And Composition Roots

| Real target (alias) | Availability | Owner and public/private boundary | Direct first-party dependencies |
|---|---|---|---|
| `HoroTerrainAuthoring` (`HoroEngine::TerrainAuthoring`) | Always | Owns `Editor/TerrainAuthoringDocument.h`: owner-thread bounded exact canonical source/placement transactions, monotonic source revision fences, semantic undo/redo and content-state dirty tracking. Tools have immutable queries; no runtime/native/GUI dependency or full-dataset history copy. New adapters link the target explicitly; see the terrain-authoring edit migration guide. | TerrainImport (public) |
| `HoroEditorWorldWorkspace` (`HoroEngine::EditorWorldWorkspace`) | Always | Owns the partitioned-world document, metadata and content leases, and revision-fenced edit and residency operations. | SceneSourceModel and WorldStreaming (public). EditorSceneDocument, SceneSource, and nlohmann_json (private). |
| `HoroEditorScenePersistence` (`HoroEngine::EditorScenePersistence`) | Always | Owns authored scene saving, comparison, file watching, and document recovery. Consumers can build the capability independently of EditorServices. | EditorSceneDocument, AssetSourcePublication, WorkspaceCommandContracts (public); ProjectMutationGuard, SceneSourceCodecInternal (private) |
| `HoroSceneTriggerBinding` (`HoroEngine::SceneTriggerBinding`) | Always | Owns the shared trigger project binding and conversion capture value types. | AssetCatalog, Foundation, PhysicsModel (interface) |
| `HoroEditorCollisionSettings` (`HoroEngine::EditorCollisionSettings`) | Always | Owns collision settings review, durable save, and authored reference inspection. | ProjectCollisionSettings, AssetCatalog, EditorSceneDocument, SceneIdentity, SceneTriggerBinding (public); ProjectMutationGuard, SceneSource, PhysicsModel (private) |
| `HoroEditorNativeAssetRegistrySource` (`HoroEngine::EditorNativeAssetRegistrySource`) | Always | Adapts native project reads into a root-bound asset registry source. | AssetCatalog (public); ProjectAssetRegistrySource, PlatformProjectReadFiles (private) |
| `HoroEditorSourceDocuments` (`HoroEngine::EditorSourceDocuments`) | Always | Owns source document admission, revisioned edits, save, language-session state, and opening typed sequence documents. | WorkspaceCommandContracts, EditorSequenceTimelineModel (public) |
| `HoroEditorChangeProposals` (`HoroEngine::EditorChangeProposals`) | Always | Owns proposed patches, review decisions, and workspace edit plans. | EditorSourceDocuments (public); nlohmann_json (private) |
| `HoroEditorLanguageResultInternal` | Always | Owns revision-bound language results and planning atomic source edits for accepted completions and code actions. | EditorSourceDocuments (public) |
| `HoroEditorLanguageToolsInternal` | Always | Owns LSP process orchestration, Clangd discovery and projection of diagnostics onto source snapshots. | EditorLanguageProtocolInternal, EditorLanguageResultInternal, PlatformProcess (public); GameplayBuildRequest (private) |
| `HoroExtensionSchema` (`HoroEngine::ExtensionSchema`) | Always | Owns extension capability admission, error descriptors, and validation and compatibility of language-neutral script export schemas. | Foundation (public) |
| `HoroEditorScriptAuthoringInternal` | Always | Owns source tokenization, Lua syntax diagnostics, import schema projection and script authoring configuration. | EditorLanguageResultInternal (public); AssetSourcePublication, ScriptModuleApiMetadataInternal, Lua, nlohmann_json (private) |
| `HoroEditorWorldStreamingPreview` (`HoroEngine::EditorWorldStreamingPreview`) | Always | Owns streaming preview projection, refresh and assembly over authored world snapshots. | EditorWorldWorkspace, WorldStreaming (public) |
| `HoroEditorModel` (`HoroEngine::EditorModel`) | Full engine | Composes editor libraries for existing callers. | EditorPrefabHierarchy, EditorSceneDocument, EditorWorldWorkspace, EditorWorldStreamingPreview, EditorNavigationSettingsWorkflow, WorldStreaming, SceneRuntimeConversion, SceneSourceModel, NavigationApi, Assets, Foundation, AI, Prefab, PrefabAuthoring, PrefabSceneExpansion, SceneModel, RuntimeScene (selected public edges) |
| `HoroEditorPrefabHierarchy` | Full engine and Editor Core | Prepares detached prefab hierarchy rows and validates commands against the retained projection. | ScenePrefabProjection |
| `HoroEditorPrefabSourceCapture` | Full engine | Captures the prefab source closure and its matching resolver under an explicit project lease. | AssetCore, PrefabAuthoring, ProjectMutationGuard |
| `HoroScenePrefabProjection` (`HoroEngine::ScenePrefabProjection`) | Full engine and Editor Core | Resolves and invalidates authored prefab placements and captures bounded inspection values. | SceneSource, PrefabAuthoring |
| `HoroEditorNavigationSettingsWorkflow` (`HoroEngine::EditorNavigationSettingsWorkflow`) | Full engine and Editor Core | Reviews, applies, and replays coordinated edits across authored navigation definitions and scene documents. | AssetCatalog, EditorNavigationDocument, EditorSceneDocument (public) |
| `HoroEditorPCGDocument` | Full engine and Editor Core | Owns edited graph state, semantic history, and source publication. | PCG, AssetSourcePublication, WorkspaceCommandContracts, EditorSemanticHistory (public); ProjectMutationGuard (private) |
| `HoroEditorPCGDocumentSessions` | Full engine and Editor Core | Orchestrates graph openings, recovery, and asynchronous preview. | EditorPCGDocument, EditorScenePersistence |
| `HoroPCGSceneBake` | Full engine and Editor Core | Applies proven graph output through the authored scene transaction. | PCGSceneAdapter, EditorPCGDocument, EditorSceneDocument |
| `HoroEditorMixerDocument` | Full engine and Editor Core | Owns bounded mixer edits and history for authored buses, routes, and effects. | AudioAuthoringModel, WorkspaceCommandContracts (public); EditorSemanticHistory (private) |
| `HoroEditorAudioPreview` | Full engine | Owns asset-document preview and component-preview admission. | AudioFrontend, AudioSceneModel, AssetCatalog, WorkspaceCommandContracts |
| `HoroEditorSettingsStore` | Full engine | Loads and saves editor settings and keymap bindings. | Input, NetworkApi (public); PlatformFileStorage, EditorLocalization, EditorInputActionsInternal, FoundationJsonInternal (private) |
| `HoroEditorSettings` | Full engine | Owns configuration registration and editor settings sessions and notifications. | EditorSettingsStore, Foundation (public); EditorDataBus, EditorLocalization, EditorInputActionsInternal, EditorServiceErrorsInternal (private) |
| `HoroEditorViewportScene` (`HoroEngine::EditorViewportScene`) | Always | Owns backend-neutral editor viewport scene/camera/light visualization geometry. It has no isolated installed public surface and exports `src/`. | EditorModel (public) |
| `HoroEditorSceneDocumentSnapshotInternal` | Editor document and Scene source profiles | Stages captured Scene values with their committed revision and state identity. | SceneSourceModel and EditorDocumentRevisionInternal (interface) |
| `HoroEditorSceneRuntimeConversion` (`HoroEngine::EditorSceneRuntimeConversion`) | Full and Scene source profiles | Projects a captured Editor Scene into a detached runtime definition. | EditorSceneDocumentSnapshotInternal and SceneRuntimeConversion (public) |
| `HoroEditorRenderExtraction` (`HoroEngine::EditorRenderExtraction`) | Full | Owns editor-to-render snapshot extraction and mesh caching. Its non-installed headers are staged individually for build-tree consumers. | SceneRenderExtraction, EditorViewportScene, PrimitiveMesh and EditorViewportSnapshotInternal (public). AssetRuntime, RenderMaterialData and detached Editor Scene values (private). |
| `HoroEditorXrSceneInternal` | Full | Owns the live authored Scene geometry adapter and the editor-backed simulator source. Its staged ports borrow Scene objects through forward declarations. | RenderSceneData, SceneIdentity and FoundationCore (public). RuntimeSceneCore, RuntimeSceneDefinition, EditorSceneDocument, EditorRenderExtraction and XRApi (private). |
| `HoroEditorServiceRegistry` (`HoroEngine::EditorServiceRegistry`) | Full engine build | Header-only typed provisioning for screen and host composition. | C++ standard library |
| `HoroEditorServices` (`HoroEngine::EditorServices`) | Full engine build | INTERFACE composition for the complete editor. The workspace event types and read-only panel presentation are owned by `HoroEditorWorkspaceLayoutModel`. | Feature targets listed in `src/editor/ServiceComposition.cmake` |
| `HoroEditorAssetImportModal` (`HoroEngine::EditorAssetImportModal`) | Editor GUI only | Owns the Asset Import modal, its queue, source preview and presentation. The host supplies the asset registry, import catalog and publication authority. | Assets, EditorModalHost, Foundation (public); editor controls and desktop actions (private) |
| `HoroEditorViewportOpenGL` (`HoroEngine::EditorViewportOpenGL`) | GUI and OpenGL | Owns the OpenGL ImGui/viewport/presentation bridge. Backend, SDL, GLAD, and ImGui adapter details are private, but SDL is currently a public link dependency. | EditorViewportScene, RenderOpenGL (public) |
| `HoroEditorViewportMetal` (`HoroEngine::EditorViewportMetal`) | Apple, GUI, and Metal | Owns the Metal ImGui/viewport/presentation bridge. Objective-C++ and ImGui adapter details are private, but SDL is currently a public link dependency. | EditorViewportScene, RenderMetal (public) |
| `HoroGuiScreenHost` (`HoroEngine::GuiScreenHost`) | Editor GUI only | Owns screen routing, shell chrome, modal dispatch, and deferred screen destruction. Application composition supplies native module retirement and the real scheduler issuer. | EditorServiceRegistry, EditorRouteContracts and RuntimeFrame (public); shell feature owners (private) |
| `HoroEditorStartupScreens` (`HoroEngine::EditorStartupScreens`) | Editor GUI only | Owns registration and route behavior for Welcome, Project Creation and Project Loading. | GuiScreenHost, project open and creation services, and startup views (private) |
| `HoroGui` (`HoroEngine::Gui`) | Editor GUI only | Owns the composed workspace, its built-in screens and panel adapters. Public headers are staged by target. | GuiScreenHost, editor presentation contracts and ImGui (public); explicit workspace and Play feature owners (private) |
| `HoroEditorGuiLiveReloadHost` | Editor GUI only; RCC++ backend in explicit live-UI Debug builds | Non-installed internal owner of built-in development GUI compiler lifetime, typed host build inputs and frame-boundary module publication. Normal builds compile an inert implementation. | GuiLive API, Foundation; Gui, GuiLiveReloadInternal and ThirdPartyRccpp only when live UI is enabled |
| `HoroHostModuleComposition` | Always | Non-installed application-host composition contract under `apps/shared/modules/`. It describes and activates the real linked module profiles and registers the Platform Services error domain for both hosts without exposing an SDK header. | Foundation, PlatformServices (public) |
| `horo-engine` | Always | Terminal/headless composition root. It owns the backend-extension composition without linking GUI or renderer targets; CLI command and MCP target composition remain follow-up work. | Application, Extensions (private) |
| `HoroEditor` | Editor GUI only | Graphical composition root. It selects GUI, editor services/extraction, runtime, extensions, platform, input, migrations, frontend, and enabled concrete viewport backends. | Composition-only private links |

## Public Header Inventory And Boundary

There are 388 non-placeholder headers under `include/Horo/` at this snapshot:

| Public path | Header count | Semantic owner |
|---|---:|---|
| `AI/` | 5 | AiRuntime and AiNavigationAdapter |
| `Animation/` | 8 | Animation |
| `Application/` | 7 | Application, except `GameplayBuildService.h` owned by GameplayBuild |
| `Assets/` | 14 | Assets |
| `Audio/` | 20 | AudioApi and AudioRuntime |
| `Cinematic/` | 9 | CinematicModel and CinematicRuntime |
| `Cli/` | 5 | CliHost |
| `Destruction/` | 7 | DestructionApi and DestructionRuntime |
| `Editor/` | 49 | EditorModel, EditorServices, and Gui |
| `Extensions/` | 12 | Extensions |
| `Foundation/` | 43 | Foundation |
| `Gameplay/` | 17 | GameplayApi, GameplayRuntime, GameplayModuleHost, GameplayBuild, and GameplayLua |
| `Math/` | 2 | Foundation |
| `Navigation/` | 13 | NavigationApi and NavigationRuntime |
| `Network/` | 19 | NetworkApi and NetworkRuntime |
| `Packages/` | 10 | Packages and PackageSecurity |
| `PCG/` | 8 | PcgApi and PcgRuntime |
| `Physics/` | 23 | Physics |
| `Platform/` | 6 | Platform |
| `PlatformServices/` | 10 | PlatformServices |
| `Prefab/` | 4 | Prefab |
| `Release/` | 4 | ReleaseModel |
| `Runtime/` | 56 | Runtime subsystem targets, including scene, rendering, input, UI, materials, and VFX |
| `Security/` | 6 | SecurityCore, SecurityEnvelope, SecureMemory, and AgentPolicy |
| `Terrain/` | 4 | TerrainApi and TerrainRuntime |
| `Vfx/` | 6 | VfxApi and VfxRuntime |
| `WorldStreaming/` | 30 | WorldStreamingApi, WorldStreamingRuntime, and adapters |
| `XR/` | 8 | XRApi and XRRuntime |

The current CMake boundary is broader than this semantic ownership map:

- every first-party library target publishes the repository-wide `include/`
  root, so linking any one library makes every Horo header discoverable;
- EditorModel, EditorViewportScene, EditorRenderExtraction, EditorServices,
  InputSdl, and Gui additionally publish all or part of `src/` to dependents;
- several implementation-only adapter targets therefore appear to have a
  public C++ surface even when no stable public header belongs to them;
- CMake cannot currently reject a consumer that includes a header owned by an
  undeclared target.

Consequently, header location communicates intended ownership but target usage
requirements do not enforce it. Separating SDK/public, internal-shared, and
target-private include surfaces is follow-up work owned by ARC-001.2.

### ARC-001.2 boundary update

ARC-001.2 replaces the broad build-tree usage requirements described in this
snapshot with target-specific staged public include views. The explicit ownership
registry accounts for every `include/Horo/` header, production `src/` roots are no
longer public usage requirements, and generated per-target consumers compile each
public header through its actual owner. Existing `Horo/...` include spellings are
preserved. The migration also makes the existing `RuntimeScene -> SceneModel`
public-header dependency explicit and removes the accidental GameplayApi-to-
GameplayRuntime header dependency by keeping registration data in GameplayApi.
`SceneComponents.h` is assigned to the neutral SceneModel contract so
PrimitiveCatalog does not create a reverse dependency on RuntimeScene.
The normative contract and caller migration guidance live in
[Header Visibility And Ownership](./header-visibility-and-ownership.md).

### ARC-001.3 dependency-direction update

ARC-001.3 adds a configure-time policy for every production target's direct
first-party dependency edges. The configured graph is rejected when a production
target has no policy entry or links a first-party target outside its explicit
allowlist. Known pre-policy violations are visible temporary exceptions with an
owner and removal ticket; CMake rejects an exception once its edge becomes stale.
The normative policy and current exception inventory live in
[System Design](./system-design.md#automated-target-policy).

### ARC-001.5 host composition update

The two supported executable roots now register and activate explicit descriptor
graphs through the shared, non-installed `HoroHostModuleComposition` target. The
headless profile contains Foundation, Security, Platform, Assets, Application,
Extensions, and the CLI host. The
editor profile mirrors the real linked first-party module closure and selects
exactly one concrete renderer and viewport adapter before window or presentation
creation. Observability uses the shared local host session. Focused host-composition tests
validate deterministic graph ordering, headless exclusion, concrete-backend
selection, and rejection before activation of impossible host profiles.

## Documented Target Status

This table covers every canonical target named by System Design. Build System
uses `SceneRuntime`, `PluginApi`, and `PluginHost` for three entries where System
Design uses `RuntimeScene`, `ExtensionApi`, and `ExtensionHost`; those naming
conflicts are recorded rather than treated as additional implementations.

| Documented target | Status | Current evidence or gap |
|---|---|---|
| `HoroEngine::Foundation` | Implemented | `HoroFoundation` |
| `HoroEngine::Platform` | Implemented | `HoroPlatform` |
| `HoroEngine::Runtime` | Implemented | `HoroRuntime` |
| `HoroEngine::RuntimeUi` | Implemented | `HoroRuntimeUi` provides shaped text layout and includes the `HoroRuntimeUiCore` and `HoroUiGlyphResources` contracts. |
| `HoroEngine::Assets` | Partial | Target exists, but registry, import, cook, cache, and preview are combined beyond the narrower ownership described by System Design. |
| `HoroEngine::SceneModel` | Partial | Target exists but publicly depends on RenderApi, contrary to the documented Foundation-only level. |
| `HoroEngine::RuntimeScene` | Implemented | `HoroRuntimeScene`; Build System still calls this `HoroEngine::SceneRuntime`. |
| `HoroEngine::Physics` | Partial | Foundation/Assets target owns typed identities/descriptors, immutable settings and capability preflight. Optional private pinned Jolt composition owns explicit process registration and isolated empty-world lifecycle with rollback; Null/omitted builds retain the neutral API. Public SDK isolation, lifecycle and notice installation have regression tests. Full cook-target encoding/envelope verification, body/filter admission, registries, queues and native stepping remain planned. |
| `HoroEngine::AnimationApi` | Partial | `HoroAnimationApi` owns typed persistent asset identities, stable component/runtime identities, bounded generation-safe handles, immutable skeleton/skinning/clip assets, exact wrap/reverse traversal, allocation-free clip sampling, and bounded frame pose storage with dirty propagation, partial hierarchy evaluation, lifecycle fencing, diagnostics, and immutable cross-thread leases. Prepared graph evaluation is owned downstream by `AnimationRuntime`; render-resource realization, presentation palette publication, and backend integration remain planned. |
| `HoroEngine::AI` | Partial | `HoroAI` owns Foundation-only persistent gameplay-AI identities, bounded duplicate validation, stable errors, and SceneRuntime-incarnation-safe runtime handles. Registries, activation, blackboard storage, decision execution, and scheduling remain planned. |
| `HoroEngine::VfxApi` | Partial | `HoroVfxApi` owns Foundation-only generation-safe effect-system, emitter, particle-buffer and decal identities, canonical persistence encoding, typed stale access outcomes, and inert null/deterministic harness compositions. Simulation, asset compilation, pooling, rendering extraction and native resources remain planned. |
| `HoroEngine::CinematicModel` | Partial | `HoroCinematicModel` owns Foundation-only stable generation-safe sequence, track, keyframe, and property-binding identities with canonical persistence encoding and inert test compositions. Assets, curves, schemas, parsers, and runtime playback remain planned. |
| `HoroEngine::AudioApi` | Partial | Target owns typed identities, generation-safe handles, stable errors, device discovery/default selection, format/layout metadata, negotiation admission, capability probes, epoch-scoped timing/callback facts and borrowed planar-block validation; runtime commands and processing execution remain planned. |
| `HoroAudioBackendContract` | Contract only | Narrow non-installed internal interface for asynchronous backend operations, retained completions, render ports and device events. No native adapter, callback transport or control lifecycle implementation is implied. |
| `HoroEngine::AudioRuntime` | Planned | Architecture exists; no production target. |
| `HoroEngine::AudioMemory` | Implemented | Bounded aligned scratch arenas and typed-purpose fixed pools; production voice/graph/queue composition remains separate. |
| `HoroEngine::AudioCommands` | Implemented | Buffer-boundary typed commands and bounded MPSC/control/SPSC staging with critical reserves and barriers; clock-mapped scheduling and runtime execution remain separate. |
| `HoroEngine::AudioMixer` | Implemented | Matching-layout, single-main-port, zero-latency graph compilation and fixed rendering; explicit prepared DSP factory, whole-block swap acknowledgement and detachment-gated shutdown. Conversion, control dependencies, latency compensation and tail migration remain separately admitted capabilities. |
| `HoroEngine::AudioPlatform` | Absent | No target or implementation path. |
| `HoroEngine::AudioNull` | Absent | No target or implementation path. |
| `HoroEngine::NetworkApi` | Partial | Foundation-only target owns canonical bounded IPv4/IPv6/DNS endpoints, generation-checked listener/connection/peer handles, channel identity, stable protocol/message/schema/RPC/feature/close-reason identities, authority-epoch-scoped network-object identity, bounded immutable protocol/codec/replication/RPC registries, canonical bounded message framing and declaration fingerprints, exact transport delivery capability negotiation/admission, prepared packet-buffer/queue storage primitives, and the backend-neutral packet transport/event/stats interface. Sessions remain planned. |
| `HoroEngine::NetworkRuntime` | Partial | Bounded session/scene-scoped network-object mapping exists with generation retirement, bidirectional lookup and immutable diagnostics; transport/session coordination, interest, baselines, capture/apply and scheduling remain planned. |
| `HoroEngine::NetworkTransportNull` | Planned | Null transport peer behind `NetworkApi`; Foundation-only, no `Platform`; no production target yet. |
| `HoroEngine::NetworkTransportGNS` | Optional (`HORO_BUILD_NETWORK_GNS=ON`) | ADR-097 production direct-IP GNS transport behind `NetworkApi`. Explicit factory resides in a narrow, non-installed host/backend internal interface; native headers stay private. The default OFF profile neither fetches nor links GNS/protobuf/c-ares. The ON profile pins GNS v1.6.0, protobuf v3.21.12 and c-ares v1.34.8 to exact commits, builds protoc locally, uses owner-polled cancellable c-ares DNS, and selects OpenSSL on Linux/macOS or BCrypt on Windows. GNS/protobuf are BSD-3-Clause and c-ares is MIT licensed; binary redistributions need their license notices. This target does not automatically compose or select a backend. |
| `HoroEngine::RenderApi` | Implemented | `HoroRenderApi` |
| `HoroEngine::RenderFrontend` | Implemented | `HoroRenderFrontend` |
| `HoroEngine::RenderModuleAbi` | Planned | Renderer module manifest/distribution contracts exist; no target. |
| `HoroEngine::RenderModuleHost` | Planned | Runtime loading architecture exists; no target. |
| `HoroEngine::RenderOpenGL` | Implemented | Optional `HoroRenderOpenGL` |
| `HoroEngine::RenderNull` | Implemented | `HoroRenderNull` |
| `HoroEngine::RenderVulkan` | Planned | Architecture and source-layout slot exist; no target. |
| `HoroEngine::RenderMetal` | Implemented | Optional Apple-only `HoroRenderMetal` |
| `HoroEngine::RenderD3D12` | Planned | Architecture exists; no target. |
| `HoroEngine::Pipeline` | Planned | Architecture and placeholder source paths exist; no target. |
| `HoroEngine::Application` | Partial | Project/migration/observability subset exists; the broader shared use-case surface is not composed. |
| `HoroEngine::ProjectMigrations` | Implemented | `HoroProjectMigrations` |
| `HoroEngine::EditorModel` | Partial | Target exists; intended public contract is mixed with exported `src/` headers. |
| `HoroEngine::EditorServices` | Partial | Target exists but aggregates many domains and publicly links concrete GameplayLua. |
| `HoroEngine::Gui` | Partial | Target exists; public/private include boundary is not enforced. |
| `HoroEngine::Mcp` | Planned | Placeholder paths and architecture exist; no target. |
| `HoroEngine::GameplayApi` | Implemented | `HoroGameplayApi` |
| `HoroEngine::ExtensionApi` | Partial | ABI/model headers exist inside combined `HoroExtensions`; no isolated target. Build System calls this `PluginApi`. |
| `HoroEngine::ExtensionHost` | Partial | Host implementation exists inside combined `HoroExtensions`; no isolated target. Build System calls this `PluginHost`. |
| `HoroEditor` | Implemented | Optional graphical composition root. |
| `horo-engine` | Partial | Executable exists but only links Application; documented CLI and MCP composition is missing. |
| `horopak` | Planned | `apps/horopak/package_tool/.gitkeep` exists; no executable target. |

Build System additionally documents `HoroEngine::RenderBackendRegistry`,
`HoroEngine::EditorRenderExtraction`, `HoroEngine::EditorViewportScene`,
`HoroEngine::EditorViewportOpenGL`, and `HoroEngine::EditorViewportMetal`; all
five are implemented. Its `HoroEngine::TestSdk`, `EditorSourceEditor`, and
`EditorGraphEditor` targets are planned and have no production target.

Current but non-canonical targets are Transitional: GameplayRuntime, GameplayModuleHost, GameplayLua, GameplayBuild, Input,
InputSdl, Extensions, HostModuleComposition, and the renderer registry. They represent useful real
boundaries, but the canonical target lists must either adopt them or assign
their responsibilities to another documented target.

## Desired Tree Comparison

The desired tree is explicitly aspirational. The following differences are the
ones that affect target ownership or would mislead a migration ticket.

| Desired area | Status | Current repository evidence |
|---|---|---|
| `cmake/HoroCompilerOptions.cmake`, `HoroTargets.cmake`, `HoroDependencies.cmake`, `HoroPackaging.cmake`, `HoroSDK.cmake` | Partial | Equivalent responsibilities are partly in root CMake and differently named files such as `Dependencies.cmake`; several named files are absent. |
| `include/Horo/` module contracts | Partial | 130 headers exist; target-specific public surfaces are enforced, while several documented domains remain placeholders or absent. |
| `src/foundation`, `platform`, `application`, `editor`, `runtime`, `gameplay`, `extensions` | Partial | Active implementations exist, but most production targets are declared centrally in one `src/CMakeLists.txt`. |
| Dedicated `src/asset`, `scene`, `render`, `pipeline`, `physics`, `audio`, and `network` module roots | Partial | Asset, scene, and render code currently live under `src/runtime/`; pipeline, physics, audio, and network targets are absent. |
| `src/transport/mcp` and editor MCP bridge | Planned | Placeholder interface/editor paths exist; no MCP production target. |
| `apps/HoroEditor` | Implemented | Graphical process entry and app composition exist. |
| `apps/horo-engine` | Partial | Process entry exists without the documented CLI/MCP composition. |
| `apps/horopak` | Planned | Placeholder only. |
| `tools/*` | Planned | Tool directories are placeholders only. |
| `sdk/` | Partial | Gameplay SDK package files and a self-contained versioned extension C ABI CMake package are generated from current CMake/scripts; the desired schema/template/tooling surface is incomplete. |
| `tests/` | Implemented | Broad unit/integration/UI coverage exists; there is no `HoroEngine::TestSdk` production-style support target. |
| `deprecated/` exclusion | Implemented | Root CMake does not discover or compile the deprecated tree. |

## Dependency Direction Findings

### Confirmed violations

1. **SceneModel depends upward on RenderApi.** System Design places both
   SceneModel and RenderApi at the Foundation-only contract level. The real
   `HoroSceneModel -> HoroRenderApi` public edge lets render types define the
   scene primitive model boundary.
2. **Private editor implementation headers are public usage requirements.** Six
   targets export `src/` or a broad source path. This violates the rule that
   private implementation headers do not leak through public CMake interfaces.
3. **Public header ownership is not enforceable.** Every first-party library
   publishes the full repository `include/` root, so undeclared cross-module
   includes compile even when the matching target is not linked.
4. **EditorServices publicly selects a concrete scripting adapter.** The public
   `EditorServices -> GameplayLua` edge places a concrete Lua implementation
   below every EditorServices consumer instead of selecting it at a composition
   boundary.

### Contract and implementation divergences

These require a focused decision before being classified as code defects:

- RenderNull, RenderOpenGL, and RenderMetal depend on RenderBackendRegistry,
  while the normative dependency diagram permits concrete backends to depend on
  Platform plus their owning API. The static registration model predates the
  documented RenderModuleAbi/RenderModuleHost boundary.
- `HoroExtensions` combines ExtensionApi, ExtensionHost, marketplace transport,
  platform loading, and an asset importer in one target. This prevents the
  documented API-to-host dependency direction from being represented in CMake.
- Assets combines registry/provider contracts with importer, cooker, cache, and
  preview implementations despite System Design describing those as later
  consumers or separate targets.
- The headless configuration excludes Gui, InputSdl, backend viewport bridges,
  and HoroEditor, but still builds editor model/services/extraction/viewport
  scene and Extensions as default targets. This does not match the Build System
  claim that the CLI profile excludes EditorModel and EditorServices.
- System Design, Build System, and CMake disagree on `RuntimeScene` versus
  `SceneRuntime` and `Extension*` versus `Plugin*` names. There must be one
  canonical naming source before migration scripts or target checks are added.

No reverse edge from Application to ProjectMigrations, RuntimeScene to editor,
Foundation to higher layers, or RenderApi to a concrete renderer was found.
Native OpenGL, Metal, SDL, Lua, UFBX, curl, and platform framework dependencies
remain inside their current concrete/owning targets at link time.

## Migration Inputs

This inventory supports the following focused sequence without moving
production code in this ticket:

1. Preserve the ARC-001.2 target-specific header registry when adding or moving
   public contracts; never restore repository-wide public include roots.
2. Resolve the SceneModel/RenderApi ownership direction before adding more scene
   primitives or renderer-facing mesh fields.
3. Decide whether the current non-canonical targets become canonical and align
   System Design and Build System on one target vocabulary.
4. Split ExtensionApi from ExtensionHost and isolate concrete gameplay scripting
   selection at a composition root.
5. Make headless profile membership explicit and test it from generated target
   graphs.
6. Add missing Pipeline, MCP, horopak, renderer module host/ABI, and later
   subsystem targets only through their owning roadmap tickets.

Any later migration ticket should regenerate both inspected configurations and
update this inventory in the same change when it changes a production target,
public include boundary, canonical target status, or first-party dependency
edge.

### DFR-002.5 Physics Cook Adapter

`HoroDestructionPhysicsCook` (`HoroEngine::DestructionPhysicsCook`) is always built.
It owns `ChunkCollisionCook.h`, publicly links only `HoroDestructionCook` and
`HoroDestructionCollisionArtifacts`, and projects sealed neutral regions into Physics-owned offline cook
contracts. `HoroDestructionApi`/`HoroDestructionRuntime` dependencies are unchanged.
`HoroPhysicsCollision` owns `PhysicsCompoundCook.h` and the cache used by
its qualified source-free flat convex loader. `HoroDestructionCollisionArtifacts`
(`HoroEngine::DestructionCollisionArtifacts`) owns `ChunkCollisionArtifact.h` and
links DestructionApi and PhysicsCollision for one source-free packaged bundle.
Generated individual public-header
consumers validate each of these target boundaries.

### Terrain render integration header migration (HORO-1907)

`HoroEngine::TerrainRenderIntegration` owns the new
`Horo/TerrainRenderIntegration/TerrainRenderSnapshot.h` and
`Horo/TerrainRenderIntegration/TerrainTileResourceOwner.h` public contracts. Host
composition links that target explicitly when visual extraction/resources are needed.
The existing TerrainRender target retains its TerrainApi/RenderApi dependencies;
TerrainApi, TerrainRuntime, and concrete renderer backends acquire no reverse edge.
The integration depends on TerrainCook, TerrainRender, RenderFrontend, and WorldStreaming
identity/origin values and publishes
only their staged owning headers. `HoroTerrainRenderIntegrationPublicHeaderConsumer`
compiles both declarations without repository-wide source include access. Existing
callers need no migration because this is an additive opt-in host boundary.

The renderer resource contract also adds `RenderResourceOperationState` under the
existing RenderApi-owned `RenderResource.h` and an observation method under the
existing RenderFrontend-owned `RenderFrontend.h`. The observed Terrain failure path
needs to distinguish a known failed creation from an unknown/evicted operation record
before relinquishing automatically retired metadata. Existing callers retain
`ResourceOperationResult` and its original diagnostic behavior, including terminal
results after shutdown; no migration is required. Ownership and dependency edges
remain unchanged. RenderApi and RenderFrontend public-header consumers and the
integration consumer validate this additive contract.

### Navigation release content

`HoroNavigationContentAdmission` owns signed-package admission, the RuntimeAssets
smoke probe, and the shared canonical manifest record. It exposes the existing
`NavigationContentIntegration.h` header. `HoroNavigationContentIntegration`
adds preparation from a pinned cook generation and still exposes admission to
existing consumers. Admission-only consumers can link the new target.

### Navigation project source capture

`HoroNavigationBakeAutomation` owns the application source-capture contract and
links NavigationProjectSettings, ProjectCompatibility, SceneSource,
ProjectReadFilesApi, NavigationApi and PhysicsAuthoring, with private
AssetCatalog and ProjectAssetRegistrySource composition. NavigationApi owns
the neutral source-validation interface. The target has no editor, renderer or
concrete provider dependency; hosts retain root authority explicitly. No existing
caller or persisted format requires migration in this additive source layer.

### Navigation shared command orchestration

`HoroNavigationBakeAutomation` additionally owns `NavigationBakeApplication` and
publicly depends on `HoroNavigationBakeService` for its typed configuration,
operation and publication contract. BakeService uses AssetCore for cook
transactions and outputs. Neither target requires the asset importer catalog.
This forward application edge is declared in
`HoroDependencyPolicy.cmake`; BakeService has no dependency on Automation.
Source capture uses the scheduler I/O lane before owner-lane service admission.
Hosts inject concrete builders and retain source authority; no editor, CLI, MCP
or concrete-provider dependency is added to Automation. Its public-header
consumer validates the new additive API and transitive declared contracts.

Platform Services identity adoption preparation uses the `HoroProjectMigrationCore`
executor with an explicit optional operation-owned entropy capability. The executor
links `HoroSecureMemory` and `HoroSecurityCore` privately. Its public
`ProjectMigration.h` only forward-declares that interface. Native provider selection
remains in host composition. HoroProjectMigrations privately consumes the separate
HoroPlatformServicesAuthoring adapters for its 0.4.0 platform adoption stage.

HoroEditorServices publicly consumes HoroPlatformServicesAuthoring for its exposed
owned project-session source snapshot and privately consumes HoroSecurity for injected
first-generation preparation. HoroPlatformServicesAuthoring publicly declares
ProjectCompatibility for project source documents and AssetSourcePublication for
its bounded source witness types and shared capture implementation.
It also owns PlatformServicesProjectCook.h and the synchronous paired publisher,
which reuses Assets tracked file publication with a final domain revision fence.
The fixed derived pair is the existing Platform Services cook fingerprint preimage;
no new dependency edge, asset identity allocation or native provider activation is added.
HoroEditorApp explicitly supplies native entropy to creation and migration services.
The public `ProjectMigrationErrors.h` under `HoroProjectCompatibility` owns the existing stage
failure/cancellation declarations; no additional broad source usage requirement
is introduced for the independent 0.4.0 migration stage.
