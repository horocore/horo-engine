# Multiplayer Replication Architecture

## Purpose

This document defines Horo Engine's server-authoritative replication ownership,
schema and `FieldId` identity, runtime roles, capture/transmit/apply flow, object
lifecycle, compatibility, RPC/input boundary, prediction seam, interest management,
dedicated-server composition and transport integration.

## Core Decisions

- The authority server is the only network role that publishes canonical gameplay
  state. Clients submit typed inputs/commands; they do not write server state.
- Gameplay/component owners declare stable schemas, codecs and capture/apply
  adapters. Scene/Gameplay retain canonical values and mutation safe points.
- `NetworkRuntime` owns registry snapshots, network object identity, capture
  orchestration, baselines, interest, wire encoding, routing and validated apply
  commands—not gameplay state.
- Wire fields use stable numeric `FieldId` values scoped by stable schema IDs and
  explicit versions. Property paths, member names, offsets and native layouts are
  presentation/implementation details only.
- Standalone, authority-server, autonomous-client and simulated-client roles are
  explicit world/session capabilities. Process locality, possession and input
  devices never grant authority.
- [ADR-149](../../adr/149-destruction-persistence-replication-streaming-and-authority.md)
  specializes this split for destruction. The server captures exact content/revision/
  seed/chunk/support state through the DFR adapter, while Physics separately contributes
  paired active-chunk motion. Clients validate and stage snapshots/deltas for the DFR
  owner safe point; network threads, local contacts and predicted cosmetics never commit
  canonical fracture state. Late join publishes one compatible snapshot root before
  contiguous deltas and never replays historical presentation events.
- Only ADR-098 `Active` sessions reach replication/RPC dispatch.
- Automatic ECS-memory and generic event-bus replication are prohibited.
- ADR-102 host plans map standalone/client/listen/dedicated modes to finite world
  roles before publication. Gameplay receives only a generation-scoped role view;
  process globals and same-process locality never expose authority.

## Ownership Boundary

| Responsibility | Owner |
|---|---|
| Field meaning, schema/field IDs, codec, bounds and capture/apply adapters | Declaring gameplay/component module |
| Canonical values, entity/component lifetime and mutation safe points | Scene/Gameplay owner |
| Registry generation, network IDs, snapshots, baselines, interest, encoding, routing and receive validation | `NetworkRuntime` |
| Protected message movement and connection lifecycle | `INetworkTransport` |
| Role/trust/session composition | Host and ADR-098 admission policy |

Declarations are inert metadata until host composition validates and publishes one
immutable registry generation. Descriptors cannot register globally, inspect live
objects, find a service locator or mutate state during construction.

## Execution Roles and Authority

On authenticated mode startup and travel, the composition asks the selected
authority Scene service for its declared authored object and schema bindings
after Scene, Physics, and Gameplay activation. The configured headless adapter
resolves those stable Scene object identities against the exact committed Scene
and checks each schema against the installed module's immutable descriptor
snapshot and the role-specific admitted schema subset. The project host uses
the network policy captured with the selected Scene's project root. It discovers
an authored object through an enabled behavior or serialized component whose
typed owner registered an admitted schema. Disabled behaviors, unregistered
components, service schemas, and dynamic Prefab members do not declare an
authored network object. An entity with multiple matching owner occurrences
is rejected because a mapping currently carries one schema. An embedding
host can supply an explicit binding list through the same transaction.

Capture the authored inventory through a lease for the current mapping revision.
A lease retained across retirement may still describe a live Scene, but its
earlier inventory cannot seed another client.

The authority world assigns the initial slots in stable authored object order
and stages the complete mapping privately. The normal lifecycle safe point
publishes the mapping with its world role. Duplicate or stale bindings and
activation cancellation discard the candidate without replacing the old world.
An authored object identity is retained as provenance. Clients do not derive
network identities from local object order and require the authenticated
initial state synchronization path for receiving mappings.

A complete initial inventory has strictly increasing object slots. The manifest
producer and inbox reject repeated slots even across object generations. A
rejected record cannot spend the remaining receive budget or publish a partial
ownership set.

The initial field snapshot uses a reliable Control manifest followed by
contiguous record segments. The manifest declares the authoritative tick,
record count, and total wire bytes. The inbox checks the authenticated
connection, world session, and authority epoch on every frame. It retains
bounded bytes in canonical object order and hands the full snapshot to the
field decoder once. At the structural safe point, `ApplyCompleted` verifies
that the receiving apply owner has the same peer, world, and recipient.
The decoded records must match their segment identities and the manifest
tick. Validation, cancellation, or a rejected owner transaction discards
the batch before any Scene value is published.

The version 2 initial stream also carries one authority-issued ownership
revision and an optional autonomous owner per object. Every segment of that
record must repeat the same ownership facts. `PrepareReceiver` receives
those facts after complete receipt and structural reconstruction. It
derives each object role against the exact local peer through
`ProjectInitialReplicationRole` and keeps the binding detached until the
same owner transaction commits the fields and ownership. An autonomous
client world may receive both owned and simulated objects. A simulated
client world cannot accept an autonomous object grant. The host can read
the committed initial fact through `InitialClientOwnership` while the exact
Scene, session, and object remain live. Future ownership transitions use
the live role owner. Rebuild configured host adapters for the updated
receiver callback and use the same stream revision on both peers.

Hosts enable this path with `NetworkWorldBindingPolicy::initialState`, a
distinct required handshake feature and Control message, and a live
`INetworkInitialStateHost` adapter. The configured lane shares the world,
authored inventory, and Prefab outbox. It starts a field snapshot only after
the matching structural inventory is sent and defers subsequent Prefab
changes while that snapshot is in flight. The receiving owner waits for
the complete committed object count, including Prefab reconstruction that
can outlive receipt of its lifecycle message. At the structural safe point
the apply transaction still verifies every exact object identity. Only a successful apply issues a
receipt for that world session, authority epoch, and tick. Normal traffic
is admitted after the matching receipt. A valid early packet consumes its
lane sequence without invoking gameplay or extending the peer lifetime.
Build native consumers again for the extended policy and phase interfaces.

For a configured headless authority with a secured transport, the host may
select public Scene transforms for an exact committed Scene asset. Its
explicit role authority resolves the accepted connection and principal to
one gameplay peer, negotiated descriptor generation, and the complete
object ownership inventory. The same initial-state adapter is retained by
world binding and the secure transport. A new structural revision stays
pending until the next committed fixed observation. Existing client
recipient and apply grants continue through the configured client owner.

An explicitly configured replica Scene can also select the registered
transform projection and a host grant for the descriptor generation
negotiated with its authenticated server. It reuses the installed
serializer lease and the complete reconstructed Scene mapping. The Scene
service publishes decoded transforms synchronously at its live structural
safe point. The initial ownership and receipt become eligible only after
this transaction succeeds. Rebuild native consumers against the additive
Scene apply owner factory. The direct Scene apply factory remains supported.

`CaptureReplicationAuthoredScene` extracts an ordered inventory of exact
authority identities and stable Scene provenance. It omits process-local
entity handles and dynamic Prefab occurrences. Once a caller has admitted the
complete inventory for an authenticated world, `StageReplicaAuthoredScene`
matches every row against the committed local Scene and stages the entire
mapping. Session, authority epoch, schema version, authored identity, and
mapping capacity are checked before publication. The client keeps its existing
mapping until the structural safe point commits the replacement.

Hosts using the authored baseline can encode the inventory as ordered
`NetworkAuthoredScenePage` records. Each big-endian page carries the bound
session, authority epoch, complete row count, and first row index. Rows
contain stable Scene object and schema identities with their exact schema
version. The wire index determines the initial authority slot and generation,
independent of the client's entity order. A page contains up to 32 rows and
uses at most 666 payload bytes. Send one empty page for an empty inventory.
`NetworkAuthoredSceneAssembly` transfers the inventory only after every
contiguous page has arrived. Existing world binding and Prefab messages retain
their wire formats. Consumers of the new page API link `NetworkRuntime`.

Configure `NetworkWorldBindingPolicy::authoredScene` with a distinct Control
message and a required handshake feature to enable this path. Rebuild native
hosts against the extended policy layout. The existing reliable Control owner
sends the world binding, then the authored pages, then dynamic Prefab records.
Native backpressure retains the exact frame and sequence. The client matches
the complete inventory against its committed local Scene projection before
publishing the network world at the structural safe point. During travel,
provisional pages follow PREPARE and remain private until COMMIT. Cancellation
or expiry drops the detached candidate and retains the published world.

An embedding host can create `ReplicationInboundApply` in
`InitialSnapshot` mode after reconstructing the exact authored and dynamic
inventory. On the authority, `EncodeReplicationInitialState` uses one
committed mapping and capture tick to encode a complete recipient-specific
inventory of full records within a total byte budget. The receiving route
pins its mapping revision and admits reliable full
records with the initial field projection. Every object must contribute a
record from the same authority tick. The receiver applies the entire inventory
through one owner transaction at the structural safe point. An incomplete
inventory reports pending. A failed transaction discards staged values. The
successful report includes `initialPublished`, including for an explicitly
empty inventory. The host can use that receipt to gate gameplay publication.
Existing callers keep the incremental default. Rebuild native consumers
against the extended apply report and world lease layouts.

Existing mode services have an empty authored projection by default. A service
wrapper around an opted-in authority Scene forwards the projection method to
retain the same declarations. Existing world staging without authored objects
continues through `Stage`.

NetworkRuntime can prepare an authority-only mapping batch through
`ReplicationWorldLifecycle::PrepareObjectBatch`. A Scene structural
participant supplies the exact new and retired entity associations while
their group is still private. The batch retains tombstones and validates all
retirements before additions, including legal reuse of a slot by its next
generation. It revokes the previous capture revision in one swap at the
structural safe point. Cancellation, another mapping publication, pause,
world replacement, or a rejected Scene participant prevents the detached
batch from becoming visible. Metrics run after the Scene and its owners
publish. Existing single-object entry points retain their bounded,
allocation-free update path.

Gameplay host composition can supply a Prefab group publication owner before
activating a module. Prefab passes the verified cooked recipe, projected
components in recipe order, and admitted creator to that owner. The resulting
binding prepares its candidate using Scene-assigned entity references in the
same order, and stays with the occurrence for retirement. Spawn and despawn
publish with the other Scene owners. A rejected mapping leaves the entire
group unchanged.

For runtime-created entities the authority can call
`PrepareDynamicObjectBatch` with the Scene reservations and their admitted
schema versions. The mapping assigns slots within its existing budget, reusing
retired slots only at their next generation. Despawn resolves the exact Scene
entity generation and rejects authored mappings. Rollback discards the assigned
identities and preserves the live mapping and its capture revision.

The configured headless host binds the authority Gameplay service to the
canonical network world through a weak grant for its exact Scene. It projects
cooked Prefab members through the same admitted behavior and component schemas
used for authored discovery. Members without an admitted owner stay local.
Scene travel and shutdown revoke the old grant, and the client factory receives
no authority grant.

Both creation and retirement validate distinct Scene entity slots across the
entire cooked group, including local-only siblings. Two generations of one slot
cannot coexist in a single transaction. Rejection leaves the published mapping
intact.

Each published Prefab mapping carries the cooked asset ID and verified
envelope digest, the complete prepared entity count, and the member's
position in that order. Local-only members still occupy their prepared slots.
The first mapped member's generation-qualified network object ID identifies
the whole occurrence. Every member in a batch must describe the same recipe
and occupy a distinct slot in increasing order. Invalid evidence discards the
entire detached mapping and preserves the previous capture revision.
Source consumers of the mapping may continue using the existing authored
provenance initializer. Rebuild native consumers against the updated mapping
value layout. The existing NetworkRuntime target supplies the Assets identity
header through its public usage requirements.

The versioned Prefab lifecycle payload carries the world session, authority
epoch and occurrence. Spawn also carries the cooked envelope identity, bounded
entity count, and exact network object and schema versions in prepared member
order. Despawn names only the exact occurrence. The codec rejects invalid
lengths, repeated object slots and ambiguous member order before data reaches
Scene admission. Dispatch must still check the authenticated server direction,
the current world and the selected cooked catalog.

The headless authority stores the admitted spawn inputs on the occurrence's
anchor alongside its Scene transaction. The extended spawn format appends a
length-prefixed intent of at most 4,096 bytes. It carries placement, typed
initialization values, external bindings, and canonical value overrides.
References name authored Scene objects or exact network object generations.
The receiver resolves those identities in its active Scene and supplies its
locally selected cook target. Legacy spawn records without intent and despawn
records keep their original encoding. Deploy peers with extended spawn support
together when enabling it on the protected lifecycle lane.

A host can register a dedicated Prefab lifecycle control message and require
its negotiated feature. The existing dispatcher admits the protected reliable
lane, and the world owner verifies the exact authenticated server, published
session, and authority epoch. Each client world has a bounded inbox that only
its Scene factory receives. The owner transfers records at the structural
safe point. Travel, disconnect and shutdown fence out the previous inbox.

At NetworkFlush the authority rereads grouped Prefab mappings only when
their committed mapping revision changes. Each peer compares that inventory
with the occurrences accepted by its native reliable send. Despawn precedes
any replacement spawn, and backpressure retains the exact encoded frame and
sequence. Initial and Commit world messages precede that world's Prefab data.
The matching client candidate can stage ordered data received in the same
poll, and exposes it only after Scene publication. A packet that cannot fit
the negotiated codec or transport budget fails that peer's publication.

A client can bind a received spawn as the owner of a cooked Prefab group
transaction. Scene assigns local entity generations and NetworkRuntime
publishes the authenticated authority IDs with the same commit. The same
binding verifies every member on retirement. A newer replica generation
may skip occurrences the sender never published, while duplicate generations
and stale retirements leave the Scene and mapping unchanged. Host replica
submission uses the structural safe point before the first fixed tick and
shares verified loading, member projection and rollback with ordinary Prefab
work.

The configured headless client owns one bounded reconstruction queue per
Scene generation. It resolves placement and relationships against the local
Scene, checks member schemas against the admitted client module, and queues one
structural transaction at a time. A later spawn can satisfy an unresolved
relationship in the same publication window. Unknown templates, duplicate
occurrences, stale retirements and exhausted recovery budgets return typed
errors to the host, which retires the failed world. Client Gameplay receives
no Prefab spawn capability when the protected lane owns replica reconstruction.

```cpp
enum class ReplicationExecutionRole : std::uint8_t {
    Standalone,
    AuthorityServer,
    AutonomousClient,
    SimulatedClient
};

struct ReplicationAuthorityGrant {
    RuntimeSceneId scene;
    RuntimeSceneGeneration sceneGeneration;
    ReplicationAuthorityEpoch epoch;
    ReplicationExecutionRole role;
    NetworkSessionGeneration sessionGeneration;
};
```

The host assigns a role to a specific runtime world. The authority server issues
object-level ownership/submission grants under its epoch. Every operation validates
world, epoch, object generation, session generation and role.

| Role | Canonical state | Submission | Received state |
|---|---|---|---|
| Standalone | Normal local Scene/Gameplay ownership; no network grant | None | None |
| Authority server | Captures/publishes canonical declared state at safe points | Validates typed client inputs/commands | Rejects client-authored state snapshots |
| Autonomous client | No server-state authority; may hold separately declared prediction/presentation state | Sends only commands permitted by the server grant | Applies authoritative snapshot/correction through owner adapter |
| Simulated client | No authority or local prediction grant | No object-authoritative submission | Applies authoritative replica state through owner adapter |

A listen-server process composes distinct server and client worlds/roles. The fact
that both live in one process, share a player, or use loopback transport does not
grant the client world authority. Autonomous means permitted input submission and
possibly a separately qualified prediction capability; it never means canonical
server write permission.

`ReplicationRoleBinding` pins one role decision to the exact session generation,
authority-scoped object occurrence, schema identity/version and publication revision.
An autonomous-client binding is valid only when its local peer is the granted owner;
a simulated-client binding cannot alias that owner. `ReplicationRoleState` stages at
most one complete role/ownership replacement and publishes it only at the matching
owner-thread safe point. Stale, cross-session, cross-object, cross-schema, concurrent
or post-shutdown changes fail without altering the published binding.

The authority host can call `RpcGameplayDispatch::TransferOwnershipAtSafePoint`
at FixedUpdate, outside a receipt or Gameplay callback. The host supplies the
complete expected server binding, the exact peer admissions and the current
admission clock separately from the simulation tick. The route checks both
client sessions against its live registry and validates the mapped object in
the active authority world. Omit the previous peer only to grant an
unowned object. Omit the successor to revoke a grant. Same-owner and exhausted
revision requests fail without publication.

This is a synchronous owner-thread operation. It checks cancellation before
staging, then stages and commits the next revision without callbacks. The
return value is the one terminal result. Revocation or shutdown before this
point rejects the transfer. Later revocation cannot undo a committed result.
A duplicate request retains the old expected binding and fails as stale.
Call `ProjectRecipient` on the committed server binding for each recipient.
Initial replication and live handoff use the same role projection. The host
must retire old prediction history and baselines before publishing updates.
Enable the [reliable ownership route](networking-architecture.md#reliable-ownership-changes-on-the-full-update-route)
to refresh a confirmed public transform cohort. The host still supplies the
committed grants and retires any unbound prediction history. Rebuild
consumers of the additive Runtime API and follow the
[RPC wire migration](networking-architecture.md#delivery-semantics-and-backpressure)
before enabling live transfers.

After a handoff, the RPC dispatcher remembers the newest matching role
publication it observes for that occurrence. Registration, dispatch and
retirement cannot reinstate an older revision. Retirement may read the last
committed role after shutdown solely to retain this evidence. Pending changes
never authorize input or advance the remembered revision. Each registered
route also pins the local role storage generation. Replacing the role in place
invalidates queued and incoming calls and ownership transfers, even when the
binding values match. Revoking the route cannot adopt a publication from the
replacement. Revoke and register the replacement explicitly before using it.

Field routing evaluates the descriptor's closed `ReplicationCondition` against one
validated pinned recipient value in constant work. `InitialOnly` depends on the typed
spawn/update record kind; owner-only, skip-owner and simulated-only decisions use the
validated role/owner relationship. This visibility policy never grants mutation:
`AuthorizeReplicationFieldWrite` admits canonical field origination only for an
explicit authority-server binding, even when a client owns the presentation object.

`ReplicationExecutionRole` describes one world, not the process. ADR-102 resolves
the complete host mode plan and supplies the current plan, host, scene, session and
authority generations in a read-only gameplay role view. Every capture, apply,
input/RPC submission and prediction request revalidates that view plus its
object-level grant. A process-global `IsServer`, executable/build kind, listener,
headless state, local player, possession or loopback connection cannot substitute.

## Replication Schema and Field Identity

```cpp
struct ReplicationSchemaVersion {
    std::uint16_t major;
    std::uint16_t minor;
};

struct ReplicationFieldDescriptor {
    FieldId id;
    ReplicationValueTypeId valueType;
    ReplicationCodecId codec;
    ReplicationCondition condition;
    ReplicationFieldRequirement requirement;
    ReplicationWritePolicy writePolicy;
    ReplicationFieldLimits limits;
};

struct ReplicationSchemaDescriptor {
    ReplicationSchemaId id;
    ReplicationSchemaVersion version;
    ModuleId owner;
    std::span<const ReplicationFieldDescriptor> fields;
    ReplicationCaptureBinding capture;
    ReplicationApplyBinding apply;
};
```

`ReplicationSchemaId` is a globally registered stable semantic ID. `FieldId` is a
non-zero stable 32-bit ID scoped by its schema. Both survive rename, reorder and
C++ refactor. Published IDs are never reused; removed field IDs remain tombstoned.

A field declares one semantic value type, canonical bounded codec, condition,
requiredness, write policy and limits. Editor/display names, `PropertyPath`, C++
member names, component order, reflection indices, pointer values and byte offsets
never enter the wire contract.

`ReplicationSerializerRegistry` binds each field's exact owner, semantic value
type and codec identity to one pinned typed adapter during host composition. The
registry copies adapter metadata, pins adapter and schema lifetimes, rejects
missing/duplicate/foreign bindings, and enforces both adapter and field bounds
around every call. Runtime values cross this boundary only through the closed
`ReplicationRuntimeValue` representation; serializers never receive an ECS
address, member offset, object span or native-layout byte view.

Quantization is explicit codec metadata. The Horo scalar codec supports exact
boolean/integer/floating representations and deterministic nearest-step floating
quantization. Each adapter compares typed source values by its canonical wire
semantics without materializing encoded buffers, so values in the same quantization
bucket do not produce spurious deltas or per-comparison allocations. Quantized values remain network representations:
they never replace Gameplay's authored/runtime value or become save/hash
authority. A quantization change allocates a new codec identity.

Replication conditions are descriptor policy, not authority:

- `Always`: considered for every eligible snapshot;
- `InitialOnly`: required in the authoritative spawn record;
- `OwnerOnly`: routed only to the granted autonomous client;
- `SkipOwner`: omitted for that autonomous client;
- `SimulatedOnly`: routed only to simulated-client views.
- `Custom`: routed only from one exact registered condition identity and its
  owner-computed bounded decision evidence; missing or mismatched evidence fails.

An owner may use an explicit revision counter or
`MarkReplicationDirty(NetworkObjectId, FieldId)` as a scheduling hint. The hint
does not contain the value and grants no write/capture authority.

## Registry Composition and Lifecycle

Modules contribute schema descriptors before network world/session activation.
Validation rejects:

- zero, duplicate, tombstoned or foreign-owned schema/field IDs;
- overflowed/empty schemas, duplicate/unsorted fields and invalid version graphs;
- missing value types/codecs, unbounded limits or contradictory condition/write
  policy;
- missing role-required capture/apply adapter and incompatible adapter ownership;
- ambiguous/cyclic compatibility edges or invalid translators.

Fields are canonicalized by numeric `FieldId`. The registry computes a domain-
separated schema-set fingerprint used by ADR-098 session negotiation. Failure
publishes nothing; active sessions pin the complete immutable generation.

Hot reload builds a candidate off-thread and publishes it at an owner safe point.
Existing sessions retain their pinned generation or explicitly close/re-negotiate.
Module unload waits until sessions, snapshots, baselines, queues and adapter calls
release the old generation. Shutdown cancels work, closes dispatch and drains pins
before module/runtime destruction.

## Network Object Lifecycle

The authority server allocates `NetworkObjectId` plus generation under a
`ReplicationAuthorityEpoch` and maps it to one scene-qualified `EntityRef`.
Network IDs are not ECS indices, addresses, names, hierarchy paths or authored
scene IDs.

Lifecycle records are ordered:

1. `Spawn`: object ID/generation, schema/version and required initial fields.
2. `Update`: authoritative tick, baseline identity and changed field records.
3. `Despawn`: terminal tick/reason; later updates for that generation fail.

Reuse increments object generation. Scene replacement increments the authority
epoch. Late packets can therefore never mutate a reused entity slot or replacement
world.

## Capture and Snapshot Ownership

[ADR-175](../../adr/175-replication-dirty-state-capture-and-copy-strategy.md)
selects one strategy: capture declared canonical state once after the complete owner
commit into bounded immutable NetworkRuntime-owned storage. Per-client interest,
baseline and delta work consumes that shared snapshot and never repeats source
extraction.

During the fixed network capture safe point, `NetworkRuntime` selects authoritative
relevant objects and invokes the registered schema capture adapter with:

- a validated read-only owner-thread state view;
- the pinned schema generation;
- object/authority identity;
- a preallocated bounded typed writer.

The adapter emits canonical values by `FieldId`. It cannot mutate gameplay state,
retain component views, register fields, call the transport or allocate/block
without bound. After return, NetworkRuntime owns the immutable captured snapshot
and derived baselines—not the source values.

NetworkRuntime never scans ECS/component memory, reflects arbitrary fields,
serializes `sizeof(T)`, compares padding or derives replication from editor
metadata. Explicit capture is the only state source.

Dirty marks and owner revisions are lossy, idempotent scheduling hints, never values or
publication authority. They may be coalesced, duplicated or lost; revision-based bounded
reconciliation and comparison against the compatible prior captured state preserve
correctness. Polling arbitrary component memory, mirroring generic events, or maintaining
a gameplay-owned replication shadow is prohibited. Reconciliation advances a stable
cursor under finite per-tick object/work/byte budgets; it cannot scan the complete object
population in one simulation tick.

Candidate storage remains private until the complete world/session/authority/object/
descriptor identity and every field validate. Failure, cancellation, capacity denial or
stale completion preserves the prior immutable snapshot. Shutdown closes admission,
cancels candidates and drains snapshot/owner-view pins before owner destruction.
Advancing any identity generation immediately invalidates old snapshots and baselines;
data for a destroyed or reused logical identity is never preserved as a fallback.

### Prepared committed capture composition

`ReplicationStateCapture::Prepare` is the load-time composition boundary. It pins
one immutable serializer/schema generation and exact object/source bindings,
validates finite target/field/byte budgets, and allocates every typed snapshot
slot and container backing buffer before capture admission. A target that cannot
fit one tick's field/byte budget is rejected during preparation rather than
being deferred forever. Owners implement `ICommittedReplicationSource` with an
owner-thread read scope that exposes only committed canonical state. Capture
writers are noncopyable call-scoped borrows; adapters never retain them or their
output storage. Adapter reads and canonical equality must not allocate, block,
throw, or retain references to values on this path.

The coordinator and Scene adapter retain factory-only admission. Their keyed
constructors support standard allocation factories, but the private nonaggregate
key cannot be created by a public consumer, including with `{}`. `Prepare` and
`Create` remain the only supported construction entry points; no caller migration
or bypass of descriptor validation is admitted. Capture limits are borrowed as a
const reference only during preparation, and Scene post-commit capture borrows
the lifecycle read API as const.

Configured headless initial capture shares one coordinator across recipients
for the exact activation and mapping. Its explicit `ExactCommit` mode
publishes every sampled row, including equal values, with the positive
committed tick as the publication revision. The same authority source
admits only strictly increasing ticks within the activation, including when
the mapping changes and the inventory is rebuilt. Travel installs a separate
Scene and world scope. Equal-value refresh and revision selection are fixed
at preparation. Ordinary capture continues to publish changed values with
per-object revisions. Rebuild native consumers of the additive capture limits.

Read and capture guards are noncopyable and nonmovable, so each successful owner
read closes exactly once. A misbehaving native owner or codec may throw a foreign
exception outside the ordinary nonthrowing adapter contract. The candidate fault
boundary intentionally catches all such types after handling allocation failure
first, reports a typed callback fault, and preserves the prior complete snapshot.
It does not retain exception text or silently publish a partially written slot.

The host uses `AcquireCaptureRead` at `NetworkFlush` instead of the diagnostic
`Acquire`/`AcquireFor` mapping-copy view for capture. This prepared read pins the
world record and reads only immutable identity facts and atomic revocation/
mapping-revision evidence across threads. Selective object resolution remains
owner-thread only. Every successful mapping mutation revokes earlier reads and
snapshot eligibility without consulting retired mutable mapping storage.
Pause rejects new acquisition while preserving already admitted reads and snapshot
identity for the unchanged world, matching the existing worker-lease contract.
`DescriptorFor` borrows copied inert codec metadata from a pinned serializer
registry; adapter-owned mutable descriptor objects are never a second source of
truth. Replace the complete coordinator when schemas, codecs, owner modules or
the target set change, closing the old generation before admitting the new one.

`SceneReplicationCommitSource` is the concrete typed Scene adapter for declared
translation and rotation fields. A rotation declaration binds all four quaternion
components. Capture normalizes the committed rotation, and replica application
validates and normalizes the complete value before staging the Scene command.
A partial or non-normalizable rotation cannot publish, and a translation-only
update keeps the current rotation. The host passes the actual complete Scene command transaction
to `CommitSimulationTick`, then calls `CaptureAfterCommit` at `NetworkFlush`.
The latter derives its tick from the successful transaction, rather than taking
an independently supplied tick. Its ordinary RuntimeScene view revision fences
all Scene mutation paths: a direct Scene commit during a read invalidates the
candidate, including mutations from a codec callback after extraction. The
adapter copies values while the view is current; snapshots retain no ECS view.
The existing NetworkRuntime-to-RuntimeScene dependency owns this composition;
NetworkApi remains Scene-implementation neutral.

The configured headless authority keeps its existing Scene transaction path.
Its optional public transform policy names an exact installed schema and version
and a complete set of floating-point field-to-transform bindings. The host
admits that policy against the selected gameplay generation and creates the
read-only Scene source with `CreateObserved`. At successful fixed commit the
same host observes its current Scene with the scheduler's live committed
dispatch evidence. The source borrows the Scene and pins the owner for each
active read. A failed fixed attempt, stale Scene, or mismatched schema cannot
offer a sample. Existing direct-Scene callers retain `CommitSimulationTick`.

Pool ownership persists across latest-pin replacement, `Shutdown`, and external
pin release. Shutdown closes admission and revokes snapshots without reclaiming
pool or module storage on a callback/frame path. The host waits for
`CanReclaim` on the owner thread after all external snapshot pins and read scopes
drain, then destroys the coordinator at a quiescent boundary before unloading
owners/codecs. Destruction with outstanding external pins violates this host
lifetime precondition. Changed values publish a complete immutable pin once per
tick; equal values reuse the prior pin and its original capture tick. Dirty hints
carry no values. A prepared coalesced index ring requests earlier capture within
finite work limits; each tick reserves rotating reconciliation before hint work,
so continuous dirty traffic cannot starve lost-hint recovery. Per-target tick
evidence prevents duplicate extraction/publication. Owner or codec exceptions
fail only the private candidate with a dedicated typed callback fault (allocation
failures use capacity), and successful owner reads close exactly once.

## Wire Records and Compatibility

Every replication state record contains:

- authority epoch, object ID/generation and authoritative simulation tick;
- schema ID and negotiated schema version;
- spawn/update/despawn kind and baseline ID where applicable;
- bounded field count with canonical ascending `FieldId` entries;
- each entry's wire type/codec tag, bounded byte length and canonical bytes.

The receiver validates the session is `Active`, server-to-client authority
direction, epoch, object lifecycle, schema generation/version, counts, ordering,
duplicate IDs, field types, lengths, codec limits and total work before decode or
allocation. Native memory layout, padding, RTTI, vtables and pointers never cross
the wire.

Compatibility rules are explicit:

- major versions are incompatible unless the declaring owner registers a bounded
  deterministic translator;
- a compatible minor version may add optional fields with canonical defaults;
- removed IDs are tombstoned;
- semantic type/meaning/requiredness changes allocate a new field ID or follow an
  explicit major-version translation;
- unknown/missing required fields, incompatible codec/type or unsupported
  translator fail;
- unknown optional length-delimited fields may be skipped only when the negotiated
  compatibility rule permits it.

ADR-098 negotiates one compatible schema-set fingerprint/projection. The sender
encodes only that projection. There is no best-effort member/path matching, implicit
downgrade or layout-derived compatibility.

## Validated Apply Path

### Implemented transactional inbound owner boundary

NET-004.6 provides `ReplicationInboundApply` and `SceneReplicationApplyOwner` in
`HoroNetworkRuntime`. The host pins an authenticated server authority channel and
registers each exact object mapping, client role publication and negotiated codec.
No packet field grants authority or creates an object. Register this handler with
`InboundMessageDispatcher` on a negotiated snapshot lane. NetworkPoll receipt only
validates and reconstructs complete immutable values; it never invokes the declaring
mutation owner or writes Scene/component storage.

The host's RuntimeLifecycle participant calls `ApplyAtSafePoint` only during
`CommitDeferredLifecycleChanges`, with the exact world/session and a positive local
simulation tick. Admission-clock ticks are separate from authoritative state ticks.
The boundary revalidates session, world, mappings, roles, codec pins and cancellation
before and after owner preparation. A declaring Scene/Gameplay owner prepares one
detached candidate for the complete pending batch and publishes it atomically.
Foreign owner exceptions reject the batch; owner adapters must preserve the
all-or-none commit invariant even when throwing, and retain their module code lease
through candidate destruction. Shutdown precedes session/module retirement.

The Scene adapter binds explicit field IDs to typed translation properties for one
exact schema/version. It validates finite float-representable scalars and every
entity generation, preserves other transform members, then submits one
`SceneCommandBuffer` transaction. Its admission evidence is sampled again by
RuntimeScene immediately before publication, after fallible candidate preparation.
No later invalid object, stale entity or cancellation can expose earlier updates.
Other Gameplay schemas supply their own declaring transactional owner; Network
never infers component/property access from schema names.

Registry size (including retired identity tombstones), pending objects, wire bytes
and persistent decoded backing are independently bounded. Each object retains at
most one committed delta root and one pending complete projection. Newer pending
updates replace that projection; exact wire duplicates are idempotent and older
publications are rejected. Missing delta roots require a full-state resend. Failed
apply batches discard pending values without advancing committed roots. Explicit
object revocation and shutdown release decoded/module pins. Temporary decoding and
owner preparation remain bounded by record limits and the finite pending count;
this load/owner-thread path does not claim allocation-free execution.

Migration: both new headers belong exclusively to `HoroNetworkRuntime` and are
covered by the network public-header consumer. `ReplicationStateCodec::Recipient`
adds immutable projection evidence. The admitted `SetLocalTransform` overload is
additive; existing unadmitted local Scene command callers keep their semantics.
There is no wire-format change or new dependency edge. Hosts must explicitly wire
receipt and safe-point apply, rather than treating successful staging as commit.

### Implemented bounded state codec

`ReplicationStateCodec` is the NetworkRuntime-owned NET-004.4 consumer of the
NET-004.3 committed capture pins. The admitted connection owner prepares one codec
for an exact recipient/object role publication, negotiated descriptor generation,
schema projection and spawn/update kind. Preparation evaluates the existing typed
field conditions, including exact custom visibility evidence. Changing role,
visibility, record kind or negotiated descriptors requires a fresh codec; shutdown
revokes all of its decoded baseline values before session/module retirement.

Encoding invokes only the pinned field serializers over immutable captured values;
it never reopens a Scene read or calls a capture adapter per recipient. An exact
acknowledgement must match the source publication, negotiated descriptor generation,
recipient role revision and projection fingerprint. A missing, expired, future or incompatible baseline selects
full projected state. A delta uses canonical comparison, so equivalent quantization
buckets do not generate changed field bytes. Neither loss nor duplicate encoding or
decoding mutates the captured canonical source.
Acknowledgement input is a call-scoped const borrow; encoding first copies its finite
identity and shared pin so a reentrant callback cannot invalidate caller-owned evidence
that the operation is still using.

Version-one state framing uses little-endian integers, independent of native
layout. The 172-byte header contains `HRS1:u32, version:u8, delta:u8, reserved:u16`,
then session/descriptor/role generations and recipient peer (`u64` each), authority
epoch and object slot (`u64`), object generation (`u32`), schema (`u64`), schema
major/minor (`u16`), committed tick/publication revision/baseline tick/baseline
revision (`u64`), complete schema-set and field-projection SHA-256 digests (32 bytes
each), and field count (`u32`). Each ascending distinct field carries
`FieldId:u32, valueType:u32, codec:u32, byteLength:u32, canonicalBytes`. Field bytes
retain their declared codec's byte order. Full records have zero baseline identity
and contain the complete selected projection. Delta roots require the exact decoded
object/schema/session/projection generation, host-resolved entity mapping, tick and publication revision.

The codec and receiver interpret publication order within the existing
world/session/object/projection identity. The headless exact-commit capture
feeds only the initial Spawn projection. It sends the same committed
revision to eligible recipients of that capture. Incremental baseline
history remains scoped to its separately admitted Update projection.

Decode performs a complete allocation-free framing pass before invoking a codec.
It bounds counts, tags, ordering, lengths and the complete wire record, copies the
validated field suffix before foreign callbacks can alter the borrowed input, then privately
reconstructs a complete typed network value. Re-encoding each decoded field proves
canonical bytes. Errors, callback faults, cancellation or shutdown publish no partial
candidate and preserve prior decoded state. This operation has no Scene mutation
authority: the inbound owner boundary owns admission, staging and atomic owner-safe-point apply.
Foreign codec transactions execute inside an allocation-free `noexcept` exception
boundary. It classifies allocation failures separately from other callback faults;
typed diagnostic construction remains outside that boundary so allocation during
error reporting cannot terminate the host. The operation guard releases admission
on all failure paths, allowing a later valid transaction to retry.
`ReplicationSnapshotHistory` owns the NET-004.5 per-connection selective
acknowledgement window. Each prepared owner is scoped to one connection handle,
session, Scene and host-issued non-reused history incarnation. Its finite entry
and retained-source byte budgets bound pins; fixed send-time leases expire during
the host's connection poll through `Expire`, including idle and loss periods.
The host reserves correlation after complete encoding and before submission,
attaches the non-local correlation (never the connection handle) to outgoing
framing, and calls `CancelSent` when
submission fails or is cancelled. Only exact retained sends with peer receipt can
become baseline roots. Duplicates do not refresh
leases and reordered acknowledgements never downgrade selection or imply receipt
of other sends. Role/projection/descriptor changes select full state.

Memory pressure releases all pins while preserving the sequence high-water mark.
Overflow clears the window and requires a newly encoded full-state retry, or
permanently closes admission under the explicit disconnect policy. The host
performs the transport disconnect. Clock/sequence exhaustion closes admission
without wrapping. Disconnect and Scene replacement call `Shutdown` before
composing a fresh incarnation. Short-lived selected baseline copies must drain
before maintenance/retirement. Source revocation prevents further selection;
no operation grants Scene mutation or recaptures Gameplay. The codec itself
contains no hidden history or retry state.

Migration is additive: `ReplicationSnapshotHistory.h` is owned only by
`HoroNetworkRuntime`, with public-header consumer coverage. Existing codec callers
need no source changes. Hosts opting in replace their acknowledgement storage and
route authenticated peer evidence through the current exact local scope.

Hosts charge a finite per-record allowance before each owner-thread call. The existing
serializer API allocates bounded encoded and decoded values; the codec additionally
bounds field work, wire storage and aggregate retained container bytes. It does not
claim allocation-free encoding. Shutdown is required before retiring its admitted
session; the receiving safe point must revalidate live world/object identity rather
than treating a decoded value as authority.

Migration: the codec header is an additive `HoroNetworkRuntime` public contract,
registered in `HoroPublicHeaderOwnership.cmake` with no new dependency edge. Existing
capture callers remain source-compatible. `ReplicationCapturedState::World()` exposes
the existing immutable capture provenance for downstream fencing; consumers rebuild
to use the added API. `HoroNetworkModePublicHeaderConsumer` covers ownership visibility
and factory-only construction. `HoroReplicationStateCodecTests` exercises actual Scene
commit/capture/codec flow, malformed framing, projection/quantization, loss, duplication,
stale identities, cancellation and shutdown; owner mutation remains separately owned.
The standard allocation factory uses an unforgeable private construction key; public
consumers cannot invoke that constructor with `{}` to bypass `Create` validation.

NetworkRuntime decodes a complete record into a bounded typed apply command. It
validates session, role, authority, object lifecycle and schema before queueing the
command to the target world.

At the owner-thread safe point, Scene revalidates scene/entity generation and calls
the declaring owner's apply adapter. The adapter validates semantic ranges and
commits all accepted fields as one owned mutation, or rejects without partial
visibility. It cannot retain decoded views, bypass component invariants, perform
structural mutation outside Scene commands or write authority-server state from a
client snapshot.

Malformed records are atomic failures. Repeated hostile records follow ADR-098's
abuse/close policy.

## Input, Commands, RPCs and Events

`RpcGameplayDispatch` enforces the accepted declaration on the production inbound
route before queuing and again before Gameplay execution. Host admission supplies
caller identity and remote role; packet target/recipient metadata cannot grant
authority or ownership. `RpcGameplayPolicy` is explicit executable composition,
separate from inert descriptors: it binds an exact custom permission identity and
pure bounded caller capability, inclusive signed/unsigned/floating parameter
ranges, and an optional exact object schema/version for schema-specific handlers.
Floating values and range endpoints must be finite. Missing custom implementations
fail closed. Gameplay still resolves its exact component occurrence and publishes
Scene changes through its existing transaction; Network does not expose a mutable
Scene or turn an accepted command into canonical-state write authority.

The host supplies `ticksPerSecond` for the monotonic admission clock. Per-caller
and global attempt/byte windows are charged before wire parsing. A caller/RPC
fixed one-second window plus integer token bucket enforces sustained calls and
immediate burst before parameter serializers or custom policy callbacks. Rate
keys include the admitted connection, admission generation, host peer and RPC;
changing object targets cannot buy more tokens. Invalid values and policy denials
consume tokens; reliable duplicate/reordered logical commands do not decode or
consume RPC tokens, but still charge the parsing-work budget. Failed queue admission
does not consume a logical sequence. Clock regression is rejected; simulation ticks
do not refill the rate ledger.

Finite caller work and rate ledgers survive peer, object and handler revocation.
Storage saturation fails closed; entries are not evicted to reopen old budgets or
replay scopes. `maximumCallerScopes` bounds retained admission work scopes; `maximumPeers`
independently bounds concurrently registered peers. Hosts create a fresh dispatch at the next
session/world composition boundary after retiring the old one. `maximumPendingPerPeer` also bounds one admitted caller inside the shared queue. Pending values,
replay storage, codec work and safe-point drains retain their existing hard bounds.
There is no per-packet logging: inbound/drain reports retain at most one bounded
error per finite batch, and `TerminalTotals` provides cumulative accepted/succeeded/
failed/cancelled counts, including revocation and shutdown, without a diagnostic
queue. Every accepted command has one terminal outcome; receipt rejections are not
accepted commands.

Queued commands pin the exact role publication and entity occurrence in addition
to the session, Scene, authority epoch, object generation and descriptor/module
generation. A transfer away and back never revives old authorization. Callback
reentry is guarded; cancellation, revocation or publication changes during a
serializer/policy call abort admission/execution. Module leases outlive serializers,
policies and handlers, including their destructors. All module throws, including
non-standard values, remain contained. Protocol errors retain their existing typed
codes; permission denials, work/rate limits, typed value violations and legitimate
Gameplay failures have distinct RPC codes. Gameplay errors retain their cause and
accepted reliable work is never retried after failure.

Migration from NET-004.9: handler registration accepts a defaulted final policy
argument; existing built-in policies and codecs remain source-compatible. Hosts
must set the correct admission-clock frequency and budget profile. Schema-specific
handlers compose their exact schema/version and custom declarations compose their
exact capability. Consumers must rebuild for the expanded Runtime dispatch ABI.
The public header remains owned by `HoroNetworkRuntime` with no new dependency or
public include root; `HoroNetworkModePublicHeaderConsumer` exercises the added
closed policy and terminal types.

Client input and RPCs are not replicated state writes. They use separately
registered stable command/RPC schemas with direction, reliability, rate, permission,
parameter and payload limits. The server validates the active principal and object
grant, then gameplay decides whether canonical state changes.

`RpcDescriptor` is the inert Network-owned declaration surface. Each declaration
uses a stable `RpcId`, schema version and module owner plus a closed direction,
delivery, target and caller-permission policy. Parameters use stable
`RpcParameterId` values and exact value-type/codec metadata already admitted by
the typed replication serializer contract. `BuildRpcDescriptorSnapshot` copies,
canonicalizes and fingerprints the complete set before activation; duplicate
identities, unsupported codecs, unsafe routing/permission combinations and
unbounded rates or payloads fail transactionally. The snapshot intentionally
contains no function pointer, callback or dispatch hook. NetworkRuntime and the
gameplay owner must separately bind an accepted identity during later dispatch,
so an arbitrary C++ method can never become remotely callable by declaration
side effect.

Gameplay may publish local events that cause owned state mutation or mark declared
fields dirty. NetworkRuntime does not subscribe to the generic event bus and mirror
arbitrary event payloads. A network event/RPC requires its own typed schema; local
event publication alone produces no network traffic.

## Prediction and Reconciliation Boundary

Prediction is opt-in under
[ADR-100](../../adr/100-prediction-capability-tiers-and-determinism-policy.md):

| Tier | Client behavior | History/guarantee |
|---|---|---|
| `NonPredicted` | Applies authoritative snapshots; presentation may interpolate separately | No input journal, checkpoint ring or replay work; this is the default |
| `LocalPrediction` | Advances an autonomous local candidate from fixed-tick input | Bounded pending inputs/current candidate; correction replaces current candidate without historical rewind |
| `RollbackResimulation` | Restores an aggregate checkpoint, applies correction and replays the ordinary fixed-tick pipeline | Bounded input/checkpoint/occurrence history and qualified deterministic provider closure |

Games select a validated `PredictionDescriptor` with input/state schemas, fixed
tick rate, hooks, provider set, determinism requirement, history/replay limits and
overflow policy. Missing hooks/providers or an unqualified fingerprint rejects the
tier. Simulated clients never gain prediction or input-submission authority.

Rollback reuses canonical owner contracts such as ADR-092 Character plus its paired
Physics/world checkpoint. NetworkRuntime cannot invent a smaller state or restore
component/native solver memory. Aggregate restore/correction/replay publishes only
after complete transactional success.

History and replay work are hard-bounded. An old correction, broken provider/delta
closure or count/byte/replay overflow causes a full authoritative resync and
temporary `NonPredicted` behavior; limits never expand. LocalPrediction overflow
similarly discards its candidate and returns to authoritative state.

Prediction never changes server authority. Distributed authority, peer lockstep
and client-majority correction are unsupported. Speculative side effects require
stable occurrence IDs and bounded confirm/cancel/deduplication; irreversible
external effects are server-authoritative only.

Platform achievement, stat and leaderboard projection follows
[ADR-133](../../adr/133-platform-progression-authority-trust-and-idempotency.md).
A client sends ordinary gameplay input/commands, never a privileged “grant progression”
conclusion. The server gameplay owner derives a committed fact after authoritative
validation and uses an injected server-only progression commit capability. Prediction
and rollback of the same stable occurrence cannot emit a second logical mutation, and
the listen-server client world gains no authority from process locality.

### Presentation after replication

The remote presentation buffer interpolates two committed poses on the delayed
server timeline. Only the blend picks a consistent quaternion sign for half-turn
ties. Replacing a sample with an equivalent rotation preserves the visual arc.
The extrapolation limit includes the horizon itself. Even the smallest positive
fraction beyond it reports a hold at the capped position.

Local visual offsets use the same half-turn convention. A non-finite scale
during extraction cancels the pending blend without moving the correction
sequence backwards. A fresh correction may start a new blend. Extraction
always operates on a copy of the committed transform.

## Interest Management

`ReplicationScheduler` is the sole interest/priority/budget authority for an
authority world. Gameplay, Scene and registered providers contribute bounded
read-only facts; they cannot enqueue packets, mutate deficits/tokens, force-send or
change authoritative state.

```cpp
struct ConnectionSchedulingInput {
    NetworkSessionGeneration session;
    NetworkProjectProfileId profile;
    BoundedVector<ViewerFact> viewers;
    BoundedVector<SubscriptionFact> subscriptions;
    TransportBackpressure backpressure;
};

struct ObjectSchedulingInput {
    NetworkObjectId object;
    NetworkObjectGeneration generation;
    WorldBounds bounds;
    ReplicationGroupMask groups;
    ReplicationPriorityClass priorityClass;
    SimulationTick dirtySince;
    SimulationTick lastSent;
};
```

Spatial cell/distance, explicit subscriptions/groups and authority-required
lifecycle are baseline interest sources. Results are unioned/filtered by stable
object ID under candidate/relevant limits. Enter/exit thresholds and dwell ticks
provide hysteresis. Boundary-change work is capped per connection/tick; excess is
deferred in stable object-ID order and revalidated next tick.

Interest is a read-only routing input. It cannot grant authority, mutate Scene,
mark values dirty or change schema compatibility. Despawn and permission revocation
use the reserved lifecycle class rather than ordinary relevance deferral.

Register all providers against one immutable query cut. Cancellation between a
visit and emission stops the write. Revoking any contributor invalidates the
whole union, including completed contributions. The next provider is skipped and
actual work remains charged.

A spatial subtree with identical coordinates can be rejected in one visit beyond
the active radius. With previous membership, pruning uses the exit radius.
In-range points still incur individual visit costs and membership checks.

Each route carries its query cut. Field and streaming filters verify that
identity before using borrowed route storage. Consume the view before reusing
its scratch space, even within the same cut.

When a temporary work grant blocks a serviceable lifecycle or deadline row, the
first such row protects its token requirement from lower-ranked sends. Excess
tokens remain available. An oversized row never earns this protection.

Dormancy wake completion requires the selected spawn or state decision for the
same cut and object. Sending cosmetic or control traffic leaves the pending
state obligation intact.

### World reservations

For a multi-peer authority, activate one `ReplicationWorldBudget` alongside
the recipient ledgers. Preallocate at most the configured connection ceiling.
Before each committed tick, call `Reserve` once with all admitted recipients'
upper bounds and minimum useful chunks for interest, capture, scheduling and
captured objects. Each lane redistributes unused demand by equal share, rotates
remaining integer units through active identities, and carries unpaid credit
up to the smaller of current demand and one world cap. Credit permits a large
chunk to compete on a later tick. It never increases the current tick's limit.
A minimum greater than the world cap is unserviceable and rejects the cut.
Removing a recipient erases its credit. Recreate the world ledger with an
advanced generation at a tick boundary for travel, session replacement,
identity reuse or profile change.

Consume the returned prefix in recipient ID order. A grant is a ceiling.
The host checks both capture limits and enforces the interest limit at the
provider boundary. Pass the same tick's share to `ScheduleReserved` for the
corresponding peer. This also enforces that peer's negotiated limits, token
bucket and class balance. A transient lack of world work defers a record
that otherwise fits. Each work value is the caller's conservative charge
in microseconds. The ledger does not measure elapsed time. The existing
`Schedule` entry point remains available to hosts that have already
partitioned their global work budgets.

### Optional class weights

Pass two positive `ReplicationClassWeights` values at recipient activation
to share replaceable state and cosmetic traffic by selected bytes. Control
and spawn retain their priority. The ledger merges the two ranked queues
using a signed balance of state bytes times cosmetic weight minus cosmetic
bytes times state weight. A positive balance favors cosmetic work. Each side
is capped at one byte allowance times the opposite weight. Absence of either
class resets the balance. An older overdue record takes precedence and a
token-starved deadline record reserves the refill. A weight is a relative
share under contention. Infeasible requests retain their explicit recovery
outcomes. Omitting weights preserves the original strict class ordering.

## Runtime Mode Projection

[ADR-102](../../adr/102-runtime-network-modes-and-authority-exposure.md) maps host
modes onto the roles above:

- standalone publishes one `Standalone` world and creates no network authority
  epoch, session or replication work;
- client publishes one client world whose autonomous/simulated capabilities exist
  only through the current Active session and server-issued object grants;
- listen server publishes distinct authority-server and local-client worlds and
  crosses the same admitted schema/command boundaries as a remote composition; and
- dedicated server publishes one authority-server world with no local-player or
  presentation capabilities.

Dedicated servers run headless with full gameplay/physics simulation, authority-
server role, client admission, replication capture and observability. They compose
no renderer/audio dependency merely to define network limits.

```bash
horo-engine server --project /path/to/MyGame --map MainLevel --port 7777
```

Listen and dedicated servers share the same authority, schema and admission
contracts. A listen server's co-located client uses a separate client role/world.
Travel replaces world/authority generations without changing the host mode.
Reconnect replaces the client session generation; disconnect cannot promote a
client world to standalone or transfer listen-server authority. Shutdown removes
all gameplay role views and invalidates grants before retiring worlds and sessions.

### Transactional travel

Transactional non-seamless travel is the 1.0 baseline for
[NET-007.7](https://github.com/horocore/horo-engine/issues/1167).
Seamless travel remains a future capability and is not required before NET-011.

The host selects replacement Scenes locally. The server issues a fresh world
session and authority epoch, then sends PREPARE bound to the exact prior
world. A remote client stages the replacement privately and waits for the
matching COMMIT. The server reserves COMMIT before local publication and
sends it after publication. A listen server publishes both local worlds
together at the lifecycle safe point.

Cancellation or timeout before publication leaves the old world available
while the peer remains admitted. Repeating PREPARE for the same pending
candidate is safe. Once the client has staged a candidate, the next attempt
must advance both its world session and its authority epoch, even after
cancellation. A late COMMIT cannot activate a different replacement. The
client keeps these two counters with the published world and discards them
when that admission ends.

## Network Transport

Replication submits bounded messages through the backend-neutral network runtime;
it never depends on native transport identity:

```cpp
class IReplicationProtocol {
public:
    virtual Result<void> SendReplicationMessage(
        ClientId target,
        const ReplicationMessage& message) = 0;
    virtual Result<void> BroadcastReplicationMessage(
        const ReplicationMessage& message) = 0;
    virtual Result<void> PollReplicationMessages(
        std::span<ReplicationMessage> outMessages) = 0;
};
```

ADR-097 selects private `NetworkTransportGNS` for production direct IP and Null
for deterministic/offline tests. Optional providers remain explicit product
compositions. Transport encryption/provider identity does not grant replication
authority; ADR-098 active-session admission remains mandatory.

## Bandwidth Management

The immutable `NetworkProjectProfileV1` is renderer-independent and gives every
limit a unit/value before world activation:

- network tick rate (`Hz`), active connections and network objects (`count`);
- candidates, relevant objects and interest transitions
  (`count/connection/network-tick`);
- captured objects (`count/network-tick`) and serialized fields/messages
  (`count/connection/network-tick`);
- interest, capture and scheduling work (`microseconds/network-tick`);
- target rate (`bytes/second/connection`), burst and reliable/unreliable queue
  capacity (`bytes/connection`);
- enter/exit dwell, starvation and saturation grace (`network ticks`).

Profiles are selected by product/match mode and qualification evidence—not `es3`,
DirectX/Vulkan, `high_end`, render LOD, GPU memory, resolution or frame rate. A
profile replacement creates a new scheduling generation at a network-tick safe
point.

Each connection uses a rate-derived byte token bucket, per-tick message/field/work
ledgers and capped per-priority weighted deficits. Required lifecycle/initial state,
gameplay-critical reliable, gameplay state and cosmetic/replaceable classes have
explicit reservations/weights. Selection uses class, deficit/age and stable object
ID; rotating connection start plus accumulated deficit prevents a fixed low-ID
connection from always winning world budgets.

Each dispatch decision retains the exact first tick of continuous eligibility.
The reported age saturates at the service deadline, so two pending updates can
share an age even when they became eligible on different ticks. A dormancy
handoff must match the pending update's first eligible tick as well as its
object, recipient, scheduling cut and state-bearing traffic class.

Overload is bounded: stop admission at capacity, preserve control/lifecycle,
coalesce newest replaceable unreliable state, defer lower classes with fairness,
reject reliable queue overflow, then degrade optional frequency/classes and close a
connection that cannot make required progress after its grace window. A slow peer
cannot spend another connection's ledger. Limits never expand and scheduling never
mutates authoritative state.

On the headless full-state route, `ReplicationUpdateWindow::LastReport` holds
one accepted cut per recipient. Counts describe reservations, deferrals and
missed deadlines. Only transport acceptance resets delivery age. At most one
oldest deferred occurrence per cut enters the debugger's 32-entry schedule
history, even when no object fits the current token balance. An obsolete
debugger source cannot redirect observations to a replacement session.

A reservation can also expire without a local handoff. On the next
accepted cut, `overdueHandoffs` counts continuing objects whose previous
selection remains unconfirmed past the starvation limit. The report
identifies the oldest such occurrence, breaking ties by canonical slot.
Read `ReplicationUpdateReport::Recovery()` for the combined response.
It requests resynchronization even if every new reservation fits. The
scheduler's own counters continue to describe only the current budget.
The host owns recovery and must confirm accepted sends before advancing
the cut. A local handoff makes no claim about delivery to the peer.

For replaceable full updates, the current authority may return one
`ReplicationUpdateActivity` per object on each resolution. Each row pins
the current role, exact committed tick and a positive semantic revision.
An unchanged object can skip scheduling only after successful handoff. A
changed revision wakes it immediately. With no acknowledgement of delivery,
a full refresh becomes eligible again at the supplied interval, bounded by
the profile starvation limit. Deferred objects keep their age and still
compete under the same budgets. An empty watch set keeps the original
per-tick route. This cadence never suppresses lifecycle or control traffic.

## Testing and Qualification

Required automated coverage includes:

- valid schema registration, canonical fingerprint/order and rejection of zero,
  duplicate, tombstoned, foreign-owned and overflowed declarations;
- missing codec/type, contradictory policy, unbounded limits and malformed/cyclic
  compatibility translators;
- standalone/server/autonomous/simulated capability matrices and co-located
  listen-server worlds without locality-derived authority;
- valid/invalid standalone/client/listen/dedicated host plans; unsupported package
  modes, process/headless/listener/local-player inference and mutually incompatible
  role capabilities are rejected before world publication;
- rename/reorder/layout changes preserving `FieldId`, with explicit rejection of
  `PropertyPath`, offset, pointer and raw-memory fixtures;
- exact, additive-minor and explicit-major translation plus missing/unknown/
  duplicate/reordered/wrong-type/oversized fields;
- spawn/update/despawn, stale object/scene/session/authority generations,
  disconnect, scene reload and module reload/unload pinning;
- capture/apply owner safe points, dirty hints, atomic apply rejection, queue/work
  overflow, cancellation and shutdown with queued work;
- proof that arbitrary component mutations and generic event publication do not
  replicate without a registered schema and explicit capture/dirty path.
- NonPredicted profiles allocate/schedule no prediction input/checkpoint/replay
  history; prediction descriptors reject incomplete hooks/provider closure.
- Latency/loss/reorder/duplicate inputs, local correction, rollback golden replay,
  history/replay overflow, full resync/degrade and lifecycle generation changes.
- Speculative occurrence deduplication and prohibition of irreversible client-side
  effects during replay.
- renderer-independent profile unit/bound/overflow validation and proof that
  renderer backend/tier/frame rate cannot alter scheduling;
- exact-boundary interest movement, hysteresis/dwell, transition saturation,
  permission/group changes and stable deferred order;
- token/deficit accounting, weighted fairness, rotating connections, starvation
  bounds, queue isolation, unreliable coalescing and reliable overflow;
- sustained saturation degrade/disconnect plus spawn/despawn/profile/scene/session
  generation and shutdown with queued/provider work.

Descriptor, compatibility, record framing and codec parsers receive bounded fuzz/
property coverage. Diagnostics identify stable IDs/versions and safe reasons but
exclude field payloads by default.

## Related Documents

- [ADR-097: Default Real-Time Transport Backend](../../adr/097-default-real-time-transport-backend.md)
- [ADR-098: Protocol, Session and Trust Policy](../../adr/098-protocol-session-and-trust-policy.md)
- [ADR-099: Replication Ownership, Authority and Compatibility](../../adr/099-replication-ownership-authority-and-compatibility.md)
- [ADR-100: Prediction Capability Tiers and Determinism Policy](../../adr/100-prediction-capability-tiers-and-determinism-policy.md)
- [ADR-101: Interest, Priority and Network Budget Model](../../adr/101-interest-priority-and-network-budget-model.md)
- [ADR-102: Runtime Network Modes and Authority Exposure](../../adr/102-runtime-network-modes-and-authority-exposure.md)
- [Networking Architecture](./networking-architecture.md)
- [Scene Runtime](./scene-runtime.md)
- [Gameplay Behavior Authoring](../extensions/gameplay-behavior-authoring.md)
- [Physics Architecture](./physics-architecture.md)
- [Save Game And Persistence](./save-game-and-persistence.md)
- [Application Security Architecture](../security/application-security.md)
- [Observability Performance](../observability/observability-performance.md)


### Inert editor and cook generation capture

`ReplicationMetadataCapture` is the NetworkApi-owned immutable bridge from actual
loaded gameplay generations to editor inspection and offline cook. Its builder
reuses the canonical inventory codec and descriptor snapshot builder, copies all
schema values into engine-owned storage, and owns sorted observed module IDs.
It retains neither a caller snapshot control block nor serializers, native code
leases, Lua VMs, callbacks or providers. Acquired gameplay leases stay local until
the deep copy completes; existing module retirement remains the only unload owner.
Its semantic fingerprint commits independently to policy absence/completeness,
canonical requirements, registered schemas and actual observed module identities.

This additive contract replaces the missing editor/cook handoff: the existing
ProjectGameplayRegistry discovery/reload boundary publishes inspection evidence,
and the actual workspace StartWorldBake captures that same generation. Inspection
never grants admission; unresolved declarations remain opaque editor metadata.
Absent authored settings remain absent. Explicit policy must be Complete for Cook,
including complete empty; Unknown is rejected and Optional transport never implies
disabled networking. Server/Client activation policies retain their separate
pre-Start authority and are not reused for tooling operations.

WorldBakeApplication declares a public NetworkApi dependency for this typed
capture. Requests own immutable capture leases. A separate replication digest in
the project publication fence rejects obsolete results, and the cell cache key
commits to the same capture. The workspace composes each fence from stable base
inputs rather than repeatedly hashing an already derived value. Candidate failure
retains prior registry generations and previously published cook output. Existing
hosts without authored network policy preserve absence; tests and callers that
intend a complete inventory must author it explicitly, never infer it from loaded
schemas or silently upgrade legacy Unknown.


The editor refreshes authored policy at its existing debounced gameplay source-watch
safe point. Unchanged timestamp/size identities retain the same capture without
parsing or deep copies; StartWorldBake and Pump do no project file I/O. External
file edits become authoritative only after this canonical source publication,
consistent with existing gameplay source watchers. Invalid updates retain last-good
metadata and opaque inspection but retain a typed rejection that blocks new cook
and invalidates pending publication. A later valid publication clears rejection
and replaces the fingerprint only if semantic inputs changed. This watch stamp is
an editor input-change hint, not an independent cook or session authority.


A capture with no installed schemas owns a null registered snapshot, matching the
existing declaration-assessment contract. The canonical descriptor builder remains
nonempty-only. Capture fingerprints include an explicit schema-presence marker;
no synthetic empty registry or authored completeness is introduced to represent
missing code or an actual successfully frozen empty gameplay generation.

### Editor registration inspection (NET-008.2)

The project gameplay registry copies field policy, version, limits and exact owner
identity into an immutable editor projection during metadata capture. The behavior
card matches the behavior namespace and stable type ID. Component counts alone
do not establish a component type. Project diagnostics remain separate from
owner-specific fields. The projection holds no leases, defaults, adapters or
live values and exposes no runtime mutation command. A failed source refresh
invalidates visible evidence independently of the last successful cook capture.
Workspace retirement clears the projection.
