# XR Architecture

## Purpose

This document defines Horo Engine's virtual reality, augmented reality, and
mixed-reality architecture. It owns the engine-facing XR contracts for runtime
composition, session lifecycle, views, tracking, input, presentation,
interaction, diagnostics, and qualification.

OpenXR is the first runtime backend. It is not the public engine API, and OpenXR
handles or extension types do not cross Horo-owned subsystem boundaries.

## Current Status

The repository includes the private `HoroXROpenXR` backend. OpenXR-enabled Vulkan
Editor builds compose it through `HoroOpenXRApplicationHost` for Setup and Play.
The simulator exercises the shared runtime contracts with deterministic inputs.
The [XR release qualification guide](../../guides/xr-release-qualification.md)
defines the physical evidence required to claim support for each device, runtime,
platform, and connection mode.

The backend-neutral `HoroEngine::XRCoreApi` contract owns the
Horo XR contract version, generation-safe system/session/space/view/action/device
identities, immutable fixed-size system capability snapshots, finite hard limits,
pre-dispatch admission, coordinate and time-domain pose evidence, and immutable
bounded tracking snapshots with canonical device/pose queries. Tracking publication
copies only after complete validation; frame-hot queries remain allocation-free and
never reuse lost evidence. The target also owns the `horo.xr` error descriptor contribution. It does
not discover or activate an XR runtime and therefore does not constitute OpenXR,
platform, headset, or product-profile support.

`HoroEngine::XRRuntime` now implements the backend-neutral session lifecycle
boundary, not a concrete OpenXR runtime. Host composition supplies the selected
resource port and immutable capability evidence. A private session candidate
is admitted against the host's exact current system and capability revision, so
retained evidence cannot re-activate a replaced runtime. The candidate then
prepares ordered resources before Ready publication; failure retires completed
candidate stages in reverse order and leaves an existing generation published.
Native events alone advance Running/Visible/Focused/Stopping/Lost, and loss or
replacement fences retained session identities before downstream admission.
Activation/replacement/shutdown are host lifecycle operations, not frame work.
The isolated `xr-runtime` developer profile builds the backend-neutral
contracts and fake-runtime tests without a native loader. The view plan is
owned by `HoroEngine::XRViewPlan` and uses the portable render-surface types.
`HoroEngine::XRRuntime` consumes that plan for frame lifecycle and
reprojection. `HoroEngine::XRApi` still exports the view plan for existing
consumers and owns the render-side light and multiview projections.
Consumers of those projections link `HoroEngine::XRApi` explicitly.

`XRFeatureNegotiation.h` resolves the two version-one requirement sets against
one immutable system capability publication before the canonical lifecycle resource
transaction and Ready publication.
Its fixed-size plan records required, enabled optional, explicitly disabled, and
declared baseline-projection fallback decisions with exact system/revision and finite
limits. Post-one feature requests fail unsupported even if discovery reports them.
The added closed capability IDs advance the Horo XRApi minor contract to 1.1; an older
1.0 producer cannot claim the expanded profile evidence without migration.
`XRSessionLifecycle::Activate` accepts only a complete negotiated plan, revalidates
its owner/revision/evidence, and publishes that plan atomically with the session after
all resource stages succeed. The previous single-capability activation argument was
removed; callers must negotiate first and treat absence of a plan as preflight failure.
The selected resource port receives that exact plan during each preparation stage;
it does not rediscover features or choose an implicit native fallback.
The host must still combine real selected-backend, Renderer, Input, Platform and
product-policy evidence before constructing the snapshot; these contracts alone do
not claim a production OpenXR backend or qualified product tuple.

OpenXR discovery has an explicit private ordering constraint: reference-space and
swapchain-format enumeration requires an actual native session. The selected backend
may therefore prepare one unpublished native session against its retained verified
installation, actual instance/system discovery, selected graphics binding and current
host attempt. This preparation issues no Horo session identity, capability availability,
Ready state or frame authority. Mandatory owner/attempt fences surround native work and
census borrows; failed destruction retains native children and loader ownership until
explicit successful retirement. Pre-session discovery must never fabricate space or
format observations to satisfy feature negotiation.

After actual session census and renderer/product admission form a complete plan,
`XRSessionLifecycle` remains the sole Horo session candidate/generation issuer. Its
existing resource transaction binds and activates the same prepared native session
against that issued identity and complete plan. Reused or stale attempts cannot rebind
it. This private ordering does not add a second lifecycle, device, frame queue or clock.
The existing complete-input native `Create` entry point retains its initial full
validation and uses the same native preparation/activation/rollback implementation.

[ADR-157](../../adr/157-xr-ownership-runtime-composition-and-capability-tier.md)
is the normative foundation for XR module ownership, host composition, typed
capability admission, 1.0 profiles, unsupported paths and lifecycle. The sections
below specialize that authority; downstream decisions may add exact schemas and state
machines without moving ownership into Platform, Renderer, Input, Platform Services or
post-processing.

[ADR-158](../../adr/158-openxr-loader-backend-packaging-and-host-composition.md)
specializes the first-party OpenXR target/package boundary, verified loader input,
application composition and platform-specific loader policy. Loader discovery does not
constitute product support, and the backend is not an ambient ExtensionHost plugin.

[ADR-159](../../adr/159-xr-action-tracking-and-input-projection-ownership.md)
specializes native action, tracking snapshot, Input projection, fixed-tick, gesture,
haptic and privacy ownership. Input never polls OpenXR, and presentation-late tracking
never rewrites committed simulation input.

[ADR-160](../../adr/160-xr-rendering-openxr-compositor-and-renderer-ownership.md)
specializes runtime-driven N-view admission, swapchain/external-resource leases, frame
and layer submission, auxiliary targets and XR render-quality plans. XROpenXR owns native
frame/compositor calls; Renderer owns Horo graph/GPU work and completion evidence.

[ADR-161](../../adr/161-xr-interaction-runtime-ui-locomotion-and-accessibility-ownership.md)
specializes the XR evidence-to-intent boundary across Input, Runtime UI, gameplay,
Character, Camera and Accessibility. XR never owns UI focus or authoritative movement,
and baseline comfort semantics are independent of renderer/device tier.

[ADR-162](../../adr/162-mixed-reality-ownership-privacy-and-capability-tier.md)
keeps passthrough, anchors, scene understanding, hit tests and light estimation as
independent post-1.0 families with purpose-bound privacy. Native providers, Horo
snapshots, derived domain realizations and durable storage remain separate owners.

[ADR-163](../../adr/163-xr-tooling-diagnostics-privacy-and-qualification-ownership.md)
separates portable project intent, effective runtime snapshots, editor tooling,
Observability/captures and release evidence. Metrics use finite dimensions, and runtime
compatibility never substitutes for physical-device qualification.

[ADR-172](../../adr/172-immersive-agent-ownership-authoring-mode-and-risk.md)
specializes the optional developer-only immersive Editor AI consumer. XR supplies
validity- and generation-checked poses, rays, gaze and actions as bounded evidence;
it does not interpret agent intent, approve proposals, own editor transactions or
expose the capability in packaged games.

## Ownership

```text
application composition
  selects XR backend, renderer backend, platform host, and project policy
          |
          v
XR runtime frontend
  capabilities, sessions, spaces, frame lifecycle, bounded snapshots
          |
          +------> OpenXR backend
          |          loader, instance, system, session, actions, swapchains
          |
          +------> Renderer
          |          external images, N-view extraction, passes, synchronization
          |
          +------> Input
          |          canonical actions and neutralized device state
          |
          +------> Runtime UI / Interaction / Accessibility
          |          world-space UI, locomotion, comfort, focus
          |
          +------> Editor diagnostics
                     setup, inspection, capture, qualification evidence
```

Required boundaries:

- The composition root selects the concrete XR backend before session and
  presentation resources are created.
- The XR frontend owns engine-visible session, space, frame, capability, and
  device identities.
- The OpenXR backend owns native loader, instance, system, session, action,
  swapchain, composition-layer, and extension state.
- Renderer owns rendering work and GPU resources after a runtime image is
  imported through a typed external-resource contract.
- Input owns canonical game/editor action projection. It does not poll OpenXR.
- Runtime UI and interaction consume XR rays, touches, poses, and actions through
  adapters; they do not become a second XR source of truth.
- The XR runtime owns neither asynchronous reprojection nor platform boundary
  systems such as guardian/chaperone. Those remain runtime/platform behavior.
- Editor panels are query and command clients. They do not own the active XR
  session or directly call native runtime APIs.

The logical target split is `HoroEngine::XRCoreApi`, `HoroEngine::XRApi`,
`HoroEngine::XRRuntime` and `HoroEngine::XROpenXR`. `XRCoreApi` provides backend-neutral
identity, interaction and tracking contracts to consumers such as immersive authoring.
`XRApi` adds backend-neutral render plans, multiview extraction and light projection.
`XRRuntime` owns Horo-visible runtime/session/frame/space/view/capability
generations and immutable snapshots. `XROpenXR` privately owns native loader, instance,
system, session, action, space, swapchain, layer and extension state. The application
host selects and connects the exact XR, Platform, Renderer and Input tuple before
native/session resources exist.

## OpenXR Packaging And Host Composition

`XROpenXR` is an optional first-party product component. Package/install services
verify one exact backend and loader artifact record for the product target; the
application composition root then supplies that record with the selected Platform,
Renderer, Input, product-profile and diagnostics generations. `XRRuntime` never scans
for the backend, and `ExtensionHost` does not activate it as a general plugin.

Loader source is an explicit product policy: a target uses either a bundled verified
loader or a platform-provided loader controlled by that deployment contract. The
backend never searches the current directory, project paths, `PATH`, arbitrary
environment-provided paths or vendor-runtime libraries as fallback. Development runtime
overrides and API layers require a typed non-shipping policy and mark evidence as
non-release-qualified.

Loader discovery and active-runtime selection cross this boundary as one immutable
`XRLoaderPreflightSnapshot`. The application supplies one stable backend, verified
install record, product profile, exact loader source and owner-issued attempt. The
private adapter supplies bounded redacted loader/runtime/system evidence for that same
attempt. Validation neither probes nor publishes: it rejects malformed or contradictory
evidence, unapproved developer overrides, version drift, cancellation and every failed
discovery layer with distinct stable error identities. Successful evidence is rechecked
against the current attempt and composition identities immediately before native
activation, so replacement and shutdown cannot reuse a retained preflight snapshot.

The layers report distinct typed states:

```text
component installation
  -> backend composition
  -> loader availability
  -> runtime availability
  -> system support
  -> session activation
  -> capability availability
```

Success at one layer does not imply success at the next. Diagnostics preserve the
attempt/revision and redacted failing layer; qualification remains keyed to the complete
product tuple.

## Capability And Identity Model

### Implemented XRApi foundation

`XRContractVersion` is the version of Horo's public semantic contract, never a
native API version. Compatibility requires an equal non-zero major version and a
provided minor version at least as new as the consumer requirement. Patch changes
remain compatible. Producers publish this version in every capability snapshot so
an incompatible contract fails before owner or native state is touched.

`XRSystemId` is scoped to one `XRRuntimeGeneration`; `XRSessionId` is scoped to
one exact system; and `XRSpaceId`, `XRViewId`, `XRActionId`, and `XRDeviceId` are
scoped to one exact session. All are process-local live identities. They are not
serialized, are not native handles or runtime paths, and cannot be rebound by
matching a slot after replacement. Shutdown is represented by an invalid active
owner and rejects all admission before registry access.

`XRCapabilitySnapshot` is a fixed-size owned value. Its private state has no
mutation API and captures one exact system, contract version, non-zero publication
revision, closed capability states, and finite view/space/action/device limits.
The hard ceilings are public compile-time storage/work bounds, not product support
claims. `AdmitXRCapability` is a side-effect-free pre-dispatch check: it validates
the active owner and exact revision, preserves unsupported/unavailable/incompatible
categories, and rejects over-capacity requests without allocation, blocking I/O,
job submission, native calls, or CPU/GPU synchronization.

`XRTrackingSnapshot` is an immutable owner-backed publication with explicit session,
snapshot revision, sequence, runtime sample time, world-origin revision, focus,
visibility, aggregate tracking state, and admitted device/pose bounds. Devices and
poses are generation-safe and canonically ordered. Pose validity and confidence come
from `XRPoseSample`; tracking loss removes pose evidence instead of preserving a
last-known value. Joints for one hand share one device generation, reference
space and complete simulation time evidence before the snapshot is published.
`QueryXRTrackedPose` performs bounded binary lookup without
allocation and distinguishes unsupported pose purposes, temporary unavailability,
device replacement, snapshot replacement, shutdown, and origin replacement.
The tracking owner keeps the latest accepted device packet or snapshot time
across publication withdrawal and focus changes. A device packet establishes
this time even when action sampling fails before publication. Every source packet,
including an empty one, names its simulation cutoff. Older packets and poses
from another cutoff are rejected before they can change the recorded devices
or stage input. Equal timestamps can carry a new state revision.

`XRViewRenderPlan` owns the implemented bounded runtime-ordered view/configuration and
external-target contract. It uses one representation for mono simulator, primary stereo,
and future N-view evidence; the first production admission remains exact opaque primary
stereo. View poses retain presentation-prediction time, while color/depth targets carry
distinct generation-safe runtime image identity plus Horo RenderApi format, usage,
extent, rectangle, array-layer, and sample requirements. Creation and pre-Renderer
revalidation are allocation-free and fence session, configuration, origin, and current
acquired-image generations without exposing native handles.

The descriptor set returned by `XRErrors::Descriptors()` is the complete bounded
`horo.xr` contribution for later host module registration. XRRuntime and XROpenXR
must extend this Horo-owned vocabulary through their owning module descriptors;
they must not expose native result integers or branch on native message text.

### Implemented action binding composition

`HoroEngine::XRInputBindings` owns `XRActionBindings.h`, a deliberate host-composed
integration between Input and XRApi. Neither Input nor XRApi depends back on this
adapter. Its product action declarations carry existing canonical `Input::ActionId`,
context and value types plus explicit controller role and native-set grouping.
Admission joins selected metadata to the exact registered Input descriptor span;
unregistered actions or mismatched context/type/required policy fail before native creation.
Catalog profiles and physical controls use registered persistent Horo IDs; native
paths, glyphs and localized labels are separate provider data. The initial action
value vocabulary is digital, 1D and 2D, with one explicit controller role per action.

The signed installed schema-one file can declare optional `haptics` routes with
registered profile and set IDs, a controller role, the baseline native vibration
path, and a localized label. Routes for the same role share a native output action
and consume the existing action budget. The action remains separate from the
canonical Input action schema. Product request admission requires its own active
output scope and current device ownership. An installer declaration carries no
player assignment or permission to submit effects.

Schemas, suggestions, catalogs and persisted overrides have finite lifecycle-time
bounds. Resolution validates all inputs before publishing canonical action order.
Duplicate overrides, type/role mismatches and same-context physical-control conflicts
fail atomically. A schema migration maps an exact older control directly to the
current schema and preserves semantic action, role and value type; absent, ambiguous
or incompatible migration requires explicit user repair rather than guessed identity.
Unknown and partial profiles use only the declared generic fallback. Missing required
actions remain actionable unsupported results, while optional absent actions are unbound.

`XRActionBindingCoordinator` is an owner-thread publication boundary. The host supplies
an Input neutralizer that releases the exact prior session/binding revision before
new profiles become eligible for projection. Profile identity changes neutralize even
when both profiles resolve to the same generic controls. Failed resolution also retires
the prior publication, and shutdown closes admission and neutralizes exactly once.
Construct, use and destroy the coordinator on the same thread. Foreign updates
return `xr.operation.incompatible`, queries expose no binding or session, and
foreign shutdown requests leave the owner intact. This keeps Input callbacks on
their owning thread. Rebuild hosts that construct the coordinator because its
private layout now includes the creating thread identity. Existing owner-thread
call sites keep the same API.
This owner does not assign players, bypass contexts or sample native action values.

`OpenXRActionBindings.h` remains in the non-installed OpenXR host interface. Its native
owner validates registered path mappings and every profile plan before creating action
sets/actions, suggesting profiles in stable order and attaching once before Ready.
Creation observes the exact session's negotiated action capacity. Native names are
generated private identifiers; Input contexts never become per-frame native-set creation.
The host supplies bounded localized native action/set labels separately from these
generated names and canonical IDs; labels and glyphs never drive binding resolution.
The host queries active profiles, updates the coordinator through its neutral boundary,
then synchronizes/samples actions. Native schema/override changes require replacement
of the attached native session; a second attachment to the same session is rejected.
Binding coordinator validation alone does not reconfigure already attached native actions.

Shutdown first quiesces sampling and neutralizes Input, closes the action owner in reverse
action/set order, and only then destroys the native session/instance/loader. Failed native
retirement closes admission and retains exact handles for explicit retry. Headless tests
qualify deterministic policy and official-dispatch lifecycle behavior, not a headset or
runtime's physical controller mapping. Existing users need no migration; this is a new
typed integration contract and no native paths enter persisted Input profiles.

`XRSessionLifecycle.h` is the new XRRuntime-owned public session boundary; existing
XRApi headers stay owned by XRApi. Consumers needing lifecycle events or admission
now depend on `HoroEngine::XRRuntime` instead of adding native policy to XRApi.
The host-owned `IXRSessionResources` port must outlive the coordinator, clean a
failing preparation stage before returning, and retire each completed stage for
the exact generation without affecting a replacement. Resource callbacks cannot
reenter activation, retirement or event publication. Shutdown during a callback
closes admission immediately and lets the current resource transition unwind
before releasing the remaining owner. This is a new boundary;
there is no previous lifecycle API to migrate. Native session, predicted-frame,
and OpenXR adapter implementations remain separate follow-up capabilities.
`XRSessionErrors::Descriptors()` is XRRuntime's distinct `horo.xr` diagnostic
contribution; XRApi's descriptor list and ownership remain unchanged.

`XRFrameLifecycle.h` is the XRRuntime-owned predicted-frame transaction contract.
It is additive and has no existing caller migration. A host binds the exact active
view configuration, accepted capability snapshot and finite view/image/layer limits
after session readiness. The selected native adapter owns actual wait/begin/locate/
acquire/release/end calls; Renderer owns GPU submission/completion evidence. The
single-control-thread coordinator reserves a frame before native wait, cancels the
reservation only if native wait fails, and records every completed native wait. A
completed wait with invalid prediction or unsupported render intent still returns an
exact frame identity: the host must begin/end that native frame with zero layers, not
discard the typed non-Ok render status. The coordinator records later completed steps
as typed state transitions and never invokes native code, blocks for an image, waits for GPU
completion, or chooses frame pacing. Each frame ID captures session, configuration,
capability revision and a non-reused sequence. The session coordinator issues
sequences across gate replacement. A second gate cannot reserve another frame,
clear the first gate's pending wait or retire that session while a transaction
is open. The wait result preserves the runtime prediction and `shouldRender`.
Non-rendering frames still begin/end with zero layers.
Rendering frames require complete view location, bounded unique image acquisition,
complete Renderer submission, and exact image release before a positive-layer end.
An explicit backend-confirmed abort keeps release obligations and permits zero-layer
end only after they are met. The host serializes session replacement, loss publication,
and resource retirement with an outstanding native wait/frame; single-control-thread
access alone does not make a blocking native wait and later session mutation atomic.
If a session changes unexpectedly after reservation, `RecordWait` retains a completed
wait's frame debt, but currentness checks fence begin/end on the retired native session.
The host must first prove native quiescence, including disposition of that outstanding
wait/frame and any acquired images, before `ResetAfterQuiescence` discards the logical
debt and a new session can bind. This contract does not claim a
production OpenXR frame loop or a qualified Renderer bridge.

Capabilities are discovered from the selected runtime, platform host, renderer,
device, permissions, and admitted optional extensions. They are not inferred
from a headset product name.

```cpp
struct XRRuntimeIdentity {
    XRRuntimeId runtime;
    SemanticVersion runtimeVersion;
    XRBackendVersion backendContract;
};

struct XRCapabilitySnapshot {
    XRCapabilityRevision revision;
    XRSessionGeneration sessionGeneration;
    std::span<const XRViewConfigurationDescriptor> viewConfigurations;
    std::span<const XRInteractionProfileDescriptor> interactionProfiles;
    std::span<const XRExtensionCapability> extensions;
    XRTrackingCapabilities tracking;
    XRPresentationCapabilities presentation;
    XRMixedRealityCapabilities mixedReality;
};
```

Snapshots are owner-backed, immutable for their documented lifetime, and
bounded. A capability can be `Unavailable`, `Available`, `PermissionRequired`,
`Denied`, `TemporarilyUnavailable`, or `Lost`. Boolean feature flags are not
sufficient for permission-sensitive or replaceable capabilities.

Runtime discovery, project policy, feature admission, activation, and current
availability are distinct states. Horo never silently selects another runtime,
renderer, view configuration, interaction profile, or privacy-sensitive feature.

### Version 1 Product Profiles

`XRProjection1_0` requires primary opaque stereo projection, runtime-driven views,
validity-aware head pose, local/view spaces, predicted-frame sequencing, Renderer
external color targets, canonical action projection and complete focus/session/loss/
shutdown behavior. `XRTrackedInteraction1_0` adds two tracked controller roles with aim/
grip poses, product-declared select/menu/trigger/squeeze/thumbstick actions, cancellable
haptics and Runtime UI/comfort adapters.

These are named requirement sets, not ordered quality/headset tiers. A product requiring
tracked interaction fails preflight when the profile is incomplete; it never silently
falls back to projection-only. Depth submission, fixed non-gaze foveation, refresh-rate
selection, visibility masks, controller presentation and qualified Android standalone
hosting are optional 1.0 capabilities with explicit plan identities.

Passthrough, anchors, scene understanding, eye/hand/body/face tracking, gaze foveation,
quad/multi-view, space warp and vendor-specific SDK features are post-1.0 unless a later
roadmap revision explicitly promotes and qualifies them. Version-1 profiles neither
depend on nor emulate them.

## OpenXR Backend Lifecycle

The backend follows explicit state transitions:

```text
Unconfigured
  -> LoaderAvailable
  -> InstanceCreated
  -> SystemSelected
  -> SessionCreated
  -> Ready
  -> Running
  -> Stopping
  -> Idle / Lost
  -> Destroyed
```

Runtime events drive session transitions. Duplicate, delayed, focus-loss,
visibility-loss, instance-loss, and session-loss events are normal inputs. Every
session-owned handle carries a generation so stale actions, spaces, swapchain
images, and snapshots fail before native use.

The OpenXR event adapter stops dispatch when it observes native session loss,
instance loss, or missing event history. Both native loss notifications and
lost-result codes revoke the canonical publication while keeping frame and
resource retirement obligations. The editor consumes events before progressing
the frame tail, and suppresses new input and render admission while the poll
budget leaves events pending. Instance loss requires rebuilding the selected
instance and graphics binding before another Play attempt.

Frame submission follows the runtime's predicted timing contract:

```text
poll runtime events
  -> wait frame
  -> begin frame
  -> locate admitted views/spaces at predicted display time
  -> acquire and wait for required images
  -> render admitted views
  -> release images
  -> submit composition layers / end frame
```

Cancellation and shutdown finish or abandon the current frame only through
runtime-valid transitions. The host stops producers before destroying session,
instance, renderer, and platform dependencies.

Before this native lifecycle begins, application composition validates an inert backend
plan, Platform and Renderer prerequisites and the verified loader input. Ready publishes
only after loader, runtime/system, capability, native resource and adapter preparation
all succeed. Failure rolls candidate resources back in reverse order. Shutdown retires
Input/UI projections and Renderer external images before native session/instance and
loader dispatch, and Platform library/activity leases outlive all native users.

## Extension Negotiation And Graceful Degradation

Optional OpenXR features use a typed negotiation record:

```cpp
struct XRExtensionAdmission {
    XRExtensionId id;
    XRExtensionVersion discoveredVersion;
    XRExtensionAdmissionState state;
    std::span<const XRExtensionId> dependencies;
    std::optional<XRCoreVersion> promotedToCore;
    XRCapabilityProviderId provider;
};
```

The backend records discovered, requested, enabled, rejected, dependency-missing,
and promoted-to-core states. Providers are registered only after validation and
are invalidated when their backend/session generation ends. Unsupported optional
extensions disable the associated capability with an actionable reason; they do
not prevent a baseline session unless the active project capability profile
requires them.

The native owner resolves a provider's selected extension or core symbol during
session preparation. It retains the version evidence, callable and registration
generation in fixed storage. A consumer holds a non-callable receipt and borrows
the function only after verifying the exact owner, session and registration.
Retiring or replacing that session revokes the receipt before destroying native
objects. A provider registration in progress retains its native owners until
resolution finishes. A required extension rejection identifies the route and
the observed and required versions. The editor uses this contract for the
platform time conversion required by its projection profile. Optional hand
tracking resolves its sampling dispatch
before the feature plan and publishes that same callable only on the matching
activated native session. A color-only composition leaves native depth disabled
even if the runtime advertises its extension, then applies the project feature
plan's fallback or rejection.

The Horo-facing version-one plan uses stable `XRCapability` IDs, never native
extension strings. Product policy must name each extra capability once and mark it
required, optional with an explicit disable/baseline-projection fallback, or disabled.
Baseline-projection fallback is admitted only for optional depth composition, fixed
foveation, refresh-rate selection and visibility-mask optimization; it does not
execute the missing feature. `AdmitXRPlannedFeature` rechecks current publication and
rejects disabled, unrequested, stale and post-one paths before an adapter is called.

The first-party Meta Quest provider is a separate build target under
`src/runtime/xr/openxr/modules/meta_quest/`. It supplies native passthrough
negotiation metadata, dispatch, and handling of its runtime events. The shared
OpenXR backend retains session and frame ownership, and the application still
requires the platform permission and operator grant. A product can build with
`HORO_BUILD_XR_META_QUEST=OFF` and keep ordinary OpenXR projection, input, and
tracking. The module is selected in the product build and has no runtime
discovery or general ExtensionHost activation.

## Views And Coordinate Spaces

Horo uses metres, a documented handedness, and explicit local/stage/view space
identities. Poses include validity, tracking confidence, timestamp, source space,
and session generation. Invalid orientation or position components are not
replaced with fabricated identity values.

View count is runtime-driven. Public and renderer-facing contracts must not use
fixed two-element eye arrays:

```cpp
struct XRViewDescriptor {
    XRViewId id;
    XRViewRole role;
    XRPose pose;
    XRProjection projection;
    Extent2D recommendedExtent;
    XRSwapchainTargetId colorTarget;
    std::optional<XRSwapchainTargetId> depthTarget;
};

struct XRLocatedViewSet {
    XRViewConfigurationId configuration;
    XRSessionGeneration sessionGeneration;
    XRTime predictedDisplayTime;
    std::span<const XRViewDescriptor> views;
};
```

The contract supports a bounded variable number of views. Primary stereo remains
the baseline. Vulkan Editor Play also supports the opt-in post-1.0
`FoveatedInsetProjection` profile. Preflight requires an exact four-view runtime
configuration through OpenXR 1.1 or `XR_VARJO_quad_views`, opaque blending, a
compatible four-layer color target, and support for four indexed renderer views.
An incompatible runtime or renderer fails admission before image acquisition.
The selected profile never falls back to stereo.

Play keeps the native order of left and right peripheral views followed by left
and right inset views. Each inset must share its peripheral view's pose and fit
within its field of view. Vulkan renders each full view into its own layer and
derives each rectangle from the corresponding runtime extent. OpenXR receives
all four views in one opaque projection layer and owns blending at the inset
edges. The four-view graph retains no previous-eye depth and does not submit
synthesis inputs. Physical-device qualification records the tested headset,
runtime and renderer. See the [OpenXR primary view configuration contract](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrViewConfigurationType.html).

Reference-space changes, recentering, bounds changes, and world-origin rebasing
are translated through an explicit adapter. Runtime tracking state never mutates
authoritative gameplay transforms from a native callback.

The selected OpenXR Play owner prepares distinct View and Local spaces and, when
requested and admitted by the runtime census and host space budget, a Stage
space. The Stage snapshot carries the optional finite X/Z play rectangle from
the runtime's natural Stage origin. Space identities and bounds are copied by
the exact published session with no native calls on read.
Preparation rejects a nonfinite inverse World offset before passing calibration
to OpenXR. A Stage boundary advisory requires an admitted Stage reference and a
finite, nonnegative warning clearance.

An admitted reference-change notification carries the session, reference kind,
effective runtime time, and whether its relative pose was available. The
selected Play owner immediately closes the old frame and Input admission and
drains its actual native session. The latest accepted change fences replacement
until the effective runtime time. Only replacement admission reads that time
from the retained instance, so a future change cannot delay native session
retirement. Session loss preserves the same-instance replacement fence. A fresh
Play publication acquires new space identities and measures its Stage rectangle
again. The legacy editor scene
continues to derive its tracking calibration from the authored float scene
root. A canonical world-origin composition must project both the tracking
anchor and XR geometry from the same world owner and origin generation.

When the Editor selects OpenXR and an explicit mounted World cell, the private
Scene activation participant captures the selected camera and meshes in the
origin-relative basis. The mount verifies the private Scene incarnation,
streaming reservation and source occurrence before exposing any geometry. The
capture retains the renderer view, primitive resources and exact origin lease.
The selected authored tracking root uses its own anchored World position and
rigid orientation in that same origin. This defines the intended Local
placement for reference calibration. It carries no measured physical alignment.
OpenXR prepares the native spaces privately and observes the Local-to-World
relation at a fresh sample from the admitted instance clock. The Scene
candidate compares the observed rigid transform with the authored placement
before publishing Play input or projection. A failed comparison retires the
unpublished candidate through the existing owner. Mounted projection uses the
retained origin-relative geometry and its original structural Scene and origin
leases. Retirement, reference-space changes and origin replacements invalidate
the correspondence. The existing desktop World projection continues through
its live viewport owner.

For an already prepared session, the OpenXR host can observe the exact native
reference-to-created-World location from the current bound frame. The read
requires the tracked position and orientation, matching reference and World
space generations, matching runtime prediction and admitted frame. A
reference change retires that read authority before any replacement frame.
Observation of a runtime-created World only verifies that native relation.
Admission into the mounted World requires the independent authored placement
and its canonical origin lease.

## Rendering And Presentation

The OpenXR backend supplies view descriptors and generation-safe runtime-owned
image identities. Renderer imports those images into the render graph with
declared format, usage, extent, array/view index, synchronization, and lifetime.
Native image handles remain private to the concrete XR/renderer adapter.

The initial implementation may render stereo as multi-pass or instanced
multiview according to backend capability. Instanced rendering is an
optimization, not a correctness requirement and not a claim that draw calls are
always halved.

The external-target contract anticipates:

- runtime-selected color and depth formats;
- per-view or array-backed image layouts;
- variable render extents and dynamic-resolution history invalidation;
- fixed foveation, variable-rate shading, and density-map capabilities;
- optional gaze-driven foveation after consent and valid eye tracking;
- motion/depth/timing inputs required by admitted runtime space-warp features;
- frames in flight, deferred destruction, loss, and swapchain recreation.

Foveation is a renderer/backend capability, not a generic post-process effect.
Horo does not emulate runtime-owned asynchronous timewarp or reprojection. When
an optional feature is unavailable, ordinary projection-layer rendering remains
the explicit fallback.

OpenXR Play binds each custom foveation profile to the exact consented Input
cutoff and gaze sample. It fences mirror access, queue submission and compositor
publication when that evidence expires or is revoked. The native swapchain
restores fixed foveation after acquired image references have retired.

Normal frames do not use device-idle waits. Image acquire, wait, import, render,
release, and composition submission maintain explicit ownership and
synchronization. Session or surface loss retires resources only after queued GPU
references are safe.

The first production `XRProjection1_0` renderer admits exactly one primary opaque
stereo configuration with two runtime views. The public plan remains bounded N-view.
One-view inputs require an explicit simulator/test profile, while any greater-than-two
configuration remains discovered-but-unsupported until fully implemented and qualified;
it fails before image acquisition and is never truncated.

An XR swapchain image and its imported `RenderResourceId` are correlated but distinct
identities. XROpenXR retains allocation/acquire/release/destruction ownership; Renderer
borrows an external lease with typed format, extent, render rectangle, subresource,
usage, color/depth/motion/density role, synchronization and generations. Release waits
for Renderer completion evidence, not merely CPU command recording, without a normal-
frame device-idle wait.
An OpenXR pending-loss result during acquire, wait or release stops image
admission and is recorded separately from ordinary success. Session retirement
still waits for imported renderer references. A grace-period release clears the
native obligation without publishing a released image for projection.

XRRuntime validates one immutable frame/layer intent. XROpenXR performs wait/begin,
view location, acquire/wait, native layer encoding and end-frame. Renderer performs
N-view extraction, graph execution and GPU retirement. Required layer/view failure is
typed; a partial view set is never successful presentation.

Dynamic resolution and fixed/gaze foveation use one immutable XR/Renderer plan that
separates allocation extent, active render rectangle, scale, VRS/density mechanism,
privacy state and fallback. Runtime asynchronous reprojection and guardian/
chaperone composition never become Horo passes.

OpenXR Play compares completed Vulkan projection GPU time with the predicted
display period after native acceptance of the same projection. A frame that
ends without a projection breaks the timing streak. The controller reserves
a quarter of the period for the compositor and applies bounded changes across
later frames. The coordinator's
sequence keeps increasing across session and plan replacement. Older frames
and conflicting identities at the current sequence get full resolution and
leave the current timing sample untouched.
Invalid timing classifications leave the current frame eligible for valid
completion evidence. A fallback frame uses the full recommended rectangles
and closes adaptive timing through its frame sequence. A later eligible
frame starts fresh evidence. Fixed foveation and
motion-reprojection routes keep their own extent and history contracts.

A project can request optional space warp through `xr.features.space_warp` with
the ordinary projection fallback. The selected OpenXR Play composition publishes
baseline projection. It has a color producer and omits the optional feature
until the selected runtime and Renderer share a qualified auxiliary path.

For that optional request, selected OpenXR discovery can enable the native
frame-synthesis extension and report the missing producer dependency. If the
runtime rejects the optional extension, the host retries instance creation
once with ordinary projection extensions. An enabled route can publish its
native motion/depth extent offer to the owning composition. The EXT route
supplies one recommendation per stereo eye. The legacy FB route supplies one
system recommendation. Invalid, unavailable and stale offers carry separate
evidence. Producer and provider admission still require a qualified GPU path.

The XR frame owner fences that future handoff with a typed per-session
contract. Motion uses signed current-minus-previous XYZ in normalized device
coordinates. Device depth is normalized with explicit metric endpoints, and
the application-space delta is independent of the runtime-tracked eye poses.
The exact image owners record formats, extents, usage and array layers at
acquisition. Frame owners migrating from the scalar `XRReprojectionPolicy::extent`
set `viewCount` and copy the runtime recommendations into `viewExtents` in
projection order. A uniform recommendation is repeated for each view. Shared
motion and depth images must cover the maximum width and height and supply
enough layers. Submission validates the motion and depth rectangles against the
individual view's recommendation. Evaluation requires completed Renderer
submission and native release for those exact images. Only a successful native
projection establishes history. Skipped frames, session or origin replacement,
and incompatible views, allocations, or prediction times break that history.
An admitted frame can use one motion array and one depth array. Their target
slots must be distinct from each other and from the ordinary projection, even
when the image identities have different generations.
Failed optional inputs leave a separately valid ordinary projection available.
The Vulkan graph can record one projection pass and one auxiliary motion/depth
pass in the same graphics submission. It validates the shared publication and
ordered view transforms before either pass records commands. Each pass owns
distinct attachments, and the auxiliary pass uses each eye's rectangle.

The Vulkan viewport shader cooker can also admit the separate
`--multiview-coverage` program. It reprojects the same local point with the
exact predecessor clip transform, then reads a two-by-two footprint from the
full-resolution predecessor eye's forward D32 depth. The Vulkan image Y
orientation is applied before the unfiltered loads. Border footprints and
missing or cleared depth remain unknown. A nearer depth rejects the sample
as occluded, and a farther depth rejects depth consistency. The R32Float
attachment records distinct per-fragment observations, with zero reserved
for an unwritten pixel. Agreement within the small device-depth comparison
tolerance establishes depth consistency only. The owning graph still needs
to verify current visible coverage and retire completed GPU evidence for
the requested frame before any compositor reprojection is admitted. A
stereo coverage graph pass requires a separate R32Float color and D32 depth
target, the same visible scene and eye transforms as its color projection,
and the initialized predecessor depth as a declared graphics sampled read.
Two ordered static sampled descriptors name the exact predecessor eye views.
The Vulkan recorder checks their native image, state and array-layer identity,
and the graph completion lease retains those views with the submitted work.
The normal Play viewport stages the optional packaged
`multiview-coverage-vulkan` artifact and prepares two cold graph variants
for the alternating retained depth slots. Only an adjacent completed native
projection with compatible renderer history can supply the opposite eye
views. The viewport can report a one-shot observation after its exact graphics
submission completes. That observation identifies the current frame,
predecessor, coverage images and completion point. The renderer's private
diagnostic hook can request one bounded tile per eye before graph preparation.
The same graphics submission copies those tiles into a small coherent buffer.
The viewport reads it only after the exact submission completes and returns
the classified samples with that observation. The projection diagnostic and
the paired motion/depth raster use separate owned masks. The paired mask uses
the negotiated auxiliary allocation and the exact per-eye output rectangles,
including asymmetric layouts, with the same predecessor depth and geometry.
The paired raster requires the same D32 depth test as the motion output.
The current frontend cannot realize the per-eye D16 views, so Play retires
that incomplete auxiliary acquisition and submits ordinary projection.
Its observation also identifies the exact auxiliary acquisitions. The tile
diagnostic uses the full projection mask and remains inactive in normal Play.
With the matching cooked reduction program and a graphics queue that supports
compute, Play clears the owned paired mask, replays the exact eye rectangles,
and resets and dispatches both eye counters in the same graphics submission as
the paired motion/depth producer. The GPU counts only pixels inside each eye's
active rectangle. Cleared, missing, occluded and unknown samples are unresolved.
Play observes the result on its existing retirement poll, before releasing the
auxiliary image references. Incomplete or absent tallies leave ordinary
projection available.

For an eligible D32 writer, the selected viewport prepares both paired history
slots before the Play Scene activates its canonical session. The canonical
renderer stage revalidates the same graph and device capability generation.
The receipt distinguishes an ordinary paired writer from a graph with a fully
prepared reducer. Early cancellation and failed activation retire the viewport
through the owning Scene even if native frame resources were never created.

The native swapchain owner also supports private auxiliary preparation on an
already prepared runtime session. It selects an offered format and retains the
actual Vulkan array and eye views before any Horo target is published. Promotion
adopts those same views once into the exact issued session and preplanned slot.
An unissued image cannot be acquired or imported. Partial failure destroys the
views before the swapchain, retaining any native destroy debt for retry.
When the private Play viewport has the paired reducer, the unpublished Scene
stages both writers and seals the native dispatch for their negotiated route.
The immutable session plan admits synthesis only for that prepared pair. The
active frame owner adopts the same two allocations after ordinary color
preparation and registers their sealed dispatch. If staging fails, Play
continues with ordinary projection and the Scene retains any unfinished
cleanup ahead of native session retirement.
Play holds the exact projected texture, publication and reserved graphics signal
through GUI recording. The native backend must accept that signal before Play
records canonical submission. A closed unissued recording drains as a
zero-layer frame. Only the same accepted signal can qualify its paired GPU
coverage counters.
An explicit observed-cadence reprojection policy takes the actual display period from
each native wait. The interval to the last successfully ended projection must
fit both periods. That prior projection must also carry the same tracked
Local or Stage to World reference as the current projection before an identity
application-space delta can be submitted. A missing period, missing reference
or changed transform leaves ordinary projection available.

The Play frame coordinator imports both optional images only when there is
adjacent committed projection history. It registers them with the frame only
after the same accepted Vulkan signal finishes and both eyes report complete
coverage at the negotiated extents. Those exact releases and counts can then
feed the selected native synthesis chain. An incomplete acquire remains an
optional wait and release obligation, so ordinary color projection can finish
while the coordinator drains it and prevents auxiliary image reuse.

See the [Khronos space-warp layer contract](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrCompositionLayerSpaceWarpInfoFB.html)
for the distinction between runtime motion inputs and internal Renderer UV history.
The [EXT per-view](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrFrameSynthesisConfigViewEXT.html)
and [FB system](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrSystemSpaceWarpPropertiesFB.html)
contracts require the respective extension to be enabled before issuing the size query.

## Deterministic Headless Session Harness

`XRFakeRuntime.h` is the XRRuntime-owned deterministic harness for the public
session and predicted-frame gates. It owns the resource port and both gates,
copies bounded exact-owner scripts at tooling-time admission and publishes
fixed-size owned view/action/frame evidence. Events, runtime predictions,
tracking loss, preparation failures and frame-operation failures are explicit
inputs. Replacement clears scripts and fences prior session IDs; shutdown closes
frame admission before retiring session resources. The fake has no native or GPU
leases and cannot qualify a production runtime/device. Input semantic mapping
remains host-owned. See [the migration guide](../../guides/xr-fake-runtime-migration.md).

## Tracking, Actions, And Haptics

OpenXR action sets and suggested bindings are backend data. Engine systems
consume canonical Horo actions and bounded tracking snapshots:

```cpp
struct XRTrackedPose {
    XRDeviceId device;
    XRPoseKind kind;
    WorldTransform pose;
    LinearVelocity linearVelocity;
    AngularVelocity angularVelocity;
    XRTrackingValidity validity;
    XRTime sampleTime;
};

struct XRHandState {
    XRHand hand;
    XRTrackingValidity validity;
    std::span<const XRHandJoint> joints;
};
```

Frame-hot hand data uses fixed-capacity or owner-backed storage; it does not
allocate a `std::vector` per hand per frame.

Suggested-binding data has its own schema version. Resolution records the active
interaction profile, profile changes, generic fallback, conflicts, and user
override migration. A runtime path such as an OpenXR component path never
becomes a localized UI label or a public gameplay identifier.

Focus loss, tracking loss, disconnect, profile replacement, permission
revocation, and session replacement neutralize affected actions immediately.
Haptic requests have explicit owner, duration, cancellation, device generation,
and capability fallback.

Application/project policy declares canonical actions and XR profile requirements;
Input owns semantic action IDs, contexts, player assignment, user overrides and
consumption. XROpenXR compiles the admitted plan into native action sets/actions/spaces,
synchronizes and locates them, and keeps native paths private. XRRuntime publishes one
bounded generation-scoped snapshot, and the host-composed XR/Input adapter joins it to
the normal Input snapshot transaction before the cutoff. Each session-state transition
invalidates the previous cutoff. Regaining focus or restarting a retained session
requires a fresh publication before the host can borrow tracking again.
OpenXR profile notifications also revoke the previous tracking sample. Confirming
the already selected startup fallback preserves the published controller bindings.
Loss or replacement of a confirmed profile retires the selected input source
through the Play lifecycle whether the event pump or the next action cutoff
observes it first. Desktop Input continues to commit while a new Play occurrence
prepares the current profile and fresh session.
An observed interruption commits neutral XR actions before sampling can resume,
including when focus is restored within the same native event batch. A controller
with admitted grip or aim evidence and a matching native pose route withdraws its
scalar actions when tracking is lost. A scalar-only attachment remains eligible
on valid native action evidence. Pose recovery samples the same live controller
again, while a disconnected controller requires fresh generation evidence.

Rendering-time view/head poses are a distinct predicted-frame snapshot. They may reduce
visual latency but cannot overwrite the Input snapshot, a tick-assigned gameplay frame,
recording or network command. Fixed simulation receives only immutable Horo values tied
to an exact tick, player/input-user assignment and source sample; it never queries live
XR state.

Gesture recognition is an explicit host-composed derived provider. It consumes admitted
immutable joints/poses/gaze, publishes bounded candidates before Input commit and owns
no focus, routing, gameplay meaning or scene mutation. Haptic admission/cancellation is
owned by the Input/application coordinator; XROpenXR owns native apply/stop and reports
submission separately from physical completion.
Vibration admission requires the active registered profile and exactly one
bound source on its dedicated hand action. The source query uses the count and
leaves OpenXR's opaque paths untouched. Native session or instance loss closes
vibration admission before the event pump catches up and preserves cancellation
of any output that may have been submitted. Cancellation and shutdown attempt
both hand outputs when their native owner is available. A failed stop retains
its pending route for retry while a successful stop retires independently.

The OpenXR editor requests native hand tracking only when the project enables
`xr.features.hand_tracking`. Its Input cutoff can admit two anatomical hands
alongside its head and controller roles when `xr.limits.devices` is at least five.
The selected instance must advertise the extension, the system must report
support, and both trackers and their dispatch must prepare on the same native
session. An unavailable optional hand provider leaves controller routing active.
On a live cutoff, malformed optional hand evidence withdraws the entire hand
sample while current controller actions continue. An inactive hand remains
temporarily unavailable until fresh evidence arrives. Permission denial and
unsupported hand dispatch close further hand sampling for that session. The
redacted inspector reports the current hand availability against the exact
cutoff. Required hand failures and shared session or clock failures still
reject the input cutoff with their typed cause.
An occluded Palm does not withdraw other located joints or replace the hand
device. The current snapshot exposes a Palm only when the runtime locates it.
The default pinch policy requires tracked thumb and index tips and uses their
observed radii to determine contact. Host composition can supply a different
typed policy. The policy receives a bounded copy of the joint evidence and the
host revalidates the publication before committing Input. Raw joints and gesture
candidates expire with their exact publication at focus loss, tracking failure,
or session retirement.

## Interaction, Runtime UI, And Comfort

XR interaction sources publish bounded generation-scoped ray/direct/proximity evidence.
Host adapters may combine it with read-only Physics/Scene queries, but a hit remains a
candidate. Runtime UI alone resolves its last-presented hit tree, hover, focus, capture
and semantic action; gameplay alone validates use/grab intent; Character alone commits
collision-root movement. Source or target loss neutralizes capture/intents rather than
reusing the last ray/hit.

The selected Play owner exposes a synchronous interaction read for its committed Input
cutoff and assigned local player. The existing Input pose sampling uses the same calibrated
native World space for controller and hand evidence. Consumers select exact controller aim/grip or hand joint
generations and provide the direction, distance, radius and confidence floor their own
query needs. The read returns bounded World-space ray segments, points and proximity
spheres in request order. Ray directions are normalized in the pose's local axes
before rotation, so their scale does not affect the segment. A single read requires
one exact World space identity.
Replaced or unfocused input and invalid probes reject the whole
query. These live coordinates stay on the owner lane. World-space canvas resolution,
contact ordering and focus or capture use the consuming domain's existing contracts.
Mounted World interaction reads recheck the retained Scene and origin before
returning a sample, including between Input commits.

World-space canvases remain ordinary Runtime UI owner scopes with the same layout,
localization, semantic accessibility and action-command model. Renderer owns per-view
projection/depth/occlusion/pixels. A native composition layer does not become a second UI
tree or bypass UI focus.

Stereo canvas projection evaluates the same centered world plane through both live
eye matrices and the acquired color rectangles. The canvas must intersect both
views, remain within their near/far depth range, and meet the selected minimum
projected span in pixels in both eyes. This admission keeps the authored
plane unchanged for interaction. Opaque scene depth and presentation completion
remain the consuming renderer and application's responsibilities.
Within that plane, points of the authored canvas outside both completed eye
clip volumes cannot receive pointer input. Visible slices in either eye use the
same hit testing and capture rules.
The selected OpenXR Vulkan projection writes depth with two-sided opaque core
draws. The host retains their bounded draw transforms with the matching
successful headset canvas receipt and clips the controller ray to the nearest
opaque blocker in that World space. An occluded ray cannot acquire focus or
activate a control. An existing capture still follows the shared UI rules for
a ray that cannot reach the plane, including release without a tap. Stale or
incomplete visibility evidence withdraws the route.
OpenXR Play captures `xr.world_canvas.minimum_span_pixels` from the admitted
project configuration at reopen. Existing projects inherit a one-pixel floor.
When a canvas is drawn, Play submits the ordinary projection and clears motion
history at frame completion. The canvas has no matching signed motion or coverage
writer. A subsequent scene-only frame establishes a new motion predecessor.
The Vulkan Play projection initializes each acquired color layer and its matching
depth layer before a later pass can load them. Per-eye viewport and scissor
continue to follow the acquired rectangles, including asymmetric eye sizes.

Locomotion produces tick-assigned gameplay intent. Continuous/snap movement and teleport
reach Character through typed commands; moving the camera or recentering tracking space
is not a collision-safe teleport. Camera/view composition combines committed Character
root, calibration and tracked head pose without acquiring movement authority.

`HoroEngine::XRCharacterLocomotion` is an opt-in bridge composed by the gameplay host.
Submit routed intent during the bound scheduler's fixed dispatch before Character
closes admission. The intent carries the exact XR tracking cutoff and player assignment.
Character queues velocity and heading, and the Character-side placement owner validates
the destination revision and clearance before committing a teleport. The application
calibration owner handles recentering separately. Replacing the binding or shutting
down revokes unfrozen Character commands and cancels pending placement and calibration.

The gameplay host can bind `XRLocomotionPolicy` to that player's assignment and select
smooth move, arm-swing, room-scale reconciliation, teleport or no translation.
Snap turn is independent and uses distinct release and engage thresholds. The host
provides committed action values, calibrated pose positions and the destination
tick duration. Snap and teleport edges require an active release from the current
controller generation. An inactive action withdraws its release history. Hosts filling
`XRLocomotionSample` may continue assigning scalar values for observed input. Use
`std::nullopt` for unavailable actions and supply the device identity when there is
a physical owner. Consumers of `turn` and `teleportPressed` must check presence before
reading their values so missing observations cannot create new edges. Physical motion
uses only fresh tracking samples in the same
calibration, with authored speed and continuity bounds. Profile changes, tracking
loss and origin changes reset the pose history and require a neutral tick before
resuming. Loss or replacement of the head or a paired hand clears the affected
baseline even if the runtime repeats the sample time. The next fresh pose starts
a new baseline without adding movement across the interruption. The last
accepted tracking cutoff survives those resets. A later fixed
tick may reuse that exact publication or adopt a higher tracking revision with
nondecreasing sample time and origin revision. Teleport checks a destination
through the installed gameplay query owner. The Character placement check still
decides whether the root can move.

An installed OpenXR product can declare a `reducedMotionTeleport` route alongside
stick or arm-swing movement in its signed `locomotion` bindings. This route uses
a declared digital action, an authored controller aim pose and a bounded ray.
Play selects it only when both project preferences `xr.locomotion.reduced_motion`
and `xr.locomotion.teleport_when_reduced` are enabled. An independently authored
primary `teleport` route remains available regardless of those preferences.
Room-scale correction keeps its physical tracking policy. The existing gameplay
query and Character placement owners decide whether a requested teleport is safe.
If the optional reduced-motion destination is unavailable or unsupported at the
current cutoff, snap turn remains available. Explicit teleport still returns the
query failure. A held teleport action requires release before another query.

When artificial locomotion/rotation exists, disable controls where gameplay permits,
snap-turn configuration, speed/handedness, seated/standing/recenter behavior, motion-
reduction controls and declared teleport/continuous availability remain visible across
renderer/device tiers. Missing authored alternatives are explicit limitations, never
silent fallbacks.

Refresh rate, view extent and frame budget come from runtime/device capability
snapshots; architecture does not prescribe a universal 90 Hz minimum. Each qualified
tuple records its supported modes and measured comfort/performance evidence.

The XR Setup inspection panel can request one finite controller vibration
preview from a focused native Play session with an explicit Input player.
The existing app owner captures the controller generation, session and
signed binding revision, then validates them at its next control-lane pump.
The receipt records runtime submission, rejection or cancellation. Closing
the panel revokes only that receipt. Native cancellation remains owned by
the selected action/session host through focus loss, replacement and
shutdown. Simulator and desktop-only compositions omit the preview port.

## Mixed Reality And Privacy

Passthrough, anchors, plane/mesh understanding, hit testing, and light estimation
are optional capabilities with explicit consent, permission, lifetime, and
failure states.

- Raw camera frames do not enter ordinary engine logs, captures, or public APIs.
- Eye gaze, continuous poses, environment geometry, voice, and spatial anchors
  are privacy-sensitive diagnostic inputs.
- Articulated hand joints and eye gaze require product policy, runtime capability,
  applicable OS permission and purpose-bound consent. Discovery or permission alone is
  insufficient.
- Raw joints/gaze and continuous pose history are excluded from ordinary logs, crash
  dumps, metrics, replay, analytics, AI context and support bundles.
- Structured log admission and support-bundle export redact named capture
  fields, including camera frames, gaze, joint and pose history, speech, and
  environment geometry. Bundle export applies the same policy to nested XR
  fields, including gaze origins and protected anchor references. Diagnostic
  producers publish allowed summaries only.
- Permission revocation removes derived capability state and invalidates
  outstanding work.
- Signed OpenXR Setup checks eye-gaze hardware support using the selected
  instance's cold system properties. The installed Editor's explicit
  `--xr-enable-eye-gaze` invocation makes `xr.features.eye_gaze` optional.
  Setup can then grant eye pointing for the next Play session only. The
  invocation and device census never grant consent. The preview is independent
  of version-one feature profiles and contributes no requirements to them.
- A consented Play preparation reserves one action and one space from the
  admitted budget before attaching action sets. The same Input cutoff samples
  the dedicated gaze pose with the reported OpenXR sample time. The owner
  requires both components tracked and at most 50 ms old for pointing.
  The native owner rechecks that same Play grant after the activity and
  location calls, before issuing another query or publishing a pose.
  It rejects samples older than the last accepted gaze sample and requires
  a sample strictly after an observed tracking loss before resuming.
  It requests no velocity, retains one current pose privately, and projects
  only redacted status to Setup. Pause, focus interruption, platform
  permission denial, explicit revocation and session retirement discard the
  grant and current pose.
- The signed OpenXR host may opt into spatial planes with `--xr-enable-spatial-planes`.
  XR Setup separately grants capture for the next Play session. The application
  advances one asynchronous OpenXR future at the canonical focused Input cutoff
  and resolves snapshots in the same calibrated World space. Pause, focus or tracking
  loss, origin replacement, permission denial and retirement withdraw geometry.
  Reading geometry or querying hits also checks the current native runtime
  clock, so a stalled Input cutoff cannot extend an observation's lifetime.
  Each read records its admitted time. Hit queries must use that time or a later one.
  Copied plane observations and hit batches retain the original grant lifetime.
  A complete batch withdraws earlier observations under that grant if it is
  empty or drops a previously published plane identity. The earlier hits and
  misses refer to the whole batch, so both are withdrawn. Retained copies stay
  withdrawn when later tracking resumes. Hit queries
  report withdrawn samples as stale and retired grants as denied. A consumer
  age limit may only narrow the original observation budget. Consumers reacquire
  spans when using a retained batch and revalidate against the live owner before
  accepting a placement.
  Setup exposes only redacted state, and room geometry stays out of records and diagnostics.
- Persistent anchors identify localization state and failure; they do not imply
  that every runtime supports cross-session restore.
- Renderer consumes admitted passthrough/composition descriptors without owning
  camera permission or environment understanding.

There is no aggregate MR-enabled tier. Passthrough, spatial anchors, scene understanding,
environment hit tests and light estimation have independent capability/access/lifecycle
states and fallbacks. `XRProjection1_0` and `XRTrackedInteraction1_0` require none of
them.

The native light estimator rechecks the exact platform grant at its creation
and sample boundaries. If the runtime returns after the grant is withdrawn,
the owner discards the candidate and withdraws cached observations before
returning control to the renderer.
Reads and sampling requests check the exact grant before validating the
observation time, so an out-of-order request still processes revocation.
Rendering checks observation age against the current native runtime clock
and uses the stricter of the estimator and projection age limits. A stalled
Input cutoff cannot keep an old estimate visible.
When physical retirement fails, Editor Play keeps the exact withdrawn grant
and retries outside an admitted frame. Neither the retained handle nor a
permission restoration republishes old lighting.

Baseline passthrough is a runtime compositor-layer intent and exposes no raw camera
frames. A provider failure observed during native frame submission withdraws the
grant immediately. The native call finishes before the provider is paused. A
runtime recovery notification cannot restore the withdrawn grant.
`XRSpatialAnchors` owns live anchor identity on the canonical XR session control
lane. Its fixed-capacity registry binds one explicitly admitted provider and purpose
grant to an exact session, target reference space, and World-origin revision. Only
fresh localized observations carry a pose. Locating, limited, lost, or expired
observations carry no pose, and explicit access revocation denies reads. A focus or
session continuity change rejects even results for a restarted native session with
the same ID. The anchor registry observes the exact host-owned session lifecycle.
Destroying that lifecycle revokes both live anchor access and staged Save publication,
even if the anchor registry remains alive. The host withdraws the scope before
releasing native resources or changing access, space, or origin. A Scene adapter must re-read the live anchor at its own safe
point before using that pose. The portable contract introduces no provider support
or migration of existing consumers.

The OpenXR host can select the optional `XR_MSFT_spatial_anchor` route during
extension admission. The native session owns the anchor and child space for
each portable ID. It locates one anchor per explicit sample call in the
original World space. Permission loss withdraws the portable publication
before native retirement. Anchor spaces and handles retire before the session,
with failed cleanup retained for retry. Retiring one anchor invalidates its
portable observation immediately and retains the original ID for cleanup retries.
The application must supply a current
focused grant and retire the grant before replacing its World space.
Editor Play offers a one-session anchor preview with `xr.preview.spatial_anchors`
or the signed-host invocation flag `--xr-enable-spatial-anchors`. An explicit
Setup grant allows one anchor at the calibrated native World origin. The preview
publishes localization status, samples at most once every 100 ms, and withdraws
on interruption, origin replacement, or operator revocation.
The project can separately offer protected storage through
`xr.persistence.spatial_anchors`, which defaults to false. OpenXR discovery requests
the storage extension and its live anchor dependency under that policy. Opening
the store still requires a separate current operator grant.
The Editor XR session owner binds the optional World anchor Save participant on
its control thread after the live anchor scope exists. The adapter observes
the same calibrated World scope and loses access when the separate store grant
or the live anchor scope is revoked.
XR Setup offers a separate one-use storage grant for the next Play session.
The operator can revoke storage during Play and keep an independently granted
live preview.
Native permission denial, loss of the owning session, or withdrawal of the
storage feature also fences the exact store connection. Cached lookup access
stays withdrawn until the host retires the connection and opens a new one.
Editor Play Save prepares the optional anchor record before canonical capture.
A localized World anchor gets a protected lookup scoped to the Play sandbox
world with a one-day expiry. Repeated saves in that scope reuse the lookup.
The first native write remains provisional until that exact Save reaches a
terminal outcome. A known unpublished result removes the write, with failed
cleanup retried on the same connection. Committed and unknown outcomes retain
the record because a published slot may refer to it.
Load stages the record under the Scene restore transaction. The provider may
start a new localization only after the Scene and anchor record commit.

`HoroXRAnchorSaveIntegration` provides the separate optional local durability
lane. The selected host binds one canonical Save participant per durable anchor
record and supplies the exact current XR scope plus a protected local store.
Version 1 stores only fixed-width provider and partition routing, an inert
protected-store lookup key, the access revision and expiry. The native reference
or localization map remains solely in that local store. The record contains no
native handle, live XR identity, pose, sample time or environment observation.
Share/export and cloud composition require a separate privacy decision.
The host supplies the staged participant's final publication port to the
aggregate Save commit gate. Restore validates provider, schema, current access
and expiry before lookup and revalidates the active grant before publishing.
Missing and stale records carry no reference. An available reference restores
as Unlocalized until the selected provider produces new live evidence through
`XRSpatialAnchors`. Provider failure rolls back staging. A host without a
selected protected store cannot bind this participant.

The native OpenXR host can separately admit `XR_MSFT_spatial_anchor_persistence`
on the cold save/restore lane. The connection belongs to the live anchor scope
and a revocable persistence grant. Enumeration and writes have a fixed
capacity. A revoked write is removed before delivery, with cleanup debt retained
for retry. Native restore creates a fresh Locating identity and publishes a pose
only after a later successful tracking sample.

The protected OpenXR Save adapter namespaces provider names by partition and
access revision. It resolves expiry metadata on the cold lane and passes only
the opaque lookup key to canonical Save. A replacement native store connection
invalidates the earlier adapter, even within the same live anchor scope.

Plane/mesh snapshots
are bounded observed evidence and never mutate authored Scene, Physics or Navigation
without an explicit destination-owned adapter and transaction. The portable plane publication
authorizes one session and calibrated World origin at a time. It accepts a complete ordered
batch at a bounded cadence and expires it by runtime-clock age. The owning host withdraws
the publication on tracking, permission, origin or session loss. An empty valid batch removes
earlier observations. A consumer that copies a bounded subset of hit data retains the
original scope and runtime sample time and checks both against the current plane
publication before using the copy. Provider identifiers and geometry from previous grants must not be
persisted or reused by the host.

Hit tests cannot invoke
UI/gameplay/editor actions, and light estimates cannot rewrite authored lights/exposure.

The Android OpenXR light estimator can be created only on the exact session
that enabled the light-estimation extension, after application consent and
platform scene-understanding permission. The native session owner retires the
estimator before destroying its parent session. A denial observed during
startup invalidates that exact grant, including when the native capability
query or estimator creation also fails. It publishes at most one ambient
and one directional observation, with validity, the provider's update time
and the exact World origin. Repeated samples do not extend their lifetime.
Native intensity channels are provider-relative. Renderer admission requires
an explicit conversion and lighting policy before these observations may
influence scene lighting.

The portable XR projection validates an explicit source color interpretation,
relative scene scale, maximum channel value, and directional convention. It
produces ACEScg ambient color and a renderer `RenderLight` in the calibrated
World axes. The application supplies the directional identity from its scene
lighting domain. Consecutive samples may blend while both remain fresh at the
current presentation cutoff. Missing lobes, withdrawal and replaced grants
discard the corresponding contribution. Keeping
the same native timestamp cannot extend the age of a contribution. These values
are presentation inputs and do not mutate authored lights or exposure. The
[Android directional-light structure](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrDirectionalLightANDROID.html)
carries provider RGB and a direction without selecting the engine's color or
lighting policy.

The Vulkan Editor viewport can prepare a separate multipass environment
lighting program. It consumes an explicit, renderer-owned ambient and
directional contribution on the same multiview frame binding as geometry.
The selected XR host loads this optional program from the offline-cooked
`shaders/runtime/multiview-environment-vulkan.horoshdr` and matching
`.reflection.json` in its packaged asset root. Both absent selects the ordinary
program. An incomplete or foreign artifact pair fails package validation.
The Play host reads the optional application-owned light publication only on
focused frames with the environment program admitted. It checks the exact frame,
prediction, session, and calibrated World scope before binding renderer inputs.
An absent, invalid, or withdrawn publication leaves that frame neutral.
When an installed platform owner provides light permission evidence, Play can
start the native estimator after a separate World-scoped application grant.
The native owner retires that grant even when it observes denial before
estimator creation. Restoring permission then requires a fresh grant.
It samples at the admitted tracking cutoff, projects through the bounded
calibration policy, and rechecks the grant before encoding a lit frame.
Withdrawal prevents further sampling. The native session retains any pending
estimator retirement until the control lane can finish it.
Each binding starts with neutral lighting. Omitted contributions use the same
color as the ordinary projection, and withdrawing a contribution requires no
change to scene lights, exposure, or the projection attachment layout.
The app owns provider activation, permission, scope, and conversion to ACEScg.
The native event owner withdraws light and spatial anchor observations alongside passthrough when
focus, origin, Play admission, or the session is lost. A later focus event
cannot restore the withdrawn grant. Native calls already in progress may
finish, but their results cannot become visible. The same boundary closes
admission to the anchor store and invalidates the consent generation used by
plane capture and eye gaze. The editor checks that same generation before
returning its cached gaze sample. Native handle destruction remains on the
owner lane after any in-flight borrow completes.
When native snapshot cleanup reports permission, session, or feature loss,
plane capture withdraws the previous geometry immediately and retains the
native handle only for cleanup retry.
If consent is revoked during context completion or discovery submission,
the in-flight call reports permission denial and the owner keeps any returned
context or future until it can retire it.
Malformed future poll or completion responses revoke the grant before the
provider can publish geometry. The owner keeps any pending future or returned
handle for cancellation and cleanup on the control lane.
Anchor creation and restore recheck their grants before creating a reference
space. If access was withdrawn while the native anchor call was in flight,
the owner retires the partial anchor and leaves existing durable records intact.
If a native plane query reports permission or session loss, previous geometry
is withdrawn before snapshot retirement. Failed destruction remains retryable
without restoring access to the observations.

The FB reconstruction passthrough route requires an explicitly enabled
version-3-or-newer extension, a separate operator grant, two admitted layer
slots and platform permission. It submits the runtime reconstruction underlay
before the same frame's virtual premultiplied projection. The Renderer must
produce the exact alpha-bearing projection receipt. The native session owner
withdraws the layer on focus, origin, runtime or consent loss and retires its
native objects before retiring the session. It rechecks the live permission
source before native creation, between startup steps, and before publishing
the grant. Withdrawal stops startup and rolls back the native objects already
created for that grant.
Permission is rechecked even when a startup query fails. If permission was
withdrawn, the grant is retired and the native error remains a cause of the
permission denial. A denial reported by the runtime also retires the grant
before native handles are created, even when the platform callback still
reports permission.
If the grant is withdrawn during the final native session validation, the
owner rejects the layer and attempts to pause the provider before returning
control to the application. When cleanup fails during activation rollback,
the cleanup error includes the original activation failure as its cause.
The compositor rechecks platform authorization after its last native session
validation and before submitting the reconstruction layer. If the platform
withdraws permission at that point, Editor Play ends the frame without layers.

The signed Editor Play composition accepts this permission from an explicit
installed platform authority. Its next-Play operator grant is consumed once.
If XR Setup observes platform denial, it withdraws the live grant immediately.
Restoring platform permission requires a new operator grant before passthrough resumes.
The app validates the grant against the current session and the same prediction
that maps the native reference space into calibrated World. The compositor
uses the exact renderer alpha receipt only after the acquired image and GUI
references retire. Without a platform authority or live grant, Play submits its
ordinary opaque projection. The current installed platform compositions do
not supply a passthrough permission authority.

## Android And Standalone XR

Standalone Android-class headsets require the Android runtime host in addition
to XR implementation. Android activity lifecycle, native surfaces, permissions,
storage, ABI packaging, deployment, thermal state, and device diagnostics are a
parallel critical path.

```text
Android runtime host --------+
                             +--> standalone device qualification
XR runtime/render/input -----+
```

PC streaming or tethered evidence does not qualify the standalone path. Each
connection mode is a separate qualification tuple.

## Immersive AI Authoring Boundary

Immersive AI authoring is owned by the Editor AI system, not XR. XR contributes
timestamped poses, rays, selections, interaction events, and session identity.
Audio contributes an admitted timestamped capture stream. A provider-neutral
speech service contributes transcript hypotheses. AIA aligns this evidence and
invokes approved MCP/editor capabilities.

Editor-owned authoring proxies and real gameplay objects may both provide
spatial evidence. AIA does not own grabbing, throwing, contact generation,
physics, or the gameplay meaning of those objects.

Voice, gaze, pointing, contact, or a final transcript never constitutes
approval. Agent-proposed scene mutations require a visible preview and an
explicit approval bound to the proposal/document revision. Application uses the
editor command/transaction owner so a successful proposal is one coherent undo
entry and failures cannot partially mutate the scene.

## Diagnostics And Qualification

Setup and diagnostics consume the same typed runtime snapshots as production
code. They show loader/runtime discovery, system/session state, view
configuration, interaction profile, optional extensions, permissions,
swapchains, frame timing, tracking confidence, and redacted failure details.

Setup view models show requested, effective, availability/reason and evidence level as
separate fields. Editors validate drafts and invoke application commands; they never call
native XR or persist local discovery/evidence into project settings. Metrics admit only
finite dimensions such as registered backend/profile/phase/outcome classes—never device
names, serials, native strings/paths, live IDs, poses, gaze or environment geometry.
Native frame metrics distinguish the session-loss grace period at wait, begin
and end. An end during that period clears its native call obligation and
withdraws projection history without publishing presentation or cadence
evidence. Loss closes admission until the host retires the session.
Wait and begin only advance the frame for their documented return codes.
An unexpected non-error result retains the reservation for quiescent
recovery and produces no completed wait or begin observation.
Only `XR_SUCCESS` from `xrEndFrame` records frame acceptance. An unexpected
result keeps the native completion obligation for quiescent recovery and
produces no accepted projection, coverage or cadence observation.
Swapchain acquire, wait, and release accept only their documented outcomes.
An undocumented non-error result closes image admission. The owner retires
renderer references before destroying the swapchain, without issuing a release
receipt or retrying an uncertain native image operation.

The editor's XR Setup command reads the selected application's discovery and graphics
evidence through the same typed port available to non-graphical consumers. A session
test runs between complete frames while Play is idle. It creates and inspects an
unpublished native session on the selected graphics binding, then retires it before
reporting success. Native permission denial is reported separately. Test teardown
failures keep ownership in the application for a bounded explicit retry, and block
Play preparation until the owner has retired the abandoned session.
Reopening Setup revalidates retained evidence even after a queued retest was
cancelled. While the refresh is queued, Setup withholds the previous pass and
display measurements. Revalidation waits until Play releases the XR owner.
A successful refresh restores current evidence without
opening a new native session. A stale result is withdrawn.

The same packaged preflight produces a sealed runtime compatibility row after
its private session is retired. The row keeps the signed component, deployment
and loader digests, the accepted wire API and its declared interval, the vendor
implementation version, the exact system/renderer facts, and finite graphics,
time and hand extension evidence. The verified package owns the redistributable
loader. The official loader selects the external runtime, and signed deployment
metadata declares unique OS ABI dependency names. The application neither
packages nor opens a vendor runtime directly. Device qualification consumes this
row only while the verified installation, runtime attempt and exact graphics
device remain current. Both Setup and the terminal probe require the same native
opaque stereo target, shared eye extent, and RGBA8 UNORM format as Play. The row
contains no physical-device test result.

On Windows and Linux the packaged terminal host can supervise one bounded
Desktop OpenXR probe through the installed Editor.

```text
horo-engine --probe-xr-package <windows|linux> system-default <runtime-name>
  <hmd-system-name> <install-sha256> <editor-executable> <editor-sha256>
  <installation-root> <project> <trust-roots> <catalog> <catalog-signature>
  --connection <tethered|wireless-streaming> [--timeout-seconds 1..90]
```

Pass the command as one argument vector and quote runtime or file names with
spaces in the calling terminal. Both digests use `sha256:` and 64 lowercase
hexadecimal digits. The expected installation digest is the selected OpenXR
component digest from package verification. The expected executable digest
identifies the installed Editor artifact. The probe holds the installed product
launch lease, removes OpenXR runtime/layer environment overrides, and passes the
exact project and signed catalog paths to the child. The child privately
compares the runtime-reported runtime and HMD names before running reversible
preflight. The existing terminal interrupt handling and process deadline retire the child and its owned descendants.
The terminal reads one bounded evidence record from the child's stdout. It
publishes success to stdout only after a zero exit and an unchanged executable
digest. A typed failure with the same requested installation, host, runtime/HMD
identity, renderer and `desktop-local` connection reaches stderr only after a
matching failure exit and successful process retirement. The record reports a
fixed reason such as permission denial, rejected runtime, stale evidence or
unsupported profile. Native diagnostic text and device labels stay in the
child.

With `--connection tethered` or `--connection wireless-streaming`, the terminal
emits one `horo-xr-desktop-qualification-v2` record. Its fields are the installed component
digest, expected executable digest, host, loader route, renderer, digest of the
explicit runtime/HMD pair, declared connection mode, and outcome. The runtime
probe cannot observe the physical transport. The declaration binds the receipt to
one connection mode, which the physical smoke test must verify separately.
The `preflight` outcome on
stdout appends runtime and graphics versions, reference-space and swapchain
format counts, and the admitted provider route mask. The launcher requires
nonzero runtime and graphics version majors, at least two reference spaces,
at least one swapchain format, and the graphics and platform time routes.
Hand tracking and eye gaze remain optional. Typed outcomes on stderr
cover stale or busy packages, timeouts, unavailable runtime and rejected receipts.
The timeout defaults to 90 seconds. `--connection desktop-local` still emits the
version 1 diagnostic record. Omitting both options keeps the child-receipt
format. Use version 2 for release qualification. Per-unit
headset selection, remote installation, connection transport provenance,
interaction profile, and physical-device smoke results require separate runs.

XR Setup also presents the current session inspector. It joins session/capability
generation and revision with the latest same-owner Input tracking cutoff. The
report distinguishes waiting, unfocused, event backlog, current and retired
evidence. Pose and hand rows summarize validity and confidence. Action rows
show presence and binding/device generation, with an explicit omitted count
beyond the display budget. The editor receives no action payloads, native
handles, pose or joint coordinates, gaze, camera or room data. The inspector
cannot authorize sensitive capture.
Stopping, lost, and destroyed sessions withdraw capability and tracking rows.
The Inspector marks a retained report as unfocused or waiting when it lacks
focus or a current tracking sample. Setup test admission reports stale
capability and request capacity using localized guidance. A rejected request
leaves the last completed test and its guidance visible.

Detailed capture is an explicit bounded operation with channels, duration/frame/byte
limits, privacy purpose, retention/export and a manifest recording completeness,
truncation and drops. Sensitive channels are unavailable unless separately admitted;
development build type is not consent.

Support evidence is keyed by the full tuple:

```text
headset model
+ runtime and version
+ operating system/platform host
+ renderer backend and driver/device class
+ connection mode
+ interaction profile
+ admitted extension/capability set
```

Qualification categories describe planning intent rather than product-name
guarantees:

| Category | Meaning |
|---|---|
| Reference | Primary regularly tested development tuple |
| Compatibility | Additional or constrained tuple tested for compatibility |
| Enterprise | Hardware/access-dependent professional target |
| Conditional | Requires an external runtime, licensed SDK, or platform target |
| Future | Deliberately outside the current release commitment |

Every result is `Passed`, `PassedWithLimitations`, `Failed`, `Blocked`, or
`NotRun`, with evidence provenance and known issues. Simulator and replay results
are never reported as physical-device qualification. Refresh rates and render
extents are recorded from runtime enumeration, not a static headset table.
Smoke summaries, check receipts, and specialized captures keep dedicated
evidence identities. A digest assigned to a product build, package receipt,
or preflight in any matrix row cannot serve as physical smoke evidence.
The OpenXR editor host enables the optional display refresh rate extension
when the runtime exposes it. The prepared session records its bounded,
ascending list in integer millihertz. Unsupported or invalid enumeration
leaves the list empty. Session loss during enumeration rejects preparation.

## Performance, Concurrency, And Shutdown

- Frame-hot snapshots use bounded owner-backed storage and avoid heap allocation,
  blocking I/O, logging-string formatting, and contended locks.
- Runtime event polling and frame submission occur on their declared owner
  threads. Native callbacks publish bounded state and do not mutate scene data.
- The backend-neutral session and frame gates share the session coordinator's
  construction thread. Adapters deliver generation-tagged events and complete
  frame work on that thread. Off-thread calls cannot publish or retire state.
- Activation checks its caller's cancellation token between resource stages.
  A cancelled attempt retires the completed stages in reverse order and keeps
  the previous session publication until another activation commits.
- A committed replacement or confirmed host retirement withdraws the outgoing
  session and capability plan before releasing its resources. Release callbacks
  see an empty publication until a replacement is published or shutdown completes.
- Diagnostics observe revisions and snapshots at their own cadence; they never
  stall frame production.
- Extension providers, action/profile state, spaces, images, and captures are
  invalidated by session generation.
- Shutdown stops new frame/input work, cancels owned jobs, drains valid runtime
  transitions, retires GPU resources, and destroys dependencies in reverse order.

## Validation

Required automated coverage includes:

- loader absent, runtime unavailable, unsupported system, and permission denial;
- session lifecycle, focus/visibility loss, instance/session loss and recovery;
- one-view, stereo, unsupported greater-than-two, and recorded variable-view data;
- extension dependency, promoted-to-core, rejection and provider invalidation;
- action/profile changes, tracking loss, hand-joint bounds, and haptic cancel;
- image acquire/wait/import/release, resize, loss and frames-in-flight teardown;
- fixed foveation/dynamic resolution fallback and history invalidation;
- deterministic simulator, capture/replay and fault injection;
- sensitive-data redaction and diagnostic bundle policy.

Physical-device evidence is required for every declared supported tuple. Missing
hardware is reported as `NotRun`; deterministic fakes do not silently satisfy a
device release gate.

The [XR foundation qualification guide](../../guides/xr-foundation-qualification.md)
maps foundation contracts to reproducible checks and identifies the owners of
separate runtime and physical-device evidence.

## Related Documents

- [XR Ownership, Runtime Composition and Capability Tier](../../adr/157-xr-ownership-runtime-composition-and-capability-tier.md)
- [OpenXR Loader, Backend Packaging and Host Composition](../../adr/158-openxr-loader-backend-packaging-and-host-composition.md)
- [XR Action, Tracking and Input-Projection Ownership](../../adr/159-xr-action-tracking-and-input-projection-ownership.md)
- [XR Rendering, OpenXR Compositor and Renderer Ownership](../../adr/160-xr-rendering-openxr-compositor-and-renderer-ownership.md)
- [XR Interaction, Runtime UI, Locomotion and Accessibility Ownership](../../adr/161-xr-interaction-runtime-ui-locomotion-and-accessibility-ownership.md)
- [Mixed-Reality Ownership, Privacy and Capability Tier](../../adr/162-mixed-reality-ownership-privacy-and-capability-tier.md)
- [XR Tooling, Diagnostics, Privacy and Qualification Ownership](../../adr/163-xr-tooling-diagnostics-privacy-and-qualification-ownership.md)
- [XR Setup UI Reference](../../../mock-studio/designs.md#architecture-runtime-xr-setup)
- [Rendering Architecture](./rendering-architecture.md)
- [Render Backend Parity Contract](./render-backend-parity-contract.md)
- [Input Architecture](./input-architecture.md)
- [Physics Architecture](./physics-architecture.md)
- [Game UI And HUD](./game-ui-and-hud.md)
- [Accessibility Architecture](./accessibility-architecture.md)
- [Audio Architecture](./audio-architecture.md)
- [Runtime Lifecycle](./runtime-lifecycle.md)
- [Platform Abstraction](../foundation/platform-abstraction.md)
- [Android Platform Host](../foundation/android-platform-host.md)
- [Editor AI Agent Architecture](../editor/editor-ai-agent-architecture.md)
- [Application Security](../security/application-security.md)

### Simulation Action Snapshot And Input Collection Migration

The existing `XRTrackingSnapshot` now carries a bounded action prefix, exact binding-plan
revision and session/device provenance alongside independently valid simulation poses.
It does not introduce another latest-pose owner. Records name plan-local indices, never
native paths or gameplay action IDs. Boolean/scalar/vector payloads, finite ranges,
canonical order, complete capacity, current devices, focus and loss state validate before
any value is published. Controller pose loss alone does not invalidate a scalar button.
Presentation-late pose evidence still cannot enter this simulation publication.

Snapshot device/pose/action storage is inline at fixed ceilings (64/320/256). Pose
capacity entries are inert private storage; only validated populated prefixes are exposed.
Construction and value copies do not allocate, but they copy bounded inline capacity.
The ABI changes deliberately: all XRApi/runtime/native/public consumers must rebuild;
trailing zero action capacity and empty action spans preserve tracking-only source callers.
`sizeof(XRTrackingSnapshot)` and its record types are recorded by the actual consumer
qualification, not estimated as a speed improvement. This trades fixed value/copy storage
for absence of per-sample heap storage; no measured throughput claim is made.

`HoroXRInputBindings::XRInputProjection` registers only the exact existing resolved schemas
through the host-bound Input collection port. Hosts constructing plans directly
must supply nonzero action-set, resolved profile and physical-control IDs. Use
`ResolveXRActionBindings` to obtain them. The projection checks the distinct set
and profile limits and rejects conflicts before reserving an Input source.
At the frame cutoff it validates the current snapshot,
session, origin and binding revision before staging a whole scalar contribution. The
application alone commits at the existing input cutoff. Invalid/missing XR input leaves
an empty contribution for that source, preserving valid physical input. Rebinding must
pass Input's real neutral-commit fence. The native sampler remains XROpenXR; this additive
prerequisite does not advertise full controller projection, hand/gaze/haptics or a shipping
runtime until the actual production producer and selected-host chain are qualified.


### Prepared Native Actions And Action-Space Migration

Private OpenXR preparation may create bounded native actions and reference/action spaces
on the same attempt-owned native session before `XRSessionLifecycle` issues a candidate.
The capacity comes from the validated product schema, not a fabricated negotiated frame
limit. Unpublished native borrows keep both action and space admission limits zero.
Preparation exposes no Horo session, sampling opportunity or Input publication. After
complete census/feature negotiation, the existing resource transaction binds those SAME
children to its canonical candidate; it does not create another instance/session or
attach action sets twice. Failed cleanup retains exact native debt, and spaces retire
before their borrowed pose actions, sets, session and loader. Reentrant native callbacks
cannot mutate these retained arrays during preparation, synchronization or sampling.

`XRSpaceKind::Action` is additive at numeric value 4; View/Local/Stage/World remain
0/1/2/3 and Count advances to 5. The enum's byte representation and containing structure
layout are unchanged, but callers rebuild against the new closed vocabulary. The source
consumer audit found no persistent serializer or wire codec for this enum; session/space
identities remain transient and must not be persisted. The existing XRApi header owner
is unchanged. Pose validation now admits an Action source with the SAME session/origin
and independent-validity checks. Multiview still requires an explicitly World target;
Action never aliases Local, View or World. Closed-vocabulary consumers must use Count
and reject unknown values; no existing reference-kind migration is required.

Private native grip/aim POSE_INPUT actions remain physical tracking sources in the
existing native action owner, separate from canonical scalar Input actions. Native
spaces exist before their typed identities are bound; identities are issued only for
successfully created children and the lifecycle-issued candidate. Location uses exact
runtime-domain time with the simulation cutoff evidence and prepared base-space origin.
Unavailable native components are absent, including undefined inactive payloads; an
identity transform is only the explicit native space offset, never a tracking fallback.
Presentation prediction cannot replace a committed simulation snapshot.
The fake runtime also keeps the two streams independent. Loss of a predicted
view completes the frame without a projection layer. Controller actions remain
eligible according to the committed device evidence and session focus.


### Same-Instance Session Restart And Private Native Receipts

The non-installed native owner may retire a quiescent session while retaining its
already discovered instance, system, verified loader and immutable startup graphics
requirements. This is a Play lifecycle operation, not a new session authority.
The application first closes sampling and retires action spaces, actions, swapchains
and renderer references. `RetireSession` then destroys the session and releases its
borrowed graphics binding; only successful retirement permits another preparation.
A failed destroy preserves the exact native session, binding and loader for explicit
retry. Full `Close` debt cannot be converted back into reusable discovery, and
reentrant or foreign-lane destruction is rejected without releasing parents.

A private native-child receipt advances only after a successful non-null native
session creation. It survives session-only and full retirement, has no clock or
canonical candidate meaning, and never enters public XR/Input snapshots. Action
attachment compares this receipt with the native handle so a runtime recycling the
same handle on the same discovery attempt cannot revive a previous attachment.
`XRSessionLifecycle` remains the sole issuer of Horo session generations; its
history does not rewind when a native child is destroyed. Existing atomic `Create`
callers retain their original create-or-cleanup semantics. Native host consumers
rebuild for the trailing private borrow field; no installed public ABI changes.


### Workspace Input And Typed Play Handoff

The private workspace-to-application XR port borrows the workspace's existing
`InputActionCollection` only after its canonical project input profile and context
are installed. It observes the existing `EditorPlayState`; the enum values and
controller ownership do not change. The enum declaration moves to the narrow
non-installed host interface, propagated by `HoroGui` because existing workspace
view-model consumers need that same declaration. Installed public headers gain no
Editor or OpenXR dependency. Controller and GUI consumers rebuild; there is no
persisted Play-state format or alternative boolean Play authority to migrate.

Workspace leave and failed-enter recovery revoke the projection before releasing
the existing context. A non-allocating destructor fallback closes only input
admission; native children and renderer-completion debt remain application-owned.
Desktop composition may omit the port, while explicitly selected XR failures are
preserved and forwarded to the existing Play owner. This bridge alone is not
production XR frame or shipping-runtime qualification; the application must still
wire real session activation, canonical input cutoff, rendering and retirement.

### Built-in simulator incarnation and synthetic artifact identity

The built-in native application host's bounded discovery-attempt issuer occupies
runtime-generation values 1 through `UINT32_MAX` (enforced before increment in
`OpenXRApplicationSession::PrepareDiscovery`). The built-in simulator's shared
cold factory issuer occupies values `2^32` through `UINT64_MAX-1`. Both simulator
factories use this one atomic nonwrapping issuer; exhaustion denies construction.
The atomic protects concurrent cold owner creation only. Prepared steps do not
issue runtime incarnations or perform atomic operations. Reset/replay retain the
owner incarnation while the canonical fake lifecycle issues a new session.
Independent or destroyed/recreated simulator owners therefore cannot admit each
other's retained tracking/Input evidence. This reserves domains for the built-in
hosts, not for arbitrary external providers or independently loaded engine copies;
external providers must coordinate their incarnation namespace with their host.

Synthetic scenario artifacts persist relative controls and semantic binding
compatibility, never those live incarnations. Replay rebinds through the same
canonical fake session, tracking publication and actual Input binding coordinator.
Each session consumes strictly increasing Input serials and nondecreasing host
simulation time. Rejected cutoffs cannot advance playback or enter a recording.
Paused frames may repeat the same simulation time under a new Input serial.
The tracking publisher independently requires nondecreasing runtime and
simulation timestamps. Once it admits a device packet, both time bounds survive
focus loss and later snapshot failure for the lifetime of that session.
Recorded simulator interaction has fixed simulator-development purpose,
memory-until-explicit-export retention and synthetic-only export. Native
pose/history capture remains unavailable through this workflow.
