# Virtual Texturing Architecture

## Purpose And Decision Authority

Virtual texturing is an optional Post-1.0 runtime vertical slice that decouples
logical texture address space from resident GPU backing. It coordinates cooked page
artifacts, bounded demand, logical residency intent, renderer realization and material
sampling without taking ownership from Assets, Materials, World Streaming, Renderer
or source-domain producers.

[ADR-164: Virtual Texturing Ownership, Product Scope and Capability Tier](../../adr/164-virtual-texturing-ownership-product-scope-and-capability-tier.md)
is the normative ownership, composition, product-scope, capability and lifecycle
decision. Exact identities, numeric bounds, artifact formats, queues, feedback policy
and renderer contracts are assigned to the dependent VTX tickets. Illustrations in
this document do not create a second contract.

## Ownership Summary

| Domain | Owns | Does not own |
|---|---|---|
| VTX API/runtime | Logical identities/generations, bounded demand merge, page choice, feature-local eviction and residency snapshots | Files, material definitions, world cells, native GPU resources or a global scheduler |
| Assets/Pipeline | Source identity, deterministic cook, immutable artifact publication and bounded byte leases | Runtime demand, logical residency or GPU mapping |
| Materials | Authored semantic slots, sampling intent and required/fallback variants | Page priority, physical slots or feedback state |
| World Streaming | Cell relevance, aggregate admission and activation/retirement barriers | Per-page policy or a second VTX state machine |
| Renderer | GPU reservations, physical atlas/sparse backing, uploads, mappings, graph passes and safe retirement | Logical page identity, demand policy or artifact discovery |
| Producers | Source-domain meaning and immutable payload contribution | Global admission, package paths or GPU allocation |
| Host/application | Composition, product policy and effective-tier admission | Feature/runtime state after ownership transfer |

The host composes VTX through typed ports. VTX uses Assets for page bytes, the injected
ADR-010 job contract for bounded preparation, ADR-034 reservations for GPU work and
Renderer requests for realization. It never opens a project/build/cache path, queries a
service locator, creates its own global worker pool or exposes a backend-native handle.

## Data And Runtime Flow

Authored content is deterministically cooked into immutable target/capability-keyed
artifacts. Runtime data moves through generation-checked typed requests:

```text
material/producer/world demand snapshots
  -> VTX bounded demand merge and logical page plan
  -> Assets page-byte lease
  -> Renderer admitted upload and mapping
  -> VTX generation-checked residency commit
  -> immutable residency/binding projection
```

Demand is evidence, not authority. Renderer completion becomes visible only when it
matches the active VTX generation and all required leases/readiness records. Workers
may prepare immutable data, but VTX owner safe points commit logical state and Renderer
safe points mutate GPU state.

Replacement admits old/new peak overlap and publishes atomically. Cancellation
invalidates the operation/generation before late completions arrive. Stale work releases
its asset leases and reservations without publication. Physical slots and resources are
reused only after the relevant GPU work and dependent leases retire.

## Source, Artifact And Page-Store Model

[ADR-165: Virtual Texture Source, Cooked Artifact, Page Store and Cache Ownership](../../adr/165-virtual-texture-source-cooked-artifact-page-store-and-cache-ownership.md)
is the normative source/cook/storage decision. Assets owns tracked source identity,
generic cook scheduling/cache/staging, atomic generation publication, packages and
runtime byte leases. VTX import/cook owns page geometry, mip/tail, border, color,
encoding and deterministic aggregation semantics.

The CPU-only `HoroEngine::VirtualTextureImport` contract accepts one tightly packed,
decoded level-zero image. Schema 1 uses R8 for masks and RGBA8 for linear color,
sRGB color or tangent-space normals. The caller supplies immutable pixels for the
duration of validation and retains ownership. The resulting plan contains geometry,
source identity, settings and a copy of the exact target profile. The host must
recheck both revisions before publication.

A page has a power-of-two interior edge from 64 through 512 texels and a border
from zero through half the edge. Partial pages use clamp or repeat addressing.
A full chain halves both dimensions with integer division, clamping each to one.
The importer counts every partial page and level against the supplied profile.
Lossless encoding requires explicit profile support. Validation does not decode
files, register codecs, write cache entries or publish assets.

`HoroEngine::VirtualTextureCook` measures staging requirements before extraction.
The worker writes raw pages in ascending mip, page row and page column order. Each
page includes its full border. The same addressing rule fills partial interiors
and borders across page seams. The host owns the input, output and one reusable
first-mip scratch buffer. Only a successful result admits the measured output
prefix. Cancellation invalidates both staging buffers.

Schema 1 uses integer box filtering. The last footprint incorporates any odd
trailing row or column. R8 masks, linear color and straight alpha use rounded
arithmetic means. sRGB channels use a fixed 16-bit linear-light table and select
the nearest code to the exact mean, rounding ties upward. Recook sRGB textures
with reduced mip levels using extraction algorithm 2. Base-only and single-texel
textures retain their existing settings keys.
Tangent normals use signed RGB sums normalized to unit length
before quantization, with positive Z as the fallback for exact cancellation.

`PageEncoding::Resolve` selects raw storage or zlib-wrapped DEFLATE at level 6
for the exact target. The target accepts both decoded layouts by default or
can restrict admission to R8 masks or RGBA8 color and normals. Unsupported
layouts and lossless requests fail before extraction. No channel conversion
is implicit. The capability word retains lossless support in bit 0 and the
profile’s layout policy in bits 1–2, preserving the original default keys. The effective settings
digest includes the schema, source revision, image semantics and dimensions,
filter and page geometry, profile limits and revision, target name, codec,
algorithm version and encoder version. The Assets host combines this digest with
the source, metadata, dependencies and toolchain when constructing the cook key.

Encoding and decoding use disjoint, caller-owned staging. Stored length and
digest are checked before decoding. The decoder requires complete consumption of
the encoded stream and validates the exact raw page size and digest before the
caller may publish a result. Receipts belong to the selected generation.

One immutable cooked generation contains a root manifest and canonically ordered,
bounded page-pack artifacts. A logical page is the independently requested and
verified content unit; a pack is the range-addressable Assets storage unit. Pages are
not independent authored assets or mutable side files. The manifest is the sole
membership/order authority and records exact pack/page ranges, costs and digests.

The V1 CPU cook worker returns an immutable `PageGenerationLease`. The
`core.vtx` root and `core.vtx.pack` artifacts use the generic Assets envelope
and CacheKeyV2. The host supplies the exact dependency and toolchain fingerprint.
V1 derives each pack ID from SHA-256 of the fixed domain `horo.vtx.pack.v1`,
the 16-byte source ID and the little-endian 64-bit pack ordinal. A collision
within the generation fails the cook. Group size is an explicit key input.

The root payload starts with `HOROVTX1`. Its ten little-endian 32-bit fields are
version, width, height, page edge, border, semantic, address mode, mip policy,
codec and pages per pack. Five little-endian 64-bit fields follow for source
revision, target profile revision, decoded page bytes, pack count and page count.
Two SHA-256 digests identify effective settings and dependency evidence.

Each 88-byte pack entry contains its ID, cache key, complete envelope digest
and 64-bit payload length. Each 100-byte page entry carries three 32-bit
coordinates (mip, column, row), three 64-bit values (pack ordinal, payload
offset, stored length) and the stored and decoded SHA-256 digests. Ranges
are contiguous in canonical order. The root is cached last. Individual cache
writes have no authority to advance the published generation.

An optional prior generation lets the worker reuse encoded bytes at the same
coordinate when the raw digest, codec and page extent match. Equal pages in a
single cook share encoding work. All ranges remain disjoint. The worker decodes
each reused stream, compares every raw byte and writes the new settings digest
before sealing fresh envelopes. Warm and cold cooks produce identical artifacts.

`RecoverPageCache` compares the root and every referenced pack against a
sealed source cook. It never uses cached counts or offsets to allocate or
read page data. An absent entry, mismatched envelope or incompatible manifest
version triggers a complete rebuild into a separate host-provided cache.
The worker writes the root last and verifies the entire replacement by reading
it back. Storage errors and cancellation leave selection with the host.
The host must supply distinct storage authorities and recheck source freshness
before adopting the replacement. Without a trusted generation, recook from
tracked pixels into a fresh cache. Unknown schemas are never edited in place.

The runtime `PageProvider` pins a single validated generation in memory.
Opening it requires a host-selected, bounded `IAssetProvider` pinned to
one publication or package. When a cook lease exists, `Create` compares
each published envelope with that sealed texture. After a restart, `Open`
takes the host's trusted root asset ID and manifest envelope digest,
dependency fingerprint, target profile and budgets. It loads the manifest
once and derives the pack IDs from the root and their ordinals. It checks
the entire V1 inventory against the source geometry, profile, cache keys
and canonical mip, row and column order. Every pack must be partitioned
exactly. Each page must pass stored and decoded digest checks before use.
No decoded source image, previous lease or cache service is required.

The generation budget covers retained envelopes. The host also budgets
for the provider's bounded input buffers, decoded manifest, one temporary
pack payload, the page index and one decoded scratch page. This eager
worker path reads the whole selected generation before admission.
Cancellation or a missing, stale or invalid artifact discards the private
candidate. The host rechecks selection before replacing the active provider.
Only this texture's IDs are indexed. No provider lookup occurs after admission.
During binding preparation, `Describe` checks a durable VTR1 slot and its
host-qualified tier against the same settings used at source import. The
returned snapshot contains the target profile, geometry, semantic, pixel
layout, codec, page size in bytes, active limits and manifest digest. It
retains no source pixels, provider or pack bytes. The owner must check
freshness again before consuming a prepared binding.

The persistent asset ID and manifest digest identify content. A live
`PageGenerationId` additionally identifies one opening of the provider.
Reopening byte-identical content issues a distinct identity. Requests and
results copy this weak identity without extending the lifetime of the packs.
A worker completes a move-only reservation against its provider identity,
coordinate and operation ID. At the owner safe point, `Matches` checks the
current pending request, provider lifetime and exact decoded byte count
before accepting the result. Full Assets loads and page reservations share
one outstanding limit. Decoded pages and whole envelopes have separate byte
limits. Completing or dropping a handle releases its slot. Shutdown rejects
new work and invalidates queued reads. Already returned bytes belong to the
caller. The host chooses which published generation to install and schedules
decoding off the frame thread.

For scheduled CPU reads, the host supplies a bounded Foundation job system
to `ReadAsync`. One background job verifies and decodes one page. Its
reservation covers queue time, execution and unconsumed output. The owner
may inspect progress and poll with the current provider and pending request.
An empty successful poll keeps the job pending. Delivery checks cancellation
and freshness again even after the job succeeds. Dropping the handle revokes
delivery. A queued callback holds only a weak reference, and a running worker
pins the generation until it returns. The host owns scheduler shutdown and
any subsequent upload or transcode.

### Choosing a pending CPU read

For one host-granted read, decode and completion slot, call
`DispatchPageRead` with a bounded queue of coalesced pages from the same
opening and reservation. Keep the queue in ascending mip, row and column
order. Keep the initial enqueue tick on retry and supply one eligible
consumer per page. Recompute the leading consumer if it cancels.

The owner checks the complete queue before submitting work. Cancelled
demand and pages exceeding the remaining decoded allowance are ineligible.
Among eligible entries, required content wins. Each full aging interval adds
one priority point up to 255. Older entries win equal priorities, followed
by canonical page order. Aging never changes criticality. An empty successful
selection means no live demand. A capacity failure leaves work pending.

Only a successful dispatch transfers the selected index and a live read
group. Remove that entry, join its other consumers and charge the read to
the original allowance. All other entries retain their age. The host owns
accounting and retirement. A retry must supply the current grant and epoch.

### Sharing a CPU decode

The VTX owner can use `HoroEngine::VirtualTextureDemand` to hold one
`PageReadGroup` per pending operation. Match the exact provider opening,
coordinate, output ceiling, owner operation, descriptor and device generations,
and reservation identity and generation. A different scope requires separate
admission. The host budgets groups, one decoded page each, and a fixed consumer
limit per operation. `Begin` reserves all consumer slots before submitting the
single job. Existing direct provider reads keep their original queue semantics.

Serialize `Join`, `Poll` and `Shutdown` with provider selection. Joining the
same consumer ID and token twice is idempotent. Cancel through the individual
token. The ID remains charged until the operation ends to prevent stale rebinds.
Poll at the owner safe point even when all demand may have cancelled. The final
cancellation stops the underlying job there. An empty successful poll retains
the provider slot. Terminal delivery transfers one decoded buffer and the live
consumer list exactly once. The owner retains the decoded byte charge until
the last consumer releases the buffer.

For deferred use, keep the move-only delivery alive. Its detached
`DecodedPageSnapshot` records the exact scope, decoded bytes and consumer
count at delivery without keeping storage or the provider alive. At each
owner safe point call `Borrow` with the current provider, current host scope
and original consumer registration. Discard the span before leaving that
safe point. Reopening identical content, replacing a reservation or cancelling
a consumer invalidates its access. This establishes only the Decoded stage
of ADR-166. Mapping and residency require their own later acknowledgements.

At the owner safe point, `SelectDecodedPageVictim` checks the entire bounded
inventory against the current opening and reservation. Only explicitly disposable
CPU deliveries past the idle interval are eligible. Lower priority, older demand
and canonical page order break ties. Recheck scope and pins before retirement.
A selection gives no capacity credit and never retires a renderer resource.

Use `AggregatePageDemand` before building the pending queue. Give each
observation its original view, frame, provider and revision. The caller owns
one scratch entry per sample. Keep the result only until scratch reuse.
Frequency sums and peak coverage are independent of sample order. Optional
overflow keeps the most frequent pages, breaking ties by canonical coordinate.
Check source completeness and local omission counts separately. Required
observations fail closed on either kind of loss.

For an existing pending page, `ScorePageDemand` checks the observation age
and current read scope. Version one adds half the coverage, the integer base-two
logarithm of frequency, mip capped at 31, one eighth of motion confidence and
a signed bias. Clamp to 0 through 255 and keep the previous priority inside
the configured band. A prefetch suggestion covers only this optional page.
It cannot bypass admission or change the required flag.

Use `AggregatePageHints` with already projected owner snapshots. Match
the view, origin generation and ordered owner list against the current
host selection. A changed producer revision or expired window invalidates
the batch. Keep owner receipts and scratch alive while using the result.
Projection from camera or world coordinates remains with the producer.

Call `SelectPageFeedback` once per ordered source frame. Supply explicit
gaps, current hint evidence from the same view and the last accepted history.
Use separate scratch for observations and hints. On late or incomplete
feedback the optional policy selects a capped prefix of the current hints.
The required policy suspends immediately. Monitor consecutive overflows,
readback failures and starvation. Reset history at a stream or policy change.
These CPU decisions never wait on a renderer or retry readback.

Copy `FeedbackDecision::diagnostics` before reusing observation storage.
It separates duplicate samples, local candidate truncation and source loss.
`droppedHints` counts only the additional fallback cap. A selected candidate
is not a submitted read. Keep these aggregate counts separate from provider
and renderer events. Do not label metrics with page or view identities.

Capture `Retirement()` on the job or group before dropping the handle.
Cancellation alone cannot return the CPU reservation. `IsRetired()` observes
destruction of the reserved read and any undelivered output. Continue to
charge delivered bytes separately until disposal. The signal never transfers
a shared charge or releases a World Streaming lease.

### Provider replacement and publication

For CPU replacement the host serializes access to one `PageProviderSlot`
per logical texture. `Begin` reserves the sole candidate under the remaining
envelope budget. `Prepare` runs on a worker against one bounded publication.
The host supplies a fresh selection to `Commit` at its safe point. A changed
selection, cancelled update or failed load leaves the current provider
unchanged. Successful commit revokes the old provider. Pending reads keep
retired bytes charged until they finish or are dropped. While they drain,
a third generation cannot start. Shutdown requests cancellation and closes
admission. The host checks `Drained` after dropping detached updates and
reads. This controls CPU page access only. Renderer readiness and device
recovery remain separate owner responsibilities.

The application adapter `PublishVirtualTexture` accepts a host-owned Assets
writer lease and a final source/profile freshness guard. It compares all prior
root and pack envelopes against the locked current inventory. Missing or changed
artifacts and collisions with unrelated IDs fail the replacement. It removes
obsolete packs, carries unrelated bytes unchanged, sorts the complete inventory
and delegates the atomic pointer replacement to Assets. Earlier leases remain
readable after replacement, cancellation or failure.

Runtime pins an exact published/package generation and requests finite ranges through
an Assets-owned provider port. Local filesystem, archive, memory/test and future remote
providers have the same semantics. VTX never constructs paths, asks for an ambient
"current" generation, enumerates storage or combines packs from different generations.

During release staging, `Application::StageVirtualTextureArchive` receives
the exact verified Assets generation, the release owner's root chunk plan
and a sealed cook lease per selected virtual texture. It adds each texture's
packs to the same chunk as the root, checks all selected envelopes against
the build output and delegates canonical packaging to `BuildAssetArchive`.
Unselected assets stay outside the package. Explicit pack membership,
duplicate roots, missing packs and mixed generations fail before the owner
receives any bytes. The owner signs the expanded plan with the archive
and rechecks the supplied cook manifest digest before publishing.

For a dedicated server or a headless product the host instead calls
`StageNonVisualArchive`. It accepts ordinary roots and explicit replacements
for optional texture slots. Each replacement names a cooked ordinary texture
or material and its exact envelope digest. Staging checks each choice against
the full inventory before collecting members. Slots in one chunk may share
the same ordinary asset. Cross-chunk duplication still fails ownership
validation. A missing, changed or mistyped
fallback fails staging. A required VTX root without an alternative also
fails. Client packs remain excluded even when present in the shared build
output. Client and dedicated-server archives are staged separately.

The cook cache, published generation, provider byte cache, VTX decoded-page cache and
Renderer physical-page cache are distinct owner/lifetime domains. Eviction in one does
not imply publication, invalidation, unmapping or capacity release in another.

### CPU asset qualification

Build and run `HoroVirtualTextureImportTests`, `HoroVirtualTextureCookTests`,
`HoroVirtualTextureArtifactTests`, `HoroVirtualTexturePublicationTests` and
`HoroVirtualTextureProviderTests` from the headless configuration. Every case
must pass. The following gates cover the V1 CPU path.

| Workload | Acceptance evidence |
| --- | --- |
| Clean and incremental cooks | Identical root and pack bytes for three 64-texel mask pages with one changed page, raw and lossless codecs, and target IDs `headless-null`, `linux-x64` and `windows-x64`. A disabled codec fails before cache writes. |
| Cache recovery | Truncation, incompatible version, invalid offset, missing root or pack and wrong hash rebuild exact bytes. Interrupted writes can retry. Read errors and failed read-back never select staging. |
| Publication | An injected pointer rename failure leaves the prior selection usable and denies access to the candidate. A committed replacement rejects the old request digest while an earlier pinned worker can finish. |
| Worker pressure | Eight simultaneous requests for two slots admit exactly two and release both. Abandonment, move assignment, cancellation and repeated shutdown leave no extra reservation. |
| Provider churn | Run `HoroVirtualTextureProviderTests "[churn]"` with two 1024 × 1024 mask images, 256 pages each, four slots and eight alternating installations. Require nine envelope reads per installation, 2,048 exact page deliveries, 512 busy responses and no stale acceptance. Held reads must block a third generation until retirement and drain at shutdown. |
| Headless admission | An empty provider receives zero calls for an unconfigured target, missing revision, zero profile budget or insufficient envelope inventory. Rejection leaves the replacement slot available for a valid selection. |
| Provider scope | Missing and mismatched envelopes fail admission. Unrelated IDs stay inaccessible, even when present in the selected Assets provider. |

Target IDs exercise deterministic serialization on a CPU host. Native operating
system and archive-provider qualification remain with Assets platform owners.
The project host must supply a pinned provider, enforce root confinement and
coordinate installation. Renderer owners qualify hardware residency separately.
Passing the CPU suite alone cannot enable those capabilities.

### Headless troubleshooting and support checks

Select a target profile before cooking. Match the decoded channel layout to the
semantic, enable only supported codecs and budget all pages, including partial
edges and borders. When the source or profile revision changes, validate again
before publishing. Retain the previous published generation until the new one
passes validation. A failed candidate is never a reason to clear the live cache.

| Symptom | Check | Owner action |
| --- | --- | --- |
| Unsupported slot | Compare the required tier, semantic, addressing and mip policy with the admitted descriptor. | The host can select a separately admitted conventional asset when content policy allows. Reject a required mismatch. |
| Read queue full | Inspect `ReadPressure()` and the page byte limit. | Defer optional demand. Do not retry synchronously or refund a cancelled job before retirement. |
| Late or missing feedback | Inspect the source frame, consecutive gaps and overflow counts. | Use only bounded current hints for optional feedback. Suspend when required feedback is unavailable. |
| Stale page after replacement | Compare the live opening, owner generation and reservation with the original scope. | Drop the old result and obtain a fresh binding. Matching bytes alone cannot authorize reuse. |

Run these commands from the headless build directory after building the test targets.

```sh
./bin/HoroVirtualTextureProviderTests "[tier-matrix]"
./bin/HoroVirtualTextureProviderTests "[churn]"
./bin/HoroVirtualTextureDemandTests
./bin/HoroTerrainVirtualTextureTests
```

The tier matrix checks two required tiers against three supplied admissions.
Only Atlas with Atlas and Sparse with Sparse yield descriptors. All six
combinations must leave the read count unchanged. This tests matching of
host declarations, never physical support. The demand suite uses synthetic
CPU evidence. Its pressure case runs 256 frames of 96 samples with two
candidate slots and one fallback hint. Require zero owner-thread C++ allocation
requests during that loop and zero outstanding reads afterward. This excludes
native allocator overhead, setup and other threads.

The CPU interfaces above expose inspection data to a host. They do not
establish an interactive debug overlay, capture controls or an authenticated
flush command. Treat these controls as unverified. Renderer owners must
qualify readback, sampling, upload, device loss and retirement on each
target. Release owners must supply workload thresholds and native evidence
under ADR-170. Atlas and Sparse remain **Unqualified** from headless runs,
including when every command above passes.

## Memory And World-Streaming Boundary

[ADR-034: GPU Memory and Residency Ownership](../../adr/034-gpu-memory-and-residency-ownership.md)
owns GPU allocation, reservations and pressure policy. VTX selects disposable pages
within an admitted allowance; Renderer owns native atlas/sparse backing and safe mapping
execution. Evicting a logical page from an allocated atlas frees a slot, not physical
heap capacity.

For streamed worlds, VTX consumes World Streaming's aggregate reservation through a
host-composed adapter. Neither VTX page eviction nor Renderer pressure independently
evicts a world cell. Activation-critical page failure participates in the cell barrier;
optional content may use only a fallback variant admitted before activation.

[ADR-166: VTX Feature-Local Residency and Eviction Within Global Reservations](../../adr/166-vtx-feature-local-residency-and-eviction-within-global-reservations.md)
defines the execution boundary. World Streaming/host policy owns global CPU, I/O,
decoded/staging memory, GPU, queue and frame-work admission. VTX may merge demand,
prioritize, pin and evict pages only inside a generation-scoped multidimensional
reservation. Renderer separately owns physical GPU claims and retirement.

Pins are typed owner leases, not booleans. Repeated compatible demand coalesces, shared
pages retain one charge identity plus consumer leases, and only unpinned disposable
pages are eviction candidates. Eviction first revokes logical availability, then waits
for Assets, worker, snapshot and Renderer acknowledgements. `Evicting` state remains
charged; cancellation or page-table removal alone never refunds capacity.

## Feedback, Camera Hints And Prediction

[ADR-167: VTX Feedback, Readback, Prediction and Camera-Data Ownership](../../adr/167-vtx-feedback-readback-prediction-and-camera-data-ownership.md)
owns this boundary. VTX contributes a bounded semantic feedback plan. Renderer owns
render-graph placement, GPU feedback/compaction/copy resources, asynchronous readback
and retirement, then publishes immutable delayed observations with exact texture,
device, frame and view generations.

Camera/view owners publish immutable per-view snapshots with explicit cut, teleport,
origin-rebase, projection and dynamic-resolution discontinuities. Producers publish
typed bounded hints with provenance. VTX retains neither live Camera/Scene pointers nor
producer containers and cannot select camera authority.

VTX deterministically merges observations and predicts bounded demand candidates.
Feedback and prediction are evidence only: candidates still pass ADR-166 coalescing,
pin, priority and reservation policy. Missing/sampled/overflowed/cancelled observations
carry explicit completeness; normal frames never wait for readback or allocate a larger
buffer in response to overflow.

## Renderer Realization And Material Sampling

[ADR-168: VTX GPU Page Table, Physical Cache, Shader and Material Ownership](../../adr/168-vtx-gpu-page-table-physical-cache-shader-and-material-ownership.md)
defines the realization boundary. VTX emits finite generation/revision-scoped logical
map/unmap intent without physical slots or handles. Renderer owns page-table and
atlas/sparse resources, uploads, mapping, descriptors, graph work, synchronization and
GPU-safe retirement, then returns a backend-neutral completion.

`Atlas` and `Sparse` realize one canonical sampling contract and are admitted/
qualified independently. A frame captures one immutable binding snapshot; upload
finishes before mapping visibility, unmap precedes physical reuse, and old resources
remain leased through every submitted reader. No partial mapping revision is visible.

Materials own semantic VTX slots, sampling intent and cooked required/fallback
variants. They serialize no descriptor index, physical coordinate or native handle.
Shader variants are produced offline under ADR-035; a page miss may emit bounded
feedback and use a declared fallback, but cannot compile, allocate or mutate mappings.

### Authored virtual texture reference

A document owner may embed the fixed 24-byte `VTR1` field for a required slot.
The four ASCII header bytes precede the persistent 16-byte Assets ID. The
final four bytes encode semantic (mask, linear color, sRGB color or tangent
normal, numbered 0–3), address mode (clamp 0 or repeat 1), mip intent
(base only 0 or full chain 1) and required tier (atlas 1 or sparse 2).
Unknown versions and extra bytes fail before resolution.

The Assets owner resolves the stable ID and supplies the selected import
source, current revision and target profile. `ResolveTextureReference` checks
the exact sampling settings and independently admitted tier before returning
a detached plan. Source replacement and profile changes require revalidation.
No source revision, page address, physical resource or residency state is
serialized. Materials remain responsible for choosing a fallback variant.

## Immutable Generic Producer Inputs

Use `TextureCookInput::Capture` on a worker when a material slot outlives the
source callback. Supply a stable decoded image for the call, the authored
`TextureReference`, the admitted tier and the exact operation, source revision
and dependency fingerprint. Each lease owns one validated image bounded by
`TargetProfile::maxSourceBytes`. The host budgets concurrently retained leases,
including both images during an edit.

`ReplaceRegion` creates a new revision from one tightly packed level-zero
rectangle. Changing the material, settings, dependencies or target requires
a new capture. Cook regenerates the full mip and border closure, allowing
the existing store to reuse verified byte-identical pages. A cancelled edit
leaves the old lease intact. Before publishing, the Assets host must match
the lease revision and profile to its pending operation and consume that
operation once. No lease changes an active publication.

## Terrain Layer Masks

`HoroEngine::TerrainVirtualTexture` exposes the worker operation
`TerrainVirtualTexture::CaptureLayerMask`. Pass the current canonical source
and layer-set bytes, their independent Assets digests, the dataset and revision,
and a stable `TerrainLayerId`. The Terrain codec validates both files and the
complete channel order. The selected layer must be exactly representable in
the V1 R8 mask format. Each UNORM16 value must be divisible by 257. Other
weights return `Unsupported` without rounding or changing Terrain blend rules.

Use a separate derived texture asset and provide the current project, toolchain
and material dependency fingerprint. Budget the bounded Terrain decode, a byte
per sample for projection and the detached lease during capture. After a
committed edit, capture again with a fresh operation. Use the resulting
`Revision().dependencyFingerprint` in the cook options and supply the previous
generation for verified page reuse. The source and layer-set digests cover the
entire authored surface. Full recapture includes mip and border dependencies
and preserves earlier leases. The host checks the current operation, revision,
dependencies and profile again before publication.

## Producers, Packaging And Servers

[ADR-169: VTX Producer, Terrain, World Streaming, Packaging and Server Ownership](../../adr/169-vtx-producer-terrain-world-streaming-packaging-and-server-ownership.md)
defines producer and product integration. Generic texture/material and Terrain adapters
capture exact immutable source/dependency generations and return detached canonical page
inputs or bounded runtime hints. They never push mutable pages, paths or live domain
objects into VTX. Terrain remains canonical Terrain authority; VTX pages are derived
visual artifacts.

World Streaming requests VTX readiness inside its cell reservation and alone commits or
evicts the aggregate cell. Release walks typed published dependencies to include exact
VTX manifests/packs, Material/shader variants and every allowed fallback. It never scans
cook caches or page directories.

Dedicated/headless runtime products resolve VTX to `Unavailable` and exclude client-only
page packs, GPU variants, feedback and residency. Listen servers include them only for
the explicitly composed local graphical client scope. Cook/validation tools may use
non-rendering VTX contracts without advertising server runtime support.

## Settings, Tooling And Qualification

[ADR-170: VTX Settings, Diagnostics, Capture and Qualification Ownership](../../adr/170-vtx-settings-diagnostics-capture-and-qualification-ownership.md)
defines typed preflight, immutable VTX/Renderer snapshots, low-cardinality telemetry,
authorized commands, finite private captures and native release evidence. UI, CLI and
MCP use the same queries/commands and never inspect mutable/native state.

Page/texture/cell identities are prohibited metric dimensions; detail uses paginated
snapshots, sampled events or explicit captures. Captures exclude paths, payload bytes,
raw camera trajectories and native handles by default. Null tests prove contracts only;
Atlas/Sparse product claims require target/backend/tier native qualification.

## Capability And Product Scope

VTX uses feature-local tiers:

| Tier | Meaning |
|---|---|
| `Unavailable` | VTX assets are rejected; supported ordinary texture/material variants remain available |
| `Atlas` | An explicitly budgeted physical atlas and logical page-table path is implemented and admitted |
| `Sparse` | Qualified native sparse/tiled backing satisfies the same VTX semantics |

Content policy (`Required`, `OptionalWithFallback`, `Disabled`) is separate from the
tier. Effective support is the intersection of compiled implementation, selected
backend/device operations, formats and limits, budgets, shader/material variants,
cooked artifacts and product policy. Backend names, profile ranks and extension bits do
not prove support. Sparse-to-atlas fallback requires independent atlas admission.

Horo 1.0 does not require VTX. VTX runtime delivery remains Post-1.0 and depends on the
RND-010.9 sparse/atlas residency foundation. Headless and dedicated-server hosts do not
initialize GPU residency; validation/cook tools may compose narrow non-rendering
contracts explicitly.

## Unsupported Shortcuts

- direct runtime filesystem/cache-path access or loose-file discovery;
- process-global VTX schedulers, renderer selection or memory ledgers;
- backend/API names and native handles in public/persisted contracts;
- runtime cooking or shader generation after a page miss;
- silent capability, quality or content fallback;
- unbounded work/queues, normal-frame blocking waits or frame-index-only reuse; and
- debug UI state acting as runtime authority.

Failures are typed and observable, including unsupported composition, missing artifacts
or variants, invalid descriptors, capacity, stale generation, cancellation, I/O,
decode, renderer admission, upload/mapping, device loss and stalled retirement.

## Related Documents

- [ADR-164: Virtual Texturing Ownership, Product Scope and Capability Tier](../../adr/164-virtual-texturing-ownership-product-scope-and-capability-tier.md)
- [ADR-034: GPU Memory and Residency Ownership](../../adr/034-gpu-memory-and-residency-ownership.md)
- [Virtual Texturing Debug UI Reference](../../../mock-studio/designs.md#architecture-runtime-virtual-texturing-debug)
- [Rendering Architecture](./rendering-architecture.md): virtual texture realization and passes
- [Material And Shader Model](./material-and-shader-model.md): semantic virtual-texture slots and variants
- [Asset Pipeline](./asset-pipeline.md): cooked artifacts and bounded byte access
- [World Streaming Architecture](./world-streaming-architecture.md): aggregate admission and cell barriers
- [Terrain And Foliage Architecture](./terrain-and-foliage-architecture.md): typed producer integration
- [LOD And Culling Architecture](./lod-and-culling-architecture.md): bounded demand inputs
