# Prefab Architecture

## Purpose

This document defines Horo Engine's prefab system: how reusable entity hierarchies
are authored, validated, and versioned as project assets, how prefab instances are
placed and expanded in scenes, and how cooked prefabs are dynamically spawned at
runtime by Gameplay and SceneRuntime systems.

Runtime UI templates are a separate typed element/property domain governed by
[ADR-083](../../adr/083-ui-template-identity-schema-and-expansion.md). They do not
reuse prefab `EntityId`, component payload, transform, behavior callback or runtime
spawn semantics; common stable-identity and deterministic-expansion principles do
not merge their authorities.

`Horo/Scene/ScenePrefabProjection.h` exposes authored placement resolution,
retained value inspection, and invalidation. Authoring tools link
`HoroEngine::ScenePrefabProjection` or `HoroEditorCore::ScenePrefabProjection`
from the installed SDK. `Horo/Scene/SceneRuntimeConversion.h` includes this
contract and adds conversion into validated runtime definitions.

## Core Decisions And Dual-Role Model

Horo Engine resolves the tension between authoring convenience, static scene
optimization, and dynamic gameplay spawning through an explicit **dual-role**
architecture spanning two lifecycles:

1. **Authoring-Time Nested Template (`PrefabDocument` / `.prefab`)**:
   - Authored in the Editor and stored under `assets/prefabs/`.
   - Serialized as structured, project-versioned documents conforming to `ProjectVersion`.
   - Supports multi-object hierarchies, nested prefab instances, and shallow overrides in Tier 0; deep overrides and live variants belong to Tier 2.
   - For static scene objects, authoring instances are **pre-expanded and flattened** into
     a derived viewport projection of `SceneDocument` (without replacing authored instance references) and baked into `RuntimeSceneDefinition`
     (scene cook). This delivers optimal contiguous runtime memory layout with zero runtime
     template expansion overhead.

2. **Runtime-Spawnable Cooked Template (`CookedPrefab`)**:
   - Compiled by the Asset Pipeline from source `.prefab` files into immutable,
     platform-optimized binary artifacts (`core.prefab` asset type).
   - Registered in the `AssetRegistry` and `CookCatalog` with a stable 128-bit `AssetId`.
   - Gameplay requests spawn through the explicitly admitted `GameplayPrefabContext`.
     `PrefabSpawnService` prepares immutable artifacts and hands a complete group to
     `RuntimeSceneService` on the Scene owner lane. Host command adapters dispatch
     external callers to that lane (`OwnerThreadNextFrame`, [ADR-018](../../adr/018-command-registration-permissions-threading-and-packaged-build-policy.md)).
   - Commit allocates fresh `EntityId`s, copies components, and parents the hierarchy, then
     publishes. `OnCreate` / `OnStart` run only after commit.

```text
Authoring: Editor / Tools
  [assets/prefabs/*.prefab] + [SceneDocument instance references / overrides]
          |                                   |
          |                                   +--> [Derived viewport projection]
          |                                   |
          |                                   +--> Scene cook / flatten
          |                                             |
          +--> Prefab cook / flatten                    v
                    |                         [RuntimeSceneDefinition]
                    v                                   |
              [CookedPrefab]                            v
                    |                          [SceneRuntime active]
                    +--> RequestSpawnPrefab             ^
                         -> bounded admission / load    |
                         -> owner-thread stage / commit-+
                         -> gameplay lifecycle after publication
```

## Stable Diagnostics And Context

Prefab failures use the `horo.prefab` error namespace for prefab-owned
operation identities. A `PrefabDiagnosticRecord` is an owned, backend-neutral
projection of one failed operation; it is not a logger, operation store,
document handle, or runtime mutation authority. Each record carries the
`PrefabAssetId`, exact `PrefabSourceRevision`, operation and category, with
optional scene-instance, nested local-member, property, operation and source
navigation evidence. A bounded dependency chain retains the exact AssetIds,
edge kinds and available source revisions used by graph, expansion, cook or
spawn work.

The record preserves an outer typed error and every admitted immutable cause
identity as `(domain, code, severity)`. Asset, Scene, Gameplay and project
migration identities remain typed data; presentation text is never parsed to
recover an origin. Unsupported domains or invented prefab codes are rejected
before publication. Cause depth, dependency depth, message bytes, source-path
bytes and identity bytes have explicit limits, and malformed context produces
no partial record.

Prefab producers retain the record for details and project it into the existing
Foundation `BuildOutputStore` record for build/cook presentation. Observability
adapters emit the same stable category, operation, code and typed context
through the process-owned runtime. The source-navigation service owns path
containment and current-revision checks; the diagnostic source location is only
a bounded navigation hint. No prefab-specific sink, history store or navigation
fallback is introduced.

---

## Capability Tiers

Prefab capabilities are staged across three contract-stable tiers. They describe subsystem
scope, not product milestone assignments or a global execution order; the
[Product Roadmap Model](../delivery/product-roadmap.md) and native issue dependencies
own those delivery decisions:

```text
+------------------------------------------------------------------------------+
| Tier 0: Authoring Template Expansion & Instantiation (Baseline)              |
| - Canonical source .prefab format governed by ProjectVersion                 |
| - Single-root and multi-object parent-child hierarchies                      |
| - Placed instances in SceneDocument (AssetId + root transform & overrides)   |
| - Deterministic offline expansion into RuntimeSceneDefinition                |
| - Static cycle detection rejecting recursive inclusion loops                 |
| - Opaque roundtrip preservation of unknown project-owned component data      |
+------------------------------------------------------------------------------+
                                    |
                                    v
+------------------------------------------------------------------------------+
| Tier 1: Runtime Dynamic Spawn from Cooked Prefab (Runtime Spawn)             |
| - Asset Pipeline compiles .prefab into binary CookedPrefab (core.prefab)     |
| - Registered in AssetRegistry and CookCatalog with AssetId                   |
| - Dynamic spawn APIs in SceneRuntime and Gameplay (SceneCommandBuffer)       |
| - Runtime EntityId allocation, hierarchy setup, component copy, lifecycle    |
| - Fail-safe error returns (missing asset, corrupted data, invalid component) |
+------------------------------------------------------------------------------+
                                    |
                                    v
+------------------------------------------------------------------------------+
| Tier 2: Live Variant Inheritance & Dynamic Override Tracking (Deferred)      |
| - Prefab Variants inheriting from base prefab asset with delta overrides     |
| - Multi-level variant chains with DAG cycle verification                     |
| - Live editor propagation across open documents upon base prefab mutation    |
| - Granular per-property override tracking (revert/apply to base prefab)      |
+------------------------------------------------------------------------------+
```

### Tier 0: Authoring Template Expansion & Instantiation (Baseline)

- **Source Asset Format**: `.prefab` files stored in `assets/prefabs/` as canonical JSON/structured
  documents governed by `ProjectVersion` (`docs/architecture/foundation/project-versioning-and-migration.md`).
- **Hierarchy Support**: Single-root and multi-object parent-child hierarchies within explicit bounds.
- **Scene Placement**: `SceneDocument` stores lightweight instance references (`ScenePrefabInstance`)
  comprising an `AssetId` and explicit root transform/property overrides.
- **Authoring Expansion**: The editor expands prefab instances during scene loading and viewport
  rendering. Scene cook flattens all static prefab instances into `RuntimeSceneDefinition`.
  Expansion is a pure bounded transformation over one immutable scene-document and resolver
  snapshot. Every required placement must resolve before the runtime candidate is published;
  missing, corrupt, cyclic, conflicting, stale or over-budget content rejects the complete
  candidate and retains the previous runtime definition. The authored `ScenePrefabInstance`
  remains the repair authority, while the editor may retain a separate broken-instance
  projection carrying its stable instance and source identities plus the typed failure chain.
- **Cycle Detection**: Static validation traps recursive inclusion chains (`A -> B -> A`) before
  expansion or serialization.
- **Component Preservation**: Unknown/plugin-owned component payloads are retained opaquely
  (`RawComponentPayload`) without data loss.

### Tier 1: Runtime Dynamic Spawn from Cooked Prefab (Runtime Spawn)

- **Cooked Binary Artifact**: The Asset Pipeline compiles `.prefab` assets into immutable binary
  `CookedPrefab` artifacts registered under `core.prefab` in `CookCatalog`.
- **Runtime Asset Management**: Loaded through `IAssetProvider` via stable `AssetId`.
- **Dynamic Spawn API**: `GameplayPrefabContext::Spawn` returns a bounded operation
  observation. `notBeforeTick` addresses the first eligible lifecycle safe point;
  asynchronous preparation expires after a finite 64-tick window. Complete groups
  publish through Scene-owned transactions. `Despawn` accepts only an opaque
  committed group under the same service/module scope. See the
  [implementation and migration contract](../../guides/gameplay-prefab-spawn-migration.md).
- **Prepared group publication**: `PrefabTemplateProvider::QueuePreparedGroup`
  consumes the projected components with one `PrefabPreparedGroupOptions` value
  for fixups, placement, scope cancellation, occurrence metadata, references and
  lineage. The optional receipt output is borrowed only for synchronous submission
  and written after success; Scene retains the actual queued publication evidence.
- **Initialization**: HPFB v3 owns at most 64 stable, distinct runtime initialization
  declarations, mapped by cook to existing typed behavior field occurrences. Exact
  kinds, required/optional coverage, finite bounds and uniqueness validate before
  staging. Optional omission preserves the immutable default. No caller property
  paths or source documents enter this initialization interface. Explicit typed
  `PrefabSpawnRequest::overrides` uses the same runtime-safe baseline/delta core;
  initialization, placement and external bindings retain separate ownership.
- **Lifecycle Guarantees**: Owner-thread `EntityId` allocation, staged component copy, commit,
  then `OnCreate`, `OnEnable` when enabled, and `OnStart` once before the first eligible fixed
  update after first enable. Created-disabled behaviors defer enable/start. Repeated IDs in
  inherited spawn lineage are rejected even across frames and asynchronous loads.
- **Fail-Safe Robustness**: Catalog misses, cooked-version mismatch, corruption, bounds, and
  spawn recursion fail the operation without publishing entities or invoking hooks.
- **Async load**: Unloaded-but-catalogued assets become an ADR-018 `WorkerJob` + `OperationStore`
  load-then-spawn. Callers do not poll `AssetNotLoaded`.

### Durable dynamic prefab reconstruction

Dynamic Save records are creation recipes over exact verified cooked content.
They retain stable occurrence/member IDs and incarnations, full AssetCook envelope
digest and target, the actual cooker's root source revision, exact member source
provenance, stable admitted creator principal, independent creation lineage,
parent, root placement, initialization, external bindings, canonical typed deltas
and explicit tombstones. Gameplay and other semantic owners retain their own
state records; component memory and source documents never become a replacement
Save format. Root TRS is owned once by placement; child/property/component deltas
use the same typed override implementation that Authoring reexports.

HPFB3 is the sole supported current cooked format. Source cooking records the
actual effective root revision; a procedural cooked producer may omit it only
for ephemeral spawning. Durable capture rejects absent genuine provenance.
HPFB2 and unknown versions reject before projection and require recooking;
there is no legacy fallback or runtime source migration.

The existing application Save handoff owns the sole original restore packet and
bounded provider loads on the owner lane. Cancellation retains the packet and
accepted requests through actual settlement. Once ready, SceneRestoreBundle
prepares a private Scene: parent hierarchy remains acyclic and ordered, while
forward or cyclic inter-instance bindings resolve through one complete canonical
CreateGroup reservation. The service issues a synchronous, noncopyable command
capability for that exact unpublished candidate, using its actual registry and
existing structural validation. Domain code cannot retain this capability or
publish active state. Private aggregate limits are clamped to actual lower host
asset/resident budgets and Bundle graph/entity bounds; the ordinary public group
limits remain unchanged. Dense external-binding slots resolve only after complete
reservation and preserve the published external-reference category. Exact qualified
partition membership is validated against the same Bundle records; Scene issues
separate occurrence ownership pins so shared asset bytes do not couple Despawn
ownership. The same Bundle identity/reference/aggregate gate remains
the only publication authority.

Each Scene activation owns a fresh PrefabSpawnService and revocable Gameplay
scope over the existing host provider/loader/cache. Genuine prepared services
bind before Gameplay restore prehooks; ordinary OnCreate/Enable/Start do not
replay during Load. Stable source/runtime behavior occurrence IDs, type/schema
and lifecycle state are restored by their owning Gameplay contracts. Future
ordinary spawns continue from the actual Scene's behavior-ID maximum.

The same bounded receipt-qualified Save inventory covers authored and dynamic
identities and excludes pending spawns. `FindPersistent` authorizes the current
admitted creator principal, validates exact live member incarnations and issues
a fresh ordinary capability for the current service/scope cookie. Old handles
remain stale; tombstones cannot be reacquired. Despawn still requires the real
Scene structural receipt before any durable deletion fact is published.

### Tier 2: Live Variant Inheritance & Dynamic Override Tracking (Deferred)

[ADR-093](../../adr/093-prefab-override-property-identity-and-delta-operations.md)
fixes the property/component identity and delta foundation used by this tier, and
[ADR-094](../../adr/094-prefab-nested-composition-and-variant-inheritance.md)
fixes nested-placement, single-parent variant and resolution semantics. Neither
decision moves the tier into the implemented baseline; delivery and UI remain
their owning work.

- **Prefab Variants**: A variant `.prefab` references exactly one immediate parent `AssetId` and
  stores only ADR-093 property/component deltas. V1 rejects multiple parents and hierarchy
  add/remove/reparent operations.
- **Combined Semantic Graph**: Multi-level variant chains (`Base -> VariantA -> VariantB`) and
  nested-placement edges are validated together for acyclicity and explicit bounds.
- **Live Editor Propagation**: When a base prefab is modified and saved, open variant documents,
  scenes referencing the prefab, and active viewport sessions update in real time.
- **Granular Override Management**: Deep per-property diffing, revert-to-prefab, and apply-to-prefab
  workflows in the Inspector panel.

### Stable Override Identity And Delta Algebra

Overrides address the exact source `AssetId`/revision, nested `LocalObjectId` scope,
target `LocalObjectId`, registered `ComponentTypeId`, persisted
`ComponentInstanceId` and typed `PropertyId` path. Built-in and project/package
components use the same schema registry. Display/localization/JSON/C++ names,
offsets, reflection/component order and collection indexes are never durable
identity.

Collections declare `Atomic`, `StableElements` or `CanonicalMap`. An unkeyed
sequence accepts only whole-property assignment. Granular element operations use a
persisted `CollectionElementId` or canonical typed map key and stable move anchors.

V1's closed operations are `AssignValue`, `InsertElement`, `RemoveElement`,
`MoveElement`, `AssignElementValue`, `AddComponent` and `RemoveComponent`. Revert
removes the corresponding record through an Editor command; it is not a serialized
operation. Hierarchy add/remove/reparent remains a separate decision and is rejected
by this algebra.

Records carry exact source/schema revision and canonical expected-value/component
digests. They sort canonically by object scope, local object, component type/
instance, property path, target class and operation rank. Duplicate/conflicting
same-layer operations fail rather than using serialized last-write-wins order.

Schema canonical bytes own equality. The comparison default is the exact effective
immediate source-layer value, not the current registry default or Inspector string.
Equal assignments are removed as redundant; added components store a complete
validated payload so later default changes cannot reinterpret them.

Source updates produce a detached deterministic three-way rebase candidate.
Simultaneous incompatible changes become explicit conflicts; missing/retyped/
unresolvable targets become losslessly preserved orphans. IDs retarget only through
registered ProjectVersion/schema migrations. Opening, saving or package unload
never guesses or drops records.

Apply, revert, conflict resolution, rebase and apply-to-prefab run through typed
document/application transactions with undo/history, revision, dirty-state and
atomic-save semantics. Inspector/file-watcher/serializer code does not mutate the
document or `.prefab` file directly.

### Nested Composition And Variant Resolution

[ADR-094](../../adr/094-prefab-nested-composition-and-variant-inheritance.md)
defines two and only two prefab semantic edges. A concrete prefab may own bounded
`NestedPlacement` edges, each identified by a unique persisted `LocalObjectId` slot.
A variant owns exactly one `VariantParent` edge and an ADR-093 override set. Resource
dependencies are not composition edges. Multiple inheritance, mixins, conditional
parents, construction scripts and V1 hierarchy add/remove/reparent deltas are
rejected.

Resolution uses one immutable Asset Registry snapshot. A concrete asset materializes
its authored objects, recursively resolves each nested source, applies the
placement-local override and mounts it at the placement slot. A variant resolves
its single immediate parent and then applies its delta. A scene instance resolves
its selected asset and applies its instance delta last. This recursive algorithm,
not serialized order, defines precedence and emits bounded per-object/property
provenance for the Editor.

The combined graph includes `NestedPlacement` and `VariantParent` edges and must be
acyclic even when a cycle crosses edge kinds. Variant paths are limited to 8 edges,
nested-placement paths to 16 edges and one concrete document to 256 direct nested
placements; existing expanded hierarchy/object/component/payload bounds still
apply. Validation, re-resolution and ADR-093 rebase produce detached candidates.
Cycle, revision, conflict, bound, cancellation or stale-snapshot failure publishes
nothing and preserves the previous document/projection.

Cook consumes the complete resolved candidate. Its dependency-aware key includes
edge kinds, placement IDs, reachable source revisions and override digests, then it
flattens the hierarchy. Packaged runtime does not traverse authoring inheritance or
composition graphs and never runs construction behavior to produce prefab data.

#### Preview Revision Evidence And Stale Publication

`PrefabResolutionRevision` retains the canonical reachable graph nodes (including
its root), source revisions, asset types and semantic edges alongside the pinned
registry/root context. Resolver candidates, identity maps and detached runtime
preview subtrees retain this owned evidence; source retirement never changes it.
A new registry revision alone does not invalidate an unrelated expansion. At an
owner publication boundary, `ValidateRevisionPublication` compares the reachable
graph and consumes the complete set of published asset IDs since capture. Ordinary
resource content publication must supply these IDs because Asset Registry records
do not carry resource digests. Missing notification history is not evidence of
synchronization: the owner must re-resolve rather than reuse that preview.

Shared SceneSource projection invalidation preserves authored instances and their old expanded
content for repair/display while marking affected entries stale with typed errors.
Staleness remains sticky until a fresh complete resolution replaces the entry.
Runtime conversion of retained projections checks authored placement equality,
complete instance coverage and current graph evidence before building a detached
scene definition. Any stale, malformed, unavailable or over-budget required entry
rejects the entire conversion and preserves the active scene. Packaged runtime
entity definitions still contain no paths or mutable prefab source state.

Migration: existing root/registry-only publication validation remains the strict
worker completion fence. Its callers must retain complete resolver-generated
revision evidence; manually assembled two-field revisions cannot establish selective
preview synchronization. Header ownership and target dependencies are unchanged;
the PrefabSceneExpansion public consumer exercises the extended contract.
SceneSource owns retained projection state and validation; Editor adapters pass
committed snapshot values to the same headless conversion. The additive retained
conversion API rejects stale evidence for cook and editor callers alike.

#### Asset Dependency Closure And Conflict Policy

`PrefabAssetDependencyClosure` is the owned, immutable handoff from prefab graph
resolution to scene/prefab cook composition. It is pinned to the exact Asset
Registry revision used by `PrefabDependencyGraphSnapshot` and contains the unique
transitive dependency set in ascending `AssetId` order. Each entry retains the
registry asset type and, for captured prefab sources, the exact source revision.
The requested roots are resolution inputs and are excluded from their own closure.

The closure builder may merge pre-existing scene/cook requirements, but validates
them against the same immutable registry publication first. Equal requirements
deduplicate. The same `AssetId` with another type or prefab source revision is an
explicit `DependencyConflict`; V1 never guesses, overwrites, or uses insertion
order as precedence. A stale registry/graph pairing, absent asset, invalid identity,
unsupported policy, or exceeded caller-owned capacity returns a typed failure and
publishes no partial result. This derived closure never mutates authored prefab
documents or the active runtime/cook generation.

`RuntimeDependencies()` is the source-free `RuntimeSceneDefinition` projection.
It retains canonical `AssetId`/type pairs for ordinary cooked resources and
pre-existing scene requirements, while excluding captured prefab-source nodes;
their source revisions remain closure evidence for cook keys and stale-result
rejection but never leak into the packaged runtime definition.

The implemented bounded create-from-selection transaction and its explicit unsupported
reference/codec cases are documented in [Create Prefab from Selection Subtree](../../guides/create-prefab-from-selection.md).
It composes existing source publication and canonical Scene/history owners; a failed
postcommit presentation refresh cannot undo authoritative publication.

### External Reference Boundary And Binding Slots

[ADR-096](../../adr/096-prefab-external-reference-and-binding-slot-contract.md)
permits only stable prefab-local object/component references, typed `AssetId`
references and references to declared binding slots. Direct serialized scene object
IDs, runtime `EntityRef`, ECS/component addresses, pointers, paths and name/tag
queries are invalid in prefab source, variants, overrides and cooked templates.

A concrete prefab may declare at most 64 stable `PrefabBindingSlotId` interfaces,
each typed as an external scene object or registered component and marked Required
or Optional. Variants inherit declarations unchanged. Bindings are separate from
ADR-093 overrides and spawn initialization values: they map one declared interface
to an external identity for one placement/spawn and have no default comparison,
apply/revert or property operation semantics.

Static scene instances bind slots to stable scene-authoring targets. Nested
placements may bind an inner slot to a containing prefab-local target or re-expose
it through an exactly compatible outer slot; they cannot capture a scene target.
Dynamic spawn requests carry bounded copied `EntityRef` bindings that are
revalidated for target scene, generation, component schema, uniqueness and required
coverage at owner-thread commit. Missing required or invalid supplied optional
bindings fail transactionally. Omitted optional slots become typed `Unbound` with no
search or fallback.

Create-from-selection classifies every known reference. Internal targets become
stable local references, assets retain `AssetId`, and every external/opaque crossing
is reported for explicit include, expose-slot or cancel action. The transaction
never silently nulls, copies or captures an external scene object.

---

## Identity, Hierarchy, And Asset Model

### Single Source of Identity

1. **Asset Registry Integration**: Prefabs are first-class assets. Every prefab is identified
   authoritatively by its 128-bit `AssetId` declared in its companion sidecar (`.prefab.meta`).
2. **Path Decoupling**: Project paths (`assets/prefabs/weapons/rifle.prefab`) are editor convenience
   hints. If a prefab is moved or renamed, references remain valid through `AssetId`.
3. **Project Versioning**: Prefab documents share the unified project schema versioning and
   automated migration framework (`docs/architecture/foundation/project-versioning-and-migration.md`).

### Hierarchy Addressing And Scoped Identity Composition

A prefab defines a self-contained hierarchy of authored objects. Identity rules across multiple instances and nested scopes are:

```cpp
namespace Horo::Prefab {
    /** @brief Persisted local slot identifying an authored object; not a vector index. */
    struct LocalObjectId {
        std::uint32_t value{0};
        [[nodiscard]] constexpr bool IsRoot() const noexcept { return value == 0; }
        [[nodiscard]] constexpr auto operator<=>(const LocalObjectId&) const noexcept = default;
    };

    /** @brief Reference to a prefab asset in authoring documents. */
    struct PrefabAssetReference {
        Assets::AssetId assetId;
        std::string pathHint; // Advisory authoring path
    };
}
```

- **Stable local slots**: Root slot zero is reserved. Surviving `LocalObjectId` values do not
  change when objects are reordered, inserted, or deleted; deleted slots are not reused while
  references may remain. Sparse authored slots are mapped to dense cooked table indices.
- **Tier 0 Authoring Expansion**: Generate deterministic candidate scene IDs with a fixed,
  versioned hash over canonical instance-scope/local-ID bytes. Each nested instance extends
  the scope with its owning local slot, distinguishing repeated nested references. Check all
  candidates against authored and expanded IDs before publication. A collision fails with
  `PrefabError::IdentityCollision`; a 64-bit hash does not guarantee uniqueness and never
  authorizes overwriting another object. Repeated expansion of unchanged input is stable.
- **Tier 1 Runtime Spawning**: Use the existing Scene Runtime `EntityId { index, generation }`
  allocator. Reused slots increment generation and retire rather than wrap. Public results
  carry scene-qualified `EntityRef { SceneRuntimeId, EntityId }`; no prefab-specific monotonic
  counter or hash replaces that identity model. Allocation remains owner-thread-only.

---

## Prefab Document Schema And Explicit Bounds

`PrefabHardLimits` is the single code authority for immutable engine safety ceilings.
Code that only needs those ceilings can include `Horo/Prefab/PrefabHardLimits.h`
through `HoroEngine::Prefab`. `Horo/Prefab/PrefabLimits.h` continues to provide
the ceilings and owns the declarations for project policy and expansion budgets.
Clients that use those policy types should include `PrefabLimits.h` directly.
`PrefabProjectPolicy` may lower the configurable subset, and
`PrefabLimitProfile::Create` validates and owns that policy before an operation starts.
No raw project setting is accepted by a Prefab operation.

| Bound family | Project-configurable policy | Engine hard ceiling |
|---|---|---:|
| source hierarchy / objects / components | yes | `16` / `256` / `64` |
| source / expanded / cooked payload bytes | yes, independently | `4 MiB` each |
| referenced assets / direct nested placements | yes | `256` / `256` |
| variant / nested graph depth | yes | `8` / `16` |
| override / conflict-or-orphan records | yes | `16,384` / `16,384` |
| property path / value / aggregate override bytes | yes | `32` / `1 MiB` / `16 MiB` |
| binding slots / uses / instance bindings | yes | `64` / `256` / `64` |
| runtime spawn lineage depth | yes | `8` including the target |
| object display-name bytes | no; hard safety only | `256` |

The canonical source reader also bounds the encoded UTF-8 JSON document at `32 MiB` and
limits JSON nesting to `32` containers. These are parser safety ceilings, independent from
the semantic source payload ceiling above.

### Canonical source representation

Tier 0 source uses one strict JSON representation whose root fields are
`projectVersion`, `assetId`, `objects`, optional `composition`, and `referencedAssets`.
`projectVersion` is the unified project version; there is no prefab-local schema counter.
`assetId` and every external reference are canonical sidecar-owned `AssetId` values, never
source paths. Object and placement identities are persisted local slots. Component envelopes
carry `instanceId`, `typeId`, `schemaVersion`, `encoding`, and a bounded `payload.bytes`
array; the admitted source encoding is `canonicalJson`, and the byte array is retained
verbatim when the owning provider is unavailable. Behavior fields use explicit typed value
tags. The parser rejects duplicate or unknown fields, malformed UTF-8, non-finite numbers,
unsupported project-version expectations, invalid hierarchy/composition, and every bound
violation before constructing the immutable document candidate. Serialization emits fixed
field order, parent-before-child hierarchy order, and stable identity order for references,
components, behaviors, fields, and placements, ending in one newline.

The expansion work limit is derived, not independently configured: checked arithmetic sums
the accepted object, object-component, dependency, direct-placement, graph-depth,
override-path, conflict-or-orphan and binding-use maxima. An operation-local `PrefabExpansionBudget`
charges work before performing it. Invalid policy returns `LimitProfileInvalid`; exhausting
an already valid captured budget returns `WorkBudgetExceeded` without consuming the failed
charge or publishing a partial candidate.

Required prefab expansion is transactional at the scene boundary. A failure in one placement
does not skip that placement, publish the successfully expanded placements, or replace a prior
runtime definition with a partial hierarchy. The failure retains the stable scene-local instance
identity and the complete source-asset chain used by the resolver. Broken editor projections are
repairable authoring views only; they are never runtime definitions and contain no mutable Prefab
state or source paths.

Limits apply to the fully expanded hierarchy as well as individual inputs: root depth is 1,
object count includes all nested expansions, and component count includes built-in, opaque,
and behavior components. Bound source, expanded, and cooked payload sizes independently;
validate incrementally before expansion exceeds allocation limits. Limits are enforced at
save/import/placement, at cook (no artifact on failure), and before runtime staging.

Runtime validates the artifact envelope and actual table offsets, lengths, alignment, parent
indices, component counts, and hierarchy; header counts alone are not trusted. A concrete source
requires exactly one root, unique local IDs, valid parents, and an acyclic connected hierarchy;
it may own nested placements but no variant parent. A variant owns no parallel object or placement
hierarchy and requires exactly one immediate parent. Invalid authored graphs return
`InvalidHierarchy`; malformed cooked encoding returns `CorruptedPayload`; well-formed over-limit
input returns the relevant bounds error. Combined nested/inheritance cycles return
`CyclicComposition` at authoring/cook time.

`PrefabDocument::Create` now requires a validated `PrefabLimitProfile`. This public-contract
change prevents a document from silently validating against defaults that differ from the
project snapshot. The only in-repository callers were Prefab document tests and were migrated
atomically. External callers migrate by resolving project policy once, retaining the returned
profile for the operation, and passing it with the candidate. There is no compatibility
overload or second default authority. Project JSON/UI persistence is application-owned and is
introduced separately; resolver, cook and spawn tickets consume the same profile when those
operations are implemented.

### Authoring Document Structure (`PrefabDocument`)

```cpp
struct PrefabObjectNode {
    LocalObjectId localId;
    std::optional<LocalObjectId> parentLocalId;
    std::string name;
    Vec3 localPosition{0.0f, 0.0f, 0.0f};
    Vec3 localScale{1.0f, 1.0f, 1.0f};
    Quat localRotation{Quat::Identity()};

    // Component payloads (typed built-in components + opaque custom payloads)
    std::optional<Runtime::MeshComponent> mesh;
    std::optional<Runtime::CameraComponent> camera;
    std::optional<Runtime::LightComponent> light;
    std::optional<Runtime::AudioSourceComponent> audioSource;
    std::vector<RawComponentPayload> customComponents;
    std::vector<Gameplay::BehaviorAttachmentDefinition> behaviors;
};

struct NestedPrefabPlacementV1 {
    LocalObjectId placementLocalId; // Persisted scope segment, never an array index
    std::optional<LocalObjectId> parentLocalId;
    Assets::AssetId sourcePrefab;
    PrefabSourceRevision authoredAgainst;
    Transform localRootTransform;
    PrefabOverrideSetV1 overrides;
};

struct PrefabVariantInheritanceV1 {
    Assets::AssetId immediateParent; // Exactly one parent for a variant
    PrefabSourceRevision authoredAgainst;
    PrefabOverrideSetV1 overrides;
};

struct PrefabDocument {
    HoroProjectVersion projectVersion; // Unified authoring version, not a prefab schema counter
    Assets::AssetId assetId;
    std::vector<PrefabObjectNode> objects; // concrete only; first node is root; IDs may be sparse
    std::vector<NestedPrefabPlacementV1> nestedPlacements; // concrete assets only
    std::optional<PrefabVariantInheritanceV1> variant; // variant assets only
    std::vector<PrefabBindingSlotDeclarationV1> bindingSlots; // concrete assets only
    std::vector<Assets::AssetId> referencedAssets;
};
```

---

## Runtime Cooked Prefab (`CookedPrefab`)

The Asset Pipeline cooks source `.prefab` files into immutable `CookedPrefab` artifacts.

### Cook Boundary And Artifact Roles

[ADR-095](../../adr/095-prefab-cook-boundary-and-artifact-model.md) separates four
representations. Project-owned `PrefabDocument` source is migrated before cook and
is not a runtime artifact. ADR-094's immutable `EffectivePrefabCandidateV1` is the
only nested/variant expansion result consumed by viewport, Scene Cook and Prefab
Cook; it is never edited, registered, packaged or loaded by runtime.

Scene Cook embeds static placements as ordinary entity/component definitions in
the cooked scene's `RuntimeSceneDefinition`. Prefab Cook emits a separate flat
`CookedPrefab` only for declared dynamic-spawn roots. Both invoke the same Prefab
resolver; neither generic Assets nor Scene Runtime re-expands the graph. AssetCook
owns bounded scheduling, cache validation, staging, deterministic manifests and
atomic generation publication, while the Prefab/Scene domains own semantic
resolution and their typed output schemas.

The dependency-aware key covers exact source and transitive revisions/digests,
ProjectVersion, package/schema/resolver revisions, semantic edges/placement IDs,
override digests, contribution/output/envelope versions, target/profile and—per
role—scene placement/conversion or dynamic-spawn format policy. Candidate failure,
cancellation, corruption, stale completion or publication failure leaves the prior
`current.json` and provider generation active.

Standard releases ship no raw `.prefab`, sidecar, effective candidate or editor
provenance. Static-only prefab content appears only in the cooked scene. A
`CookedPrefab` and its resource closure ship only when reachable from a declared
dynamic-spawn root. Developer source profiles may include sources explicitly, but
they never become runtime parsing authority.

The release Package stage uses `PreparePrefabReleaseContent` with the exact Cook
receipt and the frozen chunk plan. It verifies the expanded Scene and runtime
template envelopes against that generation, then writes their digests into the
bounded `horo.prefab.content` manifest extension alongside the archive digest.
Required resources must be available from the consuming chunk, the unique base
chunk or their transitive chunk dependencies. An unrelated optional chunk can
be unmounted independently, so its presence in the archive cannot satisfy a
required reference. Each dependency must mount no later than its consumer.
The release publisher verifies and promotes the staged bytes using the final
manifest.

Source `.prefab` files share `ProjectVersion` and its migration pipeline. Cooked blobs do **not**.
The header carries a distinct `cookedFormatVersion`. Runtime never migrates cooked bytes.
Prefab cooking preserves the Asset Pipeline's complete canonical versioned cache-key inputs:
asset identity/type, source and cooker-input metadata digests, effective settings/schema,
cooker contribution identity/version, typed target/profile, and artifact-envelope version.
Its dependency-aware extension also covers `ProjectVersion`, `cookedFormatVersion`, and
canonically ordered transitive dependency identities/artifact digests. Dependency-free
AST-001C `CacheKeyV1` rejects nested-prefab dependencies; Tier 1 requires the explicit
[dependency-aware cache extension](./asset-pipeline.md#incremental-cook-and-cache-reuse),
not an incompatible change to V1 or a parallel prefab-only cache.

Source migrations, dependency/target/settings changes, and cooker/format changes invalidate
output. `UnsupportedCookedVersion` fails the runtime operation; only authoring/build tools
recook and republish a compatible catalog/artifact. Runtime neither migrates nor recooks.
`CorruptedPayload` is a separate envelope, magic, digest, or structural validation failure.

Development hot reload activates a fully validated replacement generation. Later
spawns use its `CookedPrefab`; already spawned entities remain unchanged. Static
source changes produce a new cooked scene candidate and require the normal Scene
Runtime activation transaction. Asset reload never patches scene-owned entities or
falls back to source parsing.

### Binary Layout

The current HPFB3 contract is `Horo::Prefab::CookedPrefab` in
`Horo/Prefab/CookedPrefab.h`, owned by `HoroEngine::Prefab`. Construction and
decoding are bounded load-time operations with no registry discovery, source
resolution, I/O, provider callbacks, scene activation or backend selection.
`Create` validates a detached candidate and owns its canonical bytes; `Parse`
checks the expected catalog AssetId, format and payload integrity before decoding
and publishing a complete immutable value. Runtime provider lease/cache lifecycle
and scene-owned spawn transactions remain separate consumers of this schema.

The 64-byte `HPFB` header contains, in order: four magic bytes, a big-endian u32
`cookedFormatVersion` (currently 3), the 16 persistent AssetId bytes, big-endian
u32 object count, big-endian u32 payload byte count, and 32 SHA-256 digest bytes
computed over the **actual encoded payload**. The caller must supply the expected
template identity from its catalog. This integrity check is not authentication;
the verified Asset Pipeline generation remains the artifact trust authority.
Unsupported formats return `UnsupportedCookedVersion`; bad magic, identity,
length, digest, tags, truncation or noncanonical bytes reject the artifact. The
standard Asset Pipeline envelope may wrap these bytes and verifies its own
artifact identity/digest independently.

All payload collection/string/blob lengths are big-endian u32 values. Stable
member/property/binding IDs are big-endian u64 values; floating values preserve
IEEE-754 bits in network byte order. There is no native struct padding. The
payload consists of these five length-prefixed tables, followed by optional genuine
root source revision metadata, in order:

1. **Entities**, in parent-before-child order, root first: parent u32 (`UINT32_MAX`
   for the root), local translation xyz, quaternion xyzw, scale xyz (ten f32s),
   source AssetId and source digest, length-prefixed nested placement u32 scope,
   source-local object u32, and length-prefixed member occurrences. Source
   addresses are unique scoped identities, never paths. No display/editor data,
   source documents, variant graph or overrides are retained.
2. **Dependencies**, in strict unique ascending AssetId order: runtime AssetId,
   expected AssetTypeId text, exact cooked artifact SHA-256. Source-only prefab
   resolution dependencies are not runtime resource requirements.
3. **Bindings**, in strict unique ascending stable interface-ID order: nonzero
   u64 ID, required u8 boolean, component-type-present u8 boolean and optional
   registered ComponentTypeId text. Missing optional bindings become typed
   `Unbound` in the later spawn contract; this template captures no external
   scene object or runtime handle.
4. **References**, in strict unique owner/property order: owner entity u32, owner
   member u32, nonzero stable property u64, target u8 tag, then target slot(s).
   Tags 0/1/2/3 mean local entity/local member/asset dependency/binding declaration.
   A member target carries entity and member slots; other targets carry one u32.
   Every owner and target must exist before admission. Dense slots are template
   addresses, never runtime handles. Provider schema interpretation and required
   binding validation occur before the later scene-owned spawn publication.

5. **Initialization**, at most64 sorted stable IDs: exact behavior member/field,
   closed value kind, required flag and finite optional bounds. Initialization
   remains distinct from property/component deltas and external bindings.
6. **Root source revision**, a strict presence byte followed, when present, by
   canonical project version text and exact source SHA-256. The actual source
   cooker supplies the effective root revision. Procedural omission grants no
   durable Save provenance. This is separate from member source provenance,
   HPFB payload digest and the full outer AssetCook envelope digest.

Member tag 0 contains a stable component occurrence u64, ComponentTypeId text,
schema u32, payload encoding u8 and length-prefixed canonical component bytes.
Member tag 1 contains behavior occurrence u64, BehaviorTypeId text, schema u32,
enabled u8 boolean and length-prefixed typed fields. Each field contains name
text and a value tag: 0 monostate, 1 bool u8, 2 signed integer i64 bits, 3 f64,
4 text, 5 Vec2, 6 Vec3, 7 quaternion. Vector/quaternion fields contain f32 values.
Unknown member/value/reference tags and non-boolean u8 values fail closed.
Provider-owned component payloads retain their existing bounded serialization
contract; the Prefab codec never interprets component property offsets.

The captured `PrefabLimitProfile` bounds root-inclusive hierarchy depth, entity
count, members per entity, dependencies, binding declarations/reference uses,
source-scope depth and **encoded payload bytes** (excluding the fixed header).
Provider payload/field ceilings apply as well. Counts and byte lengths are checked
before allocation, every transform and typed numeric field must be finite, and
duplicate stable occurrences or fixups reject the complete candidate. Decoding
re-encodes the accepted typed value and requires exact byte equality, eliminating
trailing data and alternate representations. No partial value can escape failure.
All returned data/byte views borrow immutable value-owned storage. Replacing a
provider template cannot mutate an older retained value or already spawned scene
entities.

---

## Dynamic Runtime Spawning Contract

This contract conforms to [ADR-018](../../adr/018-command-registration-permissions-threading-and-packaged-build-policy.md)
and [ADR-010](../../adr/010-job-waiting-and-operation-store-ownership.md).
Spawn *commit* is
`CommandThreadPolicy::OwnerThreadNextFrame`. The main/editor thread never `Wait()`s a worker
for spawn completion.

```cpp
namespace Horo::Runtime {
    struct PrefabSpawnRequest {
        SceneRuntimeId targetScene;
        Assets::AssetId prefabAssetId;
        Transform spawnTransform;
        std::optional<EntityRef> parentEntity{std::nullopt};
        BoundedVector<PrefabRuntimeBindingV1> externalBindings;
        PrefabInitializationValuesV1 initialization;
    };

    struct SpawnedPrefabHandle {
        EntityRef rootEntity;
        std::vector<EntityRef> childEntities;
    };

    class SceneCommandBuffer {
    public:
        // Any thread. Enqueue only. Typed admission error or an OperationId.
        Result<OperationId, PrefabError> RequestSpawnPrefab(const PrefabSpawnRequest& request);
    };

    class SceneRuntimeAccess {
    public:
        // Internal owner-thread drain; resident assets and captured context required.
        Result<SpawnedPrefabHandle, PrefabError> SpawnPrefab(const PrefabSpawnRequest& request);
    };
}
```

`RequestSpawnPrefab` is the planned scene-bound gameplay admission seam; `SpawnPrefab` is
its internal owner-thread implementation. These are Tier 1 target contracts, not existing
SCN-001 APIs. The extension adds thread-safe admission without changing the thread affinity
of existing `SceneCommandBuffer::Create` / `Destroy`. Hierarchy staging uses the later ECS
contract; it must not bypass Scene Runtime's transactional structural publication.

Successful admission returns an `OperationId`; a closed/full queue or full operation store
returns `AdmissionRejected` without accepting work. The host-composed spawn coordinator
exclusively mutates the authoritative `OperationStore`. It captures owned request values,
target scene identity, cancellation, diagnostic/configuration context, and explicit lineage
before enqueue; workers do not retain borrowed scene/parent pointers. The internal access
facade is bound to this captured context for the drain; the public request struct does not
let callers manufacture or erase ancestry.

### Loaded vs not-yet-loaded

- Catalog miss completes the accepted operation with `AssetNotFound`.
- A catalogued non-resident template and its required dependencies load through the composed
  `AssetLoadService` / `IAssetProvider` path. Workers perform bounded, cancellation-aware I/O;
  they do not synchronously wait for another queued worker or owner-thread commit. Completion
  schedules an owner-thread continuation holding immutable asset leases. The coordinator
  projects progress and terminal results through the original `OperationId`.
- Direct internal `SpawnPrefab` without resident required assets returns `AssetNotLoaded` as
  a misuse diagnostic. Gameplay uses admission; it never polls that error.
- Owner-thread publication revalidates cancellation, target `SceneRuntimeId`, parent generation
  and scene membership, and pinned dependencies. Scene unload/replacement closes admission,
  cancels pending operations, and rejects late continuations with `Cancelled` or
  `SceneUnavailable`; stale/cross-scene parents return `InvalidParent`.

### Spawning Execution Sequence

```text
SceneCommandBuffer::RequestSpawnPrefab(request)     // any thread; bound context
  -> validate/copy context and lineage; reserve bounded operation/queue capacity
  -> reject admission or return OperationId; never mutate SceneRuntime
  -> coordinator resolves catalog and schedules required asset loads
  -> asset completion enqueues owner-thread continuation with immutable leases

SceneRuntimeAccess::SpawnPrefab(request)            // internal owner-thread drain
  -> validate inherited lineage, cancellation, scene and parent identity
  -> validate cooked version, actual payload digest, hierarchy, bounds, capacity
  -> STAGE: IDs, component data, behavior descriptors/storage (no behavior instances)
  -> staging failure: discard unpublished storage and handles; fail operation
  -> recheck cancellation and lifetime at CommitDeferredLifecycleChanges
  -> COMMIT: atomically publish the complete hierarchy and successful handle
  -> construct behaviors; OnCreate; OnEnable if enabled
  -> OnStart once after first enable, before the first eligible fixed update
```

`OwnerThreadNextFrame` is the dispatch classification. Structural publication uses Scene
Runtime's `CommitDeferredLifecycleChanges`; it is not an extra mutation phase in
`PreUpdate` / `DebugPhase`. Preparation may precede publication but never leaks candidate
handles or partial entities. Work submitted by lifecycle callbacks is eligible only in a
subsequent bounded drain batch. Host-configured queue count/byte and per-drain work budgets
prevent unbounded fan-out in a single frame.

Staging does not construct gameplay behavior instances, invoke hooks, or emit bus/network
side effects. Therefore rollback has no `OnDestroy` obligation. After structural commit,
construction/hook faults follow normal gameplay fault handling and do not retroactively
fail or roll back the successful structural spawn. Faulted behaviors do not start/update;
every constructed behavior receives `OnDestroy` exactly once during normal teardown.
Created-disabled behaviors still run `OnCreate` but defer `OnEnable` / `OnStart` until enabled.

A committed `PrefabInstance` maps each full `PrefabObjectAddress` to its issued
entity and immutable cooked source provenance. Each nested placement keeps its
own full address. The spawn owner reserves this map before queueing and binds
the exact deferred tokens from the Scene receipt. `ResolveMember` requires a
current view of the same Scene incarnation and validates both the root and the
requested entity generation.

`IPrefabPersistenceOwner::Lookup` carries the same evidence across durable
reconstruction. Host adapters supply verified recipe provenance parallel to the
live members in cooked order, with the live root first. Omit tombstones from
both vectors. Reacquisition validates complete, unique evidence against the
current Scene before returning a new `PrefabInstance`. Host adapters rebuild
against the revised lookup value layout and populate one provenance entry per
returned member. Save storage and transport remain outside this interface.

Commit and cancellation are serialized by the coordinator/owner-thread protocol: cancellation
accepted before publication leaves no entities; cancellation after publication does not undo
commit or change the successful spawn into a cancelled operation.
Terminal retirement releases the operation's unpublished template, token and
inventory reservations, even while a caller retains the terminal result. Scene
drains cancelled submissions at its structural safe point. The host closes
asset loaders before the shared job owner drains accepted work.

### Runtime spawn recursion

Cook flattens nested references; runtime does not recursively expand raw prefabs. Lifecycle
spawn chains still need protection across queues, frame boundaries, and asynchronous loads:

- Each accepted spawn carries immutable lineage ending in its target `AssetId`.
- Requests originating in `OnCreate`, initial `OnEnable` / `OnStart`, or their asynchronous
  continuations inherit that lineage through an explicitly bound command context. A caller
  cannot drop ancestry when submitting through that context. No global or thread-local stack
  is the authority, and the internal direct path must perform the same validation.
- Before appending the requested ID, a repeated ID fails with `SpawnRecursionDetected`;
  exceeding `MaximumRuntimeSpawnDepth` (8, including the new target) fails with
  `SpawnDepthExceeded`. This rejects both `A -> A` and delayed `A -> B -> A`.
- Independent later gameplay requests start new lineages, so repeated legitimate spawning
  remains supported. Child rejection does not roll back an already-committed parent.

---

## Preservation Of Unknown Project Components

To support modular gameplay packages and project-specific C++ plugins:

1. **Opaque Preservation Contract**:

   ```cpp
   struct RawComponentPayload {
       ComponentTypeId componentType;
       ComponentInstanceId componentInstance;
       std::uint32_t schemaVersion{1};
       std::vector<std::uint8_t> serializedBytes;
   };
   ```

2. **Editor Roundtrip**: If an authored prefab or scene contains custom component types unknown to
   the base editor binary, the data is preserved in `RawComponentPayload` verbatim. Saving, cloning,
   or expanding the prefab preserves these components without truncation.
3. **Runtime Spawning Safety**: If an unregistered component type is encountered during runtime
   spawn, the transaction aborts before publishing entities or invoking behavior lifecycle hooks.
   Staging discards unpublished storage (no gameplay behavior instance was constructed) and returns `PrefabError::ComponentTypeUnregistered`.

Unknown override records for that component preserve their stable component/property
envelope and original bounded canonical bytes as ADR-093 orphans. Package unload,
round-trip save or source rebase cannot translate them through display names or
discard them. Cook/runtime expansion remains blocked until the schema is available
and the records validate or an explicit transaction deletes them.

---

## Diagnostics And Error Model

Dynamic spawning and authoring expansion report structured, typed errors:

```cpp
enum class PrefabError : std::uint32_t {
    Success = 0,
    AssetNotFound,              // AssetId not registered in CookCatalog / AssetRegistry
    AssetNotLoaded,             // Direct owner-thread spawn while blob is not resident (misuse)
    UnsupportedCookedVersion,   // cookedFormatVersion not understood by this runtime
    CorruptedPayload,           // Checksum or magic header validation failed
    HierarchyDepthExceeded,     // Template exceeds MaximumPrefabHierarchyDepth (16)
    ObjectCountExceeded,        // Template exceeds MaximumPrefabObjectCount (256)
    PayloadTooLarge,            // Template exceeds MaximumPrefabPayloadBytes (4 MiB)
    CyclicReferenceDetected,    // Nested prefab inclusion contains a cycle (authoring/cook)
    CyclicComposition,          // Combined nested-placement/variant graph contains a cycle
    MissingPrefabSource,        // Semantic edge references no available source revision
    InvalidPlacement,           // Placement ID, parent, transform or scope is invalid
    MultipleVariantParents,     // Variant does not have exactly one immediate parent
    VariantDepthExceeded,       // More than 8 variant-parent edges in one path
    CompositionDepthExceeded,   // More than 16 nested-placement edges in one path
    CompositionEdgeLimitExceeded, // More than 256 direct placements in one concrete source
    SpawnRecursionDetected,     // Requested AssetId repeats in inherited spawn lineage
    SpawnDepthExceeded,         // Lineage exceeds MaximumRuntimeSpawnDepth
    AdmissionRejected,         // Queue/store capacity exhausted or admission closed
    Cancelled,                 // Cancellation accepted before structural commit
    SceneUnavailable,          // Captured target scene unloaded or replaced
    InvalidParent,             // Stale generation or parent outside target scene
    IdentityCollision,         // Deterministic authoring ID collides with another object
    InvalidHierarchy,          // Duplicate local IDs, invalid parents, roots, or graph
    ComponentCountExceeded,    // More than MaximumPrefabComponentsPerObject (64)
    EntityAllocationExhausted,  // Scene runtime ran out of available EntityIds
    ComponentTypeUnregistered, // Cooked template references an unavailable component type
    ComponentAllocationFailed, // Memory allocation failed for component pool
    InvalidReference,          // Unsupported or unresolved persisted reference class
    DuplicateOrConflictingOverride, // One layer contains competing semantic operations
    BindingSlotInvalid,        // Declaration/use/re-exposure schema is invalid
    RequiredBindingMissing,    // Required instance/spawn slot has no binding
    BindingTargetInvalid,      // Supplied target is stale, cross-scene or incompatible
    BindingLimitExceeded       // Declaration/use/instance-binding bound exceeded
};
```

### Validation Matrix

| Case Category | Test Scenario | Expected Outcome |
|---|---|---|
| **Valid** | Single-root prefab with mesh & transform | Expands/spawns correctly; root entity created |
| **Valid** | Multi-object hierarchy (depth 3, 5 objects) | Preserves relative transforms and child parenting |
| **Valid** | Dynamic spawn with enabled gameplay behavior | `OnCreate`, `OnEnable`, then `OnStart` before first eligible fixed update |
| **Boundary** | Maximum hierarchy depth (exactly 16) | Expansion and spawn succeed |
| **Boundary** | Maximum object count (exactly 256) | Allocation and instantiation succeed |
| **Boundary** | Empty overrides on placed instance | Inherits base template values completely |
| **Malformed** | Cycle detection (`A -> B -> A`) | Rejection with `PrefabError::CyclicReferenceDetected` |
| **Malformed** | Hierarchy depth > 16 or count > 256 | Rejection with boundary error diagnostic |
| **Malformed** | Corrupted magic header or truncated payload | Rejection with `PrefabError::CorruptedPayload` |
| **Lifecycle** | Spawn non-existent `AssetId` | Operation fails `AssetNotFound`; no scene leak; no poll |
| **Lifecycle** | Spawn catalogued but not-yet-loaded prefab | `OperationId` load-then-spawn; not a sync `AssetNotLoaded` |
| **Lifecycle** | `OnCreate` spawns the same `AssetId` | `SpawnRecursionDetected`; no extra entities |
| **Lifecycle** | Staging fails after some entities allocated | Discard staged handles; no `OnCreate` / no `OnDestroy` |
| **Lifecycle** | Cooked format newer than runtime | `UnsupportedCookedVersion`; not `CorruptedPayload` |
| **Lifecycle** | Unknown component in cooked template | Staging abort; no hooks; `ComponentTypeUnregistered` |
| **Lifecycle** | Scene destruction with active spawned entities | Cleanly tears down entities and behavior instances |
| **Malformed** | Authoring depth > 16 on save | Save rejected; `.prefab` not written |
| **Malformed** | Cook of over-limit prefab | Cook fails; no `CookedPrefab` artifact |
| **Identity** | Reorder/insert/delete authored objects | Surviving local IDs and overrides remain stable |
| **Identity** | Repeated nested instances or injected hash collision | Distinct scoped IDs; collision fails atomically with `IdentityCollision` |
| **Identity** | Reuse a destroyed runtime entity slot | Old generation and old scene references remain invalid |
| **Boundary** | Lineage depth 8 then 9 across queued frames | Depth 8 accepted; depth 9 returns `SpawnDepthExceeded` |
| **Boundary** | Expanded nested count/payload or component count exceeds limit | Reject incrementally before oversized allocation or publication |
| **Malformed** | Duplicate local IDs, missing parent, multiple roots | `InvalidHierarchy`; no authoring expansion published |
| **Malformed** | Tampered cooked bytes with unchanged source digest | Actual artifact payload digest fails; `CorruptedPayload` |
| **Lifecycle** | Delayed `A -> B -> A`, including asset-load continuation | `SpawnRecursionDetected`; rejected child publishes nothing |
| **Lifecycle** | Independent later spawn of A | Fresh lineage; legitimate repeat succeeds |
| **Lifecycle** | Spawn queue or operation store full | `AdmissionRejected`; no orphan operation or accepted work |
| **Lifecycle** | Cancel/unload/replace scene while asset loads | No late publication into destroyed or replacement scene |
| **Lifecycle** | Parent destroyed/reused while asset loads | `InvalidParent`; no attachment to replacement entity |
| **Lifecycle** | Created-disabled behavior | `OnCreate` runs; `OnEnable`/`OnStart` wait for first enable |
| **Lifecycle** | Post-commit behavior construction or hook fault | Structural spawn remains committed and reports the fault. New behavior instances roll back and their queued events are discarded, preserving earlier events. |
| **Cook** | Nested dependency, target, settings, or version changes | Full canonical cache key changes; no stale artifact reuse |
| **Identity** | Built-in/project component and property renamed or reordered | Stable IDs retain target; labels/offsets/order are irrelevant |
| **Identity** | Same component type appears twice on one object | Persisted `ComponentInstanceId` selects the exact occurrence |
| **Identity** | Source inserts before an overridden collection element | Stable element ID remains targeted; unkeyed numeric path is rejected |
| **Valid** | Assign/insert/remove/move/add-component/remove-component override | Canonical typed delta resolves in stable order |
| **Malformed** | Duplicate/conflicting operation targets in one layer | Reject; no last-write-wins or partial candidate |
| **Lifecycle** | Source and override change the same value incompatibly | Preserve explicit three-way conflict and original override bytes |
| **Lifecycle** | Source deletes/retypes target or package schema unloads | Preserve orphan/opaque record; cook blocked until explicit resolution |
| **Lifecycle** | Revert/rebase/apply-to-prefab fails or is cancelled | Document/source/override/history remain unchanged |
| **Valid** | Same variant is nested twice under distinct placement IDs | Two distinct scopes with identical inherited values and independent placement overrides |
| **Valid** | Base -> VariantA -> VariantB plus scene override | Oldest-to-newest variant precedence, then scene-instance override |
| **Boundary** | Variant depth 8 and nested-placement depth 16 | Exact bounds resolve and cook |
| **Malformed** | Variant depth 9, nested depth 17, or 257 direct placements | Typed graph limit; no candidate/artifact publication |
| **Malformed** | Nested A -> B plus variant parent B -> A | `CyclicComposition` with canonical edge path; prior projection remains active |
| **Malformed** | Variant has two parents or owns hierarchy deltas | Explicit rejection; no serialized-order merge or guessed topology |
| **Lifecycle** | Source changes during descendant re-resolution | Stale completion cannot replace newer registry/document snapshot |
| **Capability** | Construction callback could affect composition | Callback is never invoked; unsupported request is rejected |
| **Valid** | Local object/component and AssetId references | Stable identities resolve without path/index dependence |
| **Valid** | Required static/dynamic typed binding supplied | Conversion/spawn validates before atomic publication |
| **Valid** | Optional binding omitted | Canonical typed `Unbound`; no discovery or fallback |
| **Malformed** | Prefab stores scene ID, EntityRef, pointer, path or name query | `InvalidReference`; source/artifact rejected |
| **Malformed** | Missing required or invalid supplied optional binding | Transaction fails; no partial scene/entities/hooks |
| **Lifecycle** | Create-from-selection crosses boundary | Explicit include/expose/cancel report; no silent null/copy/capture |
| **Lifecycle** | Bound target is destroyed/reused | Typed unavailable/stale result; never retargeted |

---

## Project policy authoring (HORO-1087 / PFB-006.12)

The application-owned `HoroPrefabProjectSettings` bridge projects the canonical
Foundation configuration document `.horo/prefab.json` into an immutable
`PrefabLimitProfile`. Its single typed field registry covers all nineteen
existing lowerable project-policy members. Engine parser byte/depth safety and
object-name bytes remain fixed; derived expansion work is read-only and always
comes from `PrefabLimitProfile::Create`. Unknown keys, unsupported envelopes,
noninteger values, nonpositive/over-ceiling fields and value/set byte conflicts
reject admission. A missing module document uses declared defaults, preserving
existing projects without a migration write or another source-precedence engine.

`PrefabProjectSettingsSession` is the project-owned editing/document authority.
Settings modal drafts hold weak, exact-opening borrows and presentation text;
typed commands edit/reset/discard/save/reload against the immutable viewed draft
revision. Invalid numeric text remains a field finding, never a coerced value.
Both field-level and summary diagnostics are localized in English and Turkish.
Save uses the shared project mutation lease and exact Assets source identity,
native file lock and atomic publication protocol. Failure preserves accepted
policy and draft; post-rename durability uncertainty advances source identity
but keeps the document dirty. Dirty reload is rejected until explicit discard.
Modal cancellation discards transient policy edits. Project leave Save/Discard/
Stay includes settings state and fences delayed decisions to its draft revision.

Accepted publication is captured at new authoring/conversion operations. The
workspace invalidates source hierarchy/drop/thumbnail evidence at its owner
boundary, rebuilds source inspection with the accepted profile, and revalidates
open prefab documents without changing their authored bytes, saved/history
identities or active stages. An existing document that exceeds a lowered policy
remains inspectable and dirty, while subsequent edits/saves fail under the new
profile until explicit repair or policy adjustment. `PrefabDocument::ValidateLimits`
reuses canonical validation over borrowed immutable bytes, avoiding a payload copy
before a smaller policy can reject admission. Its additive public contract is
covered by the existing owning Prefab Authoring consumer target. Running operations and live
Scene/stage runtimes keep their captured policy; the Settings modal never
patches native runtime objects or queues an implicit runtime replacement.

Prefab Cook Host captures the same persisted project configuration under its
project lease. Existing explicit per-operation limits may lower that policy but
cannot raise it. The host key includes every effective field and the resolved
persisted configuration; final publication additionally fences the exact module
document bytes, including absence. Changed limits require canonical revalidation
and prevent stale cache reuse. Failure retains the previous complete cooked
generation. Runtime spawn consumes the profile explicitly supplied by its host;
this workflow does not rewrite an already running runtime's captured limits.

New Editor project Scene hosts capture accepted policy during composition only
when the host explicitly grants Prefab services, before native admission. The
project CLI resource capture passes the same typed policy through
`HeadlessSceneActivationInput`; this CLI path already requires an authoring
project root, including its cooked Scene selector. Generic headless/world
services consume only that typed input and never read `.horo` or discover a
backend. Packaged composition supplies its admitted policy explicitly; the
declared engine-default field preserves existing source callers, while invalid
explicit policies fail before backend construction rather than falling back.

`PrefabTemplateProvider::LimitProfile` exposes only its immutable captured
profile. Spawn service construction copies the runtime depth and instance
binding ceilings once; request admission checks them before allocating queued
work. Prepared-group submission also checks the captured lineage ceiling.
This corrects previously ineffective project fields and the old hardcoded depth
of sixteen: the canonical engine maximum is eight, with the target included,
and projects may lower it. Instance binding admission similarly honors the
configured ceiling instead of an unconditional sixty-four. Existing hosts keep
their captured values after project-file changes; newly composed hosts capture
the successor. Rebuild host and statically linked Prefab frontends together
because the private shared spawn-state layout changed; the public provider
getter is additive and the provider's public object layout is unchanged.

Migration is additive: existing projects without `.horo/prefab.json` retain the
same nineteen defaults. Headless settings/cook consumers link
`HoroEngine::PrefabProjectSettings`; generic `HoroEngine::Application` and
`HoroEngine::ProjectSettings` do not acquire Prefab dependencies. UI consumers
use the project session rather than persisting editor preferences or querying
files during draw. Explicit pure create-from-selection/thumbnail helpers retain
their default-profile compatibility overload for callers without project
context; real project composition passes an accepted profile.

## Bounded dependency and expansion inspection (HORO-1078 / PFB-008.3)

`HoroPrefabAuthoring` exclusively owns the additive `PrefabDebugSnapshot.h`
contract. `CapturePrefabDebugSnapshot` consumes an already immutable canonical
candidate plus optional detached override/provenance results. It performs no
owner query, lock, source I/O, provider callback, expansion, value encoding or
runtime/backend discovery. Hosts schedule explicit capture outside authoring and
simulation hot loops; normal Scene preparation captures at its existing fresh,
cached and worker conversion boundaries, never during draw or simulation update.

Each publication owns only stable AssetIds, revision evidence, scoped member and
property identities, semantic graph edges, component counts, override target/kind/
state and value origin. No document, candidate payload, component bytes, values,
names, source path, runtime handle or executable provider is retained. The class
exposes const spans and value getters and survives retirement of every input.
Existing typed `PrefabDiagnostics`, Observability, Build Output and source
navigation remain the failure/reporting authorities; this API adds inspection
data and no parallel logger, diagnostic identity or navigation authority.

The explicit capture ceiling is 4096 rows, with 64 rows by default. Canonical
nodes, edges, objects, override sections (value active/conflict/orphan, then
component active/conflict/orphan) and provenance retain deterministic prefixes.
Every section reports exact available/retained/omitted counts; a zero-row request
retains totals only. Arbitrary value/payload bytes and omitted records are never
traversed. Constructor-bounded type strings and fixed-size nested paths bound
row size; retained paths are additionally checked against captured policy.
Exact retained provenance targets must match a canonical source object. At most
256 object addresses are checked per retained provenance row. This projection
does not revalidate omitted caller-provided override content.

All three Scene preparation paths share one operation-local admission budget of
4096 retained rows and 64 capture attempts across all placements, independently
of the number of authored placements. Exhaustion sets `debugCaptureOmitted` on
later placements without allocating a snapshot. Rows include at most 512 bytes
of value storage plus bounded identity text (asserted by consumer regressions),
so retained row storage is at most 2 MiB, excluding allocator overhead; snapshot
headers are independently bounded to 64. Existing per-placement projection
metadata still scales with the authored placement count. Capture cancellation
and errors are retained separately in `debugCaptureFailure` and cannot replace
canonical expansion success, conflict/orphan errors or publication fences.

Budget inspection distinguishes configured ceilings from measured facts. The
snapshot reports the exact supplied project profile for source, graph,
expansion, override, cook and runtime limits, canonical parser byte/depth hard
ceilings and the derived expansion-work ceiling. Observations are exact graph,
expanded-object, override and provenance cardinalities and retained per-object
component counts. Parser consumed bytes/depth, consumed expansion work, cooked
bytes and runtime usage are not measured by these inputs and are not fabricated.
This delivery introduces no parser/cook/runtime instrumentation hook.

Migration: existing canonical conversion calls remain source-compatible. Scene
projections append optional immutable inspection evidence, a distinct capture
failure and explicit omission flag. Inspection consumers can retain/copy just
the debug snapshot and release the larger Scene/source projection; publication
continues to validate original source/schema evidence. Existing errors use the
canonical diagnostic codes and existing Build Output/source-navigation adapters.

## Related Documents

- [ADR-017: Prefab Role, Ownership and Capability-Tier Decision](../../adr/017-prefab-role-ownership-and-capability-tiers.md)
- [ADR-093: Prefab Override Property Identity and Delta Operations](../../adr/093-prefab-override-property-identity-and-delta-operations.md)
- [ADR-094: Prefab Nested Composition and Variant Inheritance](../../adr/094-prefab-nested-composition-and-variant-inheritance.md)
- [ADR-095: Prefab Cook Boundary and Artifact Model](../../adr/095-prefab-cook-boundary-and-artifact-model.md)
- [ADR-096: Prefab External Reference and Binding Slot Contract](../../adr/096-prefab-external-reference-and-binding-slot-contract.md)
- [ADR-018: Command Registration, Permissions, Threading and Packaged-Build Policy](../../adr/018-command-registration-permissions-threading-and-packaged-build-policy.md)
- [ADR-010: Job Waiting and Operation Store Ownership](../../adr/010-job-waiting-and-operation-store-ownership.md)
- [Scene Runtime Architecture](./scene-runtime.md)
- [Asset Pipeline Architecture](./asset-pipeline.md)
- [Gameplay Behavior Authoring](../extensions/gameplay-behavior-authoring.md)
- [Project Versioning and Migration](../foundation/project-versioning-and-migration.md)
- [Editor Document Model](../editor/editor-document-model.md)

## Headless Scene Hierarchy Handoff

`HoroEngine::PrefabSceneExpansion` owns the load/cook-time transformation from an
immutable `EffectivePrefabCandidate` and its collision-checked, revision-matched
`PrefabSceneIdentityMap` into a complete `ExpandedPrefabSceneSubtree` of typed
`RuntimeEntityDefinition` values. It depends on Prefab Authoring and Runtime Scene;
neither Runtime Scene nor Prefab Authoring depends on this bridge or an editor.
The new public header belongs exclusively to this target. Headless consumers link
this target; existing Editor conversion delegates to the same transformation.

Schema adapters supply exactly one inert typed component projection per stable
expanded object key. Projection order is irrelevant; missing, duplicate, foreign,
invalid or excessive projections fail before a subtree is returned. Existing
Editor schema adapters retain their accepted types and unsupported-type errors.
Provider lookup, component schema interpretation and mutable authoring state stay
outside the hierarchy bridge. Adapters must preserve source payload semantics;
there are no callbacks, service discovery, I/O or component lifecycle hooks.

The bridge preserves resolver sibling order, remapped parent identities, authored
child transforms and typed payloads. It composes placement transforms only onto
the outer root, and rechecks complete root-inclusive hierarchy depth, object and
component counts, dynamic output payload bytes and derived work against the
captured policy before copying bounded output. A smaller conversion policy is
honored even when source resolution used larger limits. The immutable output
retains its pinned revision and survives retirement of the resolver or registry.
Publication still requires the existing source revision fence.

The subtree is detached. Only the containing `SceneDefinitionBuilder` may admit
its external scene parent, validate aggregate component references and publish the
complete scene after every required placement succeeds. Conversion failure leaves
both authored references and any previously activated runtime definition intact.
This introduces an additive headless API; existing editor conversion callers and
component payload schemas require no migration.

## Implemented instance AssignValue contract (HORO-1028 / PFB-003.2)

`PrefabValueOverrideTypes.h` owns value-only instance deltas. `PrefabValueOverrides.h`
owns bounded schema capture, canonical encoding, detached resolution and semantic
edit preparation. `HoroPrefabOverrideModel` exposes these source-model values without
requiring authoring services; `HoroPrefabAuthoring` owns the executable operations.
`HoroPrefabAuthoring` uses `HoroProjectVersion` for canonical project version
parsing and formatting. Application lifecycle and signing remain outside the
prefab authoring, scene source, and scene document targets.
`PrefabSourceRevision` moved to its own model header. Existing callers including
`PrefabDocument.h` continue to see the same type and representation.

A property schema explicitly associates an existing `PrefabPropertyId` with its
registered stable component payload property ID. The snapshot copies all validation
metadata and creation defaults and hashes that complete metadata. It retains no
provider callback, registry pointer or executable module. Creation defaults remain
separate inspection evidence; an absent source property is never filled from a
future registry default. Assignment applies only to an existing exact property.
The source value remains authoritative for redundant assignment comparison.

`PreparePrefabValueEdit` produces a detached owned result. The synchronous `SceneDocumentPrefabValueCommands` adapter borrows the existing
`SceneDocument` and `EditorHistory`; it owns no additional state or history. Its
`EditScenePrefabValueCommand` fences document revision, complete registry/reachable-source revision and schema
identity plus the successful-load replacement epoch before preparing one semantic history entry.
The owner-local epoch increments only after successful canonical load validation;
failed loads preserve it. Pending value commands and value-history entries from a
replaced opening reject even when revision, state and instance IDs repeat. Assignment, revert and rebase
publish once; validation, allocation failure and cancellation leave content,
revision, state and history unchanged. Undo/redo prepare the owned value and result
before moving history. Revert removes the selected normal/conflict/orphan record;
undo restores its exact intent and source/schema evidence. Apply-to-source remains
the distinct multi-document operation defined by ADR-093, not an implicit side
effect of instance assignment.

Source changes use exact canonical value preconditions. Unchanged values retain the
assignment, a new source equal to the assigned value removes the redundant record,
and incompatible edits preserve an explicit conflict. Missing targets or unavailable
or changed schemas preserve owned orphan records with their original source/schema
context. No display-name, offset, index or closest-name retargeting occurs. Unresolved
records remain serializable but cannot produce a runtime candidate.

Scene schema 1 appends the optional `valueOverrides` field to a prefab placement.
It stores the bounded canonical schema-1 override envelope as a UTF-8 JSON string,
so the override wire has one canonical authority independent of outer Scene JSON
field ordering. Old placements omit this field and keep their existing wire bytes.
Decoding validates the envelope and requires its source asset to match the placement;
loading a document validates it again. No arbitrary property map becomes authoring
state. Unknown operation/envelope versions reject admission without modifying the
input rather than executing or discarding unknown intent.

Existing editor document/preview conversion adapters forward the same explicit
schema snapshot to the shared headless implementation; they do not discover a
provider or define another resolver.

Fresh, cached and owned-worker Scene conversion resolve instance values after the
source-only expansion cache. The cache rejects modified candidates. Effective
candidates carry an exact override-envelope commitment, and retained conversion
checks it along with current schema identity and ordinary source evidence. Workers
copy optional immutable schema metadata, and completion rejects schema retirement or
replacement. Runtime definitions contain only resolved component/transform values,
never source override records, conflicts or schema service pointers.

Migration: value-edit callers construct `SceneDocumentPrefabValueCommands` with
their existing document/history pair and call its typed `Execute`; ordinary
commands and Undo/Redo continue through `SceneDocumentCommandExecutor`. Cached
conversion callers pass `ScenePrefabCachedConversionOptions{cancellation, schemas}`
for explicit cancellation/schema context. Existing six-argument cached conversion
calls retain their defaults. Other callers remain source compatible through
appended/defaulted fields and optional schema arguments. Callers resolving property overrides must
explicitly supply the owned schema snapshot to conversion and retained publication;
omitting it produces typed repairable unavailability. Transform-only overrides need
no project schema. No SDK ABI or native capability layout changes in this delivery.

## Workspace hierarchy projection and source navigation

The HORO-1059 workspace adapter retains the existing ScenePrefabProjection and
source resolver as its sole expansion authority. A root selection names the
Scene-owned PrefabInstanceId; a member selection retains ExpandedPrefabObjectKey
and owning source AssetId. Ordinary SceneObject IDs and presentation row aliases
are not interchangeable. The normal PrefabSceneIdentityMap remains the only
source-to-Scene remapping authority.

Source capture is explicit host work under the cooperative Project lease, using
selected source/sidecar reads and the original registry publication. The generic
project query capability retains its independent 1 MiB budget. Draw consumes an
immutable bounded cache; it neither reads source nor constructs providers.
Failed refresh retains stale source evidence for inspection and repair. Mutation
intents are fenced by workspace incarnation, never-reused cache publication,
Scene replacement epoch and document revision, then delegated to the existing SceneDocument Prefab commands/history.
Expanded members never gain ordinary reparent/delete authority through a panel.

The non-installed HoroPrefabHierarchyInternal interface stages exactly the
projection, command and source-capture headers. HoroEditorPrefabHierarchy owns
the projection and command validation. EditorServices owns host capture, and Gui
owns presentation and command routing. The `editor-prefab-hierarchy` build
profile composes the projection and, when tests are enabled, the authoritative
Scene Document fixture. It can be configured independently of the Editor Core
aggregate and graphical host.
Projection readers can include `Horo/Scene/ScenePrefabProjectionModel.h` and
link `HoroEngine::ScenePrefabProjectionModel` for detached results and their
status queries. Callers that resolve or invalidate a projection continue to use
`Horo/Scene/ScenePrefabProjection.h` and link `HoroEngine::ScenePrefabProjection`.
The original header and CMake target continue to expose the model transitively.
Named include guards preserve single definitions when target-private source and
staged paths meet in tests. The additive Assets CaptureSelected factory does not
replace the authoritative Asset Registry or narrow canonical Prefab source limits.
See [Prefab hierarchy](../../guides/prefab-hierarchy.md) for migration, finite
capture limits, lifecycle policy and the distinction between cooperative drift
checks and an OS atomic filesystem snapshot.

## Application-owned cooked template composition

`HoroEditorSceneProductHost` and `HoroNetworkProductHost` are application
composition roots. They explicitly own the cooked template provider and the
AI Scene integration for each exact Scene lifetime, alongside the existing
Physics and Gameplay participants. The editor host directly links
`HoroAISceneIntegration`, `HoroPrefabRuntime` and `HoroSceneRuntimeConversion`;
the network/headless host also directly links `HoroAISceneIntegration`. These
edges compose peer services at the host boundary, without adding dependencies
from Scene Runtime to Prefab, AI or Gameplay.

`HoroRuntimeSceneDefinition` owns the inert built-in component identity and count metadata
in `BuiltinSceneComponents.h`. Link `HoroEngine::PrefabComponentProjection` for the
bounded canonical adapter in `PrefabComponentProjection.h`. This lets the Navigation
Inspector decode detached prefab fields without building Scene service publication,
Save storage, or whole-scene conversion. Existing conversion consumers receive the
adapter through `HoroEngine::SceneRuntimeConversion`. The application supplies the
adapter to runtime prefab spawning. Prefab Runtime receives the codec from that host
and works with the supplied payload bytes. Unsupported native component
representations fail explicitly, and unknown project-owned payloads retain their
registered component identity and complete bytes.

The host registers all required structural participants before Scene startup.
Scene remains the sole publisher of the complete group: failed Physics, AI or
Gameplay preparation rolls back unpublished candidates and preserves resident
state. Provider cancellation and admission close before Scene teardown; Scene
drains its owners before host AI shutdown and native module retirement. Owned
providers and borrowed providers obey the same exact Scene identity fences.
Public-header consumers and real multi-owner rollback/lifecycle tests qualify
the two narrow headers and the application composition.

The AI owner resolves controller, decision and blackboard bindings before the
structural transaction publishes. Strict gameplay hosts reject a missing
controller descriptor with the whole candidate still detached. Editor preview
and prefab authoring can explicitly select
`AiMissingControllerPolicy::PreserveInactive`. A well-formed unresolved
controller then publishes as a degraded AI record with its authored fields
preserved. The degraded record has no blackboard, task admission or execution
capability. Malformed and incompatible bindings still reject the transaction.

Despawn revokes the actor's AI lifetime and dependent decision reservations at
the aggregate fence. After publication the AI owner unregisters its scheduler
entry, cancels owned work and tears down blackboard reads and observers. Resident
agents outside the destroyed group retain their generations and state.
Host-owned optional work captures the exact agent lifetime through
`AiRuntimeCapability::CaptureAgentLifetime`. Captured Perception endpoints
exclude revoked listeners and sources even before the next spatial publication.
EQS observes revocation before another provider poll. A configured Navigation
agent lifecycle removes its registration and retires its query at the next
Navigation owner reconciliation. These scopes retain no Scene or provider
borrow. A host still supplies the actual Perception and Navigation descriptors
and owners.

In a configured authoritative headless world, controller endpoint declarations
are validated against the host's immutable Perception registry before the Scene
commits. The AI owner stages the complete endpoint population with AI records
and preserves authored source data. The host may publish these registrations
through the existing spatial owner using explicit global position evidence.
Absent required controller endpoint metadata or an unavailable host position
authority stops activation. A missing position in a later capture preserves the
previous spatial publication, with exact agent lifetime revocation still
excluding retired endpoints.

The authoritative Scene host also supplies absolute positions for prospective
prefab endpoints during structural preparation. The AI participant combines
those positions with the retained resident sample, then validates and prepares
the entire spatial snapshot before the Scene publishes. Missing prospective
authority or a later owner rejection preserves the prior Scene, AI and spatial
publications. Despawn can retire the endpoints without another position capture.

An application that already owns an authoritative Navigation world can install
the Navigation Scene activation participant and its structural agent participant
on the same Scene service. Enabled prefab agent components require the exact
active grounded-query world and host admission of their authored profile and
filter. The registry prepares additions and retirements privately, then publishes
them at the structural fence with the Scene. Despawn invalidates the exact logical
Navigation handle even when its world is paused or unloaded. The same fence
abandons path reservations associated with the retiring registration. Provider
jobs retain their leases until terminal, and movement owners reconcile through
the normal Navigation owner phase.
Prefab topology changes still require a separate topology transaction and are
rejected before Scene publication.

Host implementations should rebuild against `SceneStructuralParticipantContractVersion`
5 and account for the new `SceneStructuralOwner::Navigation` category in owner
dispatch. The application supplies the Navigation world, coordinator and catalog
admission.

### Selection Physics endpoint codec domain

Selection creation rewrites internal collider and constraint body endpoints into
the established prefab-local object domain, preserving body slots and reserved
root zero. The shared component codec uses a non-installed, narrow PhysicsModel
validation interface to distinguish Scene from PrefabLocal identity admission.
PhysicsModel remains the single field-validation owner; existing public validation
and ordinary Scene decoding retain nonzero Scene identity requirements. No
sentinel substitution, new persistent binding algebra, or runtime handle is added.
Source conversion resolves locals through the canonical occurrence identity map
before Scene definition admission. Cooked hosts retain local endpoints only until
exact source-provenance resolution produces typed group body fixups; Runtime Scene
resolves those fixups against candidate entities before Physics binding.

## Bounded pipeline observations (HORO-1077 / PFB-008.2)

Application composition registers Prefab metric handles once after process Telemetry
startup. Numeric prebound handles are copied explicitly through source capture,
immutable resolver/candidate evidence, cache requests, cook requests and runtime
providers. They own no host/service pointer and are excluded from canonical bytes,
source revisions, cook settings and cache-key equality. Legacy callers default to
observation off; source-compatible API additions carry the explicit configuration.

Eight closed phases and four terminal outcomes produce at most 32 operation series.
Separate fixed count/byte, duration and cache vocabularies prevent identities, paths,
component types, display names or arbitrary errors from becoming metric dimensions.
Graph node/edge and bounded item sizes come from actual model outputs. External
cache hits/misses exclude internal store deduplication; eviction/rejection report
actual bounded storage behavior. Each canonical measured boundary is an attempt,
so a cook may include separately measured graph, resolve, expansion and template
work. Observations are never used to decide an engine result or publication.

Disabled/stale operation construction performs no clock, string, span or MDC work.
Process policy controls Core counters and Detailed durations/logical span events.
Spans retain only canonical numeric operation lineage and use the existing Telemetry
SpanRecord envelope with empty context/fields. Runtime spawn prepares its span at
admission and completes once from actual Scene receipt/failure/cancellation/shutdown;
normal empty Advance polls add no instrumentation work. Generation-scoped ingestion
uses one captured canonical Telemetry state, preventing retired operations from
publishing into a restarted runtime. Allocation, filtering, queue loss and retired
handles suppress observations while preserving authoritative behavior.

These are logical operation events, not proof of an implemented CPU/GPU profiler
capture backend. See [Prefab metrics](../../guides/prefab-metrics.md) for ownership,
series bounds, integration and focused validation.

### Dependency-local incremental cook identity

`PrefabSceneCookHost` retains the whole immutable source/sidecar capture and project,
package, policy and provider publication fences through generation publication.
Cache reuse is a separate decision: each scene or explicit runtime template commits
its own canonical source closure, including nested placements, variant parents,
declared resource dependencies and the component/behavior descriptors used by
direct members and layer-added components. The selected prefab override schema
revision contributes to branches that carry typed property or topology intent.
The full override schema revision remains part of the host freshness fence.
The scene definition revision derives from that same local closure. Source paths,
registry publication counters and unrelated selected template roots do not alter
semantic keys. Target, format, selected producer/tool settings and project-wide
compatibility/package/policy settings remain inputs.

Resource strategies must explicitly declare their complete source dependencies
through `ICookerStrategy::InputDependencies` before the host schedules output. An
empty vector means a source-only producer; an absent declaration is unsupported
for dependency-local cooking. The bounded iterative traversal rejects missing
sources, cycles, unsupported scene conversion contexts and exhausted work before
output. Strategies must not read undisclosed paths or mutable registries. Output
dependencies are checked against the admitted closure. Built-in mesh, material,
audio and collision producers are source-only; UI style uses its admitted document
references. Native collision importers already forbid opening paths.

Generic Assets cooks retain their complete captured-input identity unless a domain
producer supplies an `AssetCookKeyProjection` tied to the exact immutable capture.
The projection canonicalizes actual source/sidecar pairs; the domain producer owns
closure completeness. Dependent template keys include only verified candidate
resource envelopes belonging to that template's closure. Publication still uses the
existing joined staging and atomic selector authority: cancellation, stale capture,
corrupt cache, failed reload or failed selector publication retains the prior valid
generation. This does not extend the authored nested/variant forms beyond the
currently admitted source contracts or claim completion of their separate tickets.

### Immutable value inspection and preview currentness (HORO-1035)

`PrefabValueSnapshot` is a bounded read-only projection of the existing canonical
value/component resolution, not another mutation authority. It owns typed values,
defaults, actual composition lineage and preserved conflict/orphan/component intent.
Canonical variant and nested application entry points capture outer-to-inner origin
steps; source identities and presentation labels never infer a value's origin.
Scene-instance application retains that lineage and marks removed component values
as source-only evidence. Unregistered properties remain explicit opaque evidence.

Snapshot source/schema/delta proofs include actual canonical source commitments.
An absent delta is distinct from an empty authored envelope. Entry/byte ceilings
retain deterministic prefixes with truthful total coverage, including zero-budget
captures. Scene inspection shares a separate 4096-row/4-MiB budget and never changes
otherwise-valid source-only expansion when optional inspection is unavailable.
Existing authored override failures and publication fences remain authoritative.

Preview provider revision capture runs on the existing worker before cache lookup,
and the same proof is used for generation and revalidation before cached/fresh image
delivery. Required unavailable revisions are typed failures. Prefab proof commits
source closure, schema, delta and owner publication; callbacks read only owned
immutable captures. The owner retains final generation/schema invalidation before
display and cancels/requeues stale work, including ready cards. This does not claim
an atomic filesystem/display snapshot. See [value snapshot contracts and API
migration](../../guides/prefab-value-snapshots.md).
