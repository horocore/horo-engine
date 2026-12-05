# Android window and presentation integration

The window and presentation contract is tracked under
[#2259](https://github.com/horocore/horo-engine/issues/2259). Device support
is determined separately through the physical host matrix below.

## Explicit composition and effective profile

`qualification-vulkan-development` selects `vulkan-android` before native window
admission. It uses API 29 or newer and declares `arm64-v8a` and `x86_64` as
development ABIs, with `distributionQualified: false`. The existing input/package
profiles keep their explicit `renderer: none` composition.

The new sibling backend uses Vulkan 1.1 render-pass, submission and fence
operations. Its effective development profile additionally requires actual
`VK_EXT_swapchain_maintenance1` support and feature enablement, its instance
dependencies, and one graphics queue that supports the actual Android surface.
Missing support returns a typed unsupported result. This narrower profile is not
a claim that every Android Vulkan Baseline device supports this implementation.

Graphics profile schema 2 declares `prefer-opaque-else-inherit-alpha-one`.
Swapchain creation prefers a reported OPAQUE composite-alpha bit. If the surface
reports only INHERIT among those choices, the backend selects that exact bit as
native-window-default composition, without claiming verified native opacity.
This path accepts only clear alpha 1; other alpha values fail before command
recording. PRE_MULTIPLIED and POST_MULTIPLIED are not substituted. Schema 1's
OPAQUE-only declaration is intentionally replaced, and stale or altered policy
metadata fails closed. Renderer, mode, maintenance and queue constraints remain.

The implemented renderer operations are primary-output clear, presentation and
their lifecycle. Resource creation, material/geometry graphs, compute and other
unimplemented operations reject explicitly; their capability bits remain absent.
The desktop Vulkan 1.3 implementation and its shader profile are independent.

## Native ownership and generation authority

The existing `AndroidLifecycleController` and its bound `AndroidLifecycleAdapter`
remain the sole Activity, window and presentation identity authority. The private
`AndroidWindowHost` retains actual `ANativeWindow` references through NDK calls.
Its derived snapshot contains committed generations, pixel extent and a facts
revision. Android types never appear in an installed public header.

There are eight bounded native occurrences and 64 leases per occurrence. Creation
uses two cold allocations; successful observations and lease operations use fixed
storage. Loss immediately prevents new acquisition of that occurrence. An old
reference survives through the renderer's lease until genuine native retirement.
Loss followed by the same pointer issues a new lifecycle generation. Duplicate
observations of the same live occurrence are idempotent.

The application owns one GameActivity callback fanout. It preserves the existing
Input bridge, commits lifecycle observations, refreshes window facts, and polls
the explicitly registered renderer. Device initialization precedes native window
and presentation creation. A late loss for one generation cannot retire its
replacement. A zero extent admits no frame.

The native-free, app-owned `PresentationAdmission` helper reconciles actual output
readiness with the exact committed window facts. It refreshes the canonical
presentation generation after replacement or resize, including a changed receipt
while readiness remains true. Presentation readiness and Activity permission are
separate: frame execution additionally requires Running and Resumed states.

The qualification host enforces a 16 ms baseline interval between frame
attempts on its monotonic clock. Android Battery Saver, low or critical memory,
and severe-or-higher thermal pressure each select a 32 ms interval.
The diagnostic reports thermal pressure first, memory pressure next, and
Battery Saver last. The host returns to the baseline from the last
actual attempt once the active signals clear. Pause and
presentation loss stop attempts, and resume starts without a backlog. The
policy gates frame attempts after input
commit and leaves display refresh, simulation scheduling and authored
settings to their existing owners.
The deployment report carries the native owner's selected pacing mode,
its minimum attempt interval in milliseconds, and the number of attempts
issued before that transition, alongside the distinct Android observations.
These are policy and attempt measurements. Presentation and GPU completion
have their own evidence.

For a foreground pressure and recovery run, pass `--observe-seconds` to the
Vulkan deployment command and leave time for installation and launch in
`--timeout`. The observation can run for 1–120 seconds. Perform the pressure,
background and resume steps separately on the selected device during that
window. The report retains ordered lifecycle and pressure transitions from the
same process as launch, with relative timestamps and native attempt counts when
available. It bounds the retained timeline to 512 entries and 10 KiB. A detected
log gap, conflicting observation or exceeded bound marks the timeline truncated.
The completion flag records the sampling window. Device qualification requires
the actual pressure, pacing, backgrounding and recovery observations in the report.

The Vulkan qualification Activity observes Android's thermal status while it
is resumed. Its optional deployment evidence contains a process-local
revision and a platform status. A paused Activity publishes `inactive`.
Missing service or registration failure is reported as `unsupported` or
`unavailable`. The Activity sends only the current conservation decision to
its native frame owner. Retirement revokes that Activity's mailbox token before
attempting Java cleanup. JNI binding and retirement run outside frame admission.

The Activity samples Android's system low-memory state on resume. On Android 14
and later it samples every five seconds while foregrounded to detect new pressure
during a session, since the platform no longer delivers the running trim callbacks.
Older devices use running trim levels to report `moderate`, `low`, or `critical`
and schedule checks only while conserving to detect recovery.
A transient sample failure reports `unavailable` and retains the last accepted
conservation decision until a successful recovery sample or pause. Backgrounding
cancels the pending sample and clears the Activity's conservation request. The
deployment report contains the typed state and its process-local revision.

The resumed Vulkan Activity reads Android Battery Saver on entry and whenever
the protected power-mode broadcast arrives. The observer reads the current
value from Android's PowerManager and publishes only state transitions. The
deployment report carries `enabled`, `disabled`, `inactive`, `unsupported`,
or `unavailable`. The same foreground receiver independently reports battery
charge percentage and charging state from Android's protected sticky battery
broadcast. A missing or malformed snapshot gives `unavailable`. An explicit
battery-absent report gives `unsupported`. Pausing the current Activity
withdraws both observations.

The resumed, focused Activity obtains the Android-reported refresh rate from
the display attached to its window. It samples on focus and on notifications
for that display, and withdraws the value on focus loss or window detachment.
The optional report records a bounded rate in millihertz when a rate is
available. Frame cadence, display completion, and OpenXR headset refresh have
their own authorities.

## Nonblocking acquisition and retirement

Availability polling observes the native output and advances retirement. It does
not acquire a swapchain image. Frame acquisition occurs only in `BeginFrame`;
exact typed backpressure skips that attempt without claiming a presented frame.
GPU credit exhaustion does not create a new presentation lifetime.

Rendering completion and presentation retention have separate fence proofs. An
unused acquired image is returned only after its acquisition and any accepted
rendering have completed. The old swapchain, surface and window lease remain
owned until all relevant debt retires. The backend never calls device/queue idle
as a normal-frame resize, replacement or shutdown shortcut.

Fence observation uses `vkWaitForFences` with exactly one fence, `waitAll = true`
and timeout zero. `VK_TIMEOUT` preserves pending ownership; only actual
`VK_SUCCESS` supplies the signal proof. The [zero-time operation does not wait](https://docs.vulkan.org/refpages/latest/refpages/source/vkWaitForFences.html).
The development emulator produced disagreeing `vkGetFenceStatus` and zero-time
wait results for maintenance present fences; this path still requires a direct
successful native query of that exact fence. Completed image
reacquisition does not substitute for the separate present-fence signal, and no
elapsed-time, accepted-submit count or extra blocking wait releases its resources.

After destroying an old surface tuple, the readiness poll returns unavailable
with that native output genuinely absent. A later poll imports the replacement;
the application can observe the real loss boundary even when window facts did
not change. This uses no synthetic busy timer or fabricated completion.
During the next import, native surface loss or temporarily inconsistent
Android and Vulkan extents leave presentation unavailable. The backend rolls
back that candidate and retries on a later poll. Unsupported formats and
other native failures keep their explicit errors.

The maintenance extension's present fences cover presentation resource lifetime,
which differs from command completion. The Vulkan specification describes both
the [present-fence lifetime contract](https://docs.vulkan.org/refpages/latest/refpages/source/VkSwapchainPresentFenceInfoKHR.html)
and [queued present operations, including expected surface errors](https://docs.vulkan.org/refpages/latest/refpages/source/vkQueuePresentKHR.html).

## Build boundaries and current evidence

`HoroPlatformAndroidWindowInternal` and
`HoroRenderVulkanAndroidHostInterface` stage only their deliberate non-installed
headers. The application helper has its own private target. The Android
qualification graph compiles the same Foundation, RenderApi and backend-registry
source inventories and dependency pins as the full engine; it substitutes no
renderer or lifecycle implementation. Public header ownership is unchanged.

The portable window owner has passed 16 host protocol cases, and the existing
lifecycle suite has passed 11 cases, all without failures or skips. These tests
use an explicit native-reference ledger and do not execute an Android GPU.
The integrated host build passed. Five application-admission and 15 Vulkan
protocol cases also passed without failures or skips; these still use explicit
fake native operations. The first genuine NDK compilation passed the new Android
source files but found the shared API portability problems described below.
Renewed pinned NDK API 29 compilation and linking passed independently for both
ARM64 and x86_64. Package assembly and actual device lifecycle runs remain
separate pending evidence. Fresh host regression qualification passed 399 cases
across window, lifecycle, application admission, Vulkan protocol, graph inspection,
frontend and material binding suites, with no failures or skips. Affected
public-header consumers built. The package suite passed 36 tests, including actual
command dispatch of the new profile. These tests do not substitute for an Android
runtime run.

The qualification shared library exports only its GameActivity JNI initialization,
native Activity creation and native loop entry points. Engine implementation
symbols remain local to this application binary; it is not an engine SDK shared
library. The linker tracks the export map as an input. ELF metadata and dependency
closure passed the existing bounded package validator for both development ABIs,
including each ABI's pinned shared C++ runtime. API 29 provenance and 16 KiB load
alignment passed. Actual same-directory CMake reconfiguration from the Vulkan
development preset to `android-debug` removed the renderer recipes and host
Vulkan definition; the explicit renderers-disabled profile remains independent.

The package command accepts `--profile qualification-vulkan-development` and the
existing serialized Android package CI matrix includes it with both declared
development ABIs. That workflow has not yet qualified this source revision.

Canonicalization keeps `resources.arsc` uncompressed, then the existing `zipalign`
step aligns stored entries to four bytes (native libraries additionally use
16 KiB alignment). Package inspection rejects compressed resource tables.
This preserves the [Android 11+ resource-table installation requirement](https://developer.android.com/about/versions/11/behavior-changes-11#app-packaging)
for the declared target API, beyond merely verifying an APK signature.

The pinned NDK 28.2.13676358 and CMake 3.31.6 are available locally. GameActivity
3.0.5 was checked against the repository's archive digest. Existing package
assembly policy remains Linux-only; a macOS native compile does not establish a
qualified Linux package or physical Android tuple.

For a native-free verification pass, enable `HORO_BUILD_RENDER_VULKAN_ANDROID`
and `BUILD_TESTING` in an existing host CMake cache. Build
`HoroAndroidLifecycleTests`, `HoroAndroidWindowHostTests`,
`HoroRenderVulkanAndroidTests` and `HoroAndroidPresentationAdmissionTests`.
The Vulkan protocol cases inject native operations to verify headless denial,
surface loss and replacement, and deferred release while renderer debt is
outstanding. The admission suite covers pause, stale Activity tokens and one
simulated hour of throttling, backgrounding and recovery for
[#2264](https://github.com/horocore/horo-engine/issues/2264).

### Physical host matrix run

For [Android Runtime Host Cross-Device Qualification](https://github.com/horocore/horo-engine/issues/2265),
declare one row per device, Android OS/API, ABI and renderer path. Record the
device class, firmware build digest, transport, package digest and source
revision. Keep phone, tablet and standalone headset rows independent, and log
the renderer or ABI restriction when a declared combination is unavailable.
Maintain a separate record for each emulator run.

| Device class | ABI | Renderer profile | Physical result |
| --- | --- | --- | --- |
| Phone | arm64-v8a | `vulkan-android` | `NotRun` |
| Tablet | arm64-v8a | `vulkan-android` | `NotRun` |
| Physical development device | x86_64 | `vulkan-android` | `NotRun` |
| Standalone Android XR headset | Actual supported ABI | Declared headset host profile | `NotRun` |

These entries track candidate coverage. Select an exact device and Android
build before recording a result. The Vulkan development profile requires
API 29 or newer and the surface features described above.

Use the signed Vulkan development package. Select the expected digests from
the package output and device inventory before deployment.

```bash
python3 scripts/project.py android-deploy \
  --artifact "$PACKAGE_OUTPUT" --profile qualification-vulkan-development \
  --sdk "$ANDROID_HOME" --device "$DEVICE" --connection usb \
  --expect-apk-sha256 "$APK_SHA256" --expect-device-build-sha256 "$DEVICE_BUILD_SHA256" \
  --timeout 180 --observe-seconds 120 --diagnostic-bundle "$CAPTURE_ZIP"
```

| Scenario | Record for each declared tuple |
| --- | --- |
| Lifecycle and presentation | Cold launch, background/resume, Activity recreation and window replacement. Record generation and extent changes, frame-attempt suspension and recovery, and the visible result. |
| Input, permission and storage | Observe input neutralization over focus loss, relevant grant/denial/revocation, and the storage operations permitted by the test application. Use an application that exercises any capability absent from the Vulkan diagnostic activity. |
| Pressure and recovery | Record a baseline, the applied workload and refresh mode, observed thermal or memory pressure, pacing changes, and recovery after pressure clears. Repeat with separate windows when one capture cannot cover the sequence. |
| Deployment and interruption | Retain the redacted completion or partial result, including any disconnect, timeout or cleanup failure. Reuse the declared device selection and digests on reruns. |

Record each scenario's actual outcome and limitation. A deployment result of
`complete` proves capture completion for the selected build. Approve the
matrix row after reviewing the required scenarios and keep untested rows
`NotRun`. Use the resulting host evidence alongside the separate
[XR device smoke run](xr-device-qualification.md) for a standalone headset.

For an XR release, store the reviewed host result as bounded JSON with
`schemaVersion: 1`, `evidenceLevel: "PhysicalDeviceQualification"`, and
`status: "Passed"` after all four scenario groups pass. Set `headsetModel`,
`hostVersion`, `renderer` and `sourceRevision` to the exact values for this run.
Include `deviceBuildSha256`, `abi` and `androidApi` from the measured Android host.
Set `deploymentSha256` to the SHA-256 digest of the successful
`qualification-vulkan-development` deployment report from the command above.
Retain the original JSON from stdout or `android/deployment.json` in the
diagnostic bundle. The release checker requires the same build, ABI, API level
and source revision, a matching physical ADB connection, and an active native
presentation with at least one accepted frame and no crash. Pin both the APK
and Android build digests when collecting this report.
Current Vulkan diagnostics identify the presentation generation and its own
accepted-frame count. After a surface replacement, the deployment and release
checks require an accepted frame from the replacement generation. Older
receipts with only cumulative counts remain readable.
Optional pressure readings and observation windows must retain the deployer's
typed fields and transition order. The release checker rejects incomplete
windows, duplicate transition identities, and unrecognized fields.
The `checks` object maps `lifecyclePresentation`, `inputPermissionStorage`,
`pressureRecovery` and `deploymentInterruption` to SHA-256 digests of the
redacted observations. Keep the interruption result separately, including a
partial report when the scenario interrupts deployment. Store the receipt,
deployment report and observations by digest in the XR evidence directory.
The XR matrix links the host result through
`androidHostQualificationSha256`.

### Native correction-batch runtime evidence

The alpha-selection and exact one-fence zero-time polling correction passed
21 Vulkan protocol cases and five application-admission cases without failures
or skips. Both pinned NDK API 29 development ABIs compiled and linked again.
The package parser suite passed 36 tests. These are separate evidence streams.

A local diagnostic APK rebuilt both native ABIs from this correction batch,
retaining the previously qualified CI Java/assets and recording dirty-source
provenance. Both native link recipes and binary markers were checked to exclude
the diagnostic dlsym wrapper and calibration probes. On the owned API 35 ARM64
emulator with host GPU, the untraced package produced the expected clear pixels
and sustained accepted Present calls before and after Home/resume. Window and
presentation generations advanced from one to two on native window replacement.
A 320x640 to 640x320 change retained window generation two, changed the actual
native extent and facts revision, temporarily revoked readiness, then published
presentation generation three and the expected pixels. Returning to 320x640
published generation four. A separate 320x640 to 480x800 change recreated the
Activity and recovered at the new native extent. Accepted Present counters are
not GPU/display-completion receipts. The emulator exited cleanly; the measured
owned process-tree peak stayed below 2.5 GiB.

These are bounded emulator results, not physical-device, all-driver or 16 KiB
runtime acceptance. The locally assembled diagnostic package does not replace
the Linux-only delivery assembly path or CI qualification of this unpublished
correction batch. Local managed Sonar is waived on this Mac; Codacy was not run,
and no overall local-analysis clearance is claimed.

## Shared Render API portability migrations

### Inspection cancellation

Graph inspection now uses the existing `Horo::CancellationToken` from Foundation instead of `std::stop_token`. The pinned Android NDK r28 libc++ does not provide the latter; this changes the actual API rather than introducing a standard-library shim, experimental library flags, or a disabled inspection path.

The changed signatures are `CaptureRenderGraphInspection`, `ExportRenderGraphInspection`, and `RenderFrameScope::CaptureInspection`. Pass `Horo::CancellationSource::Token()` and request cancellation with `RequestCancellation()`. Default arguments remain `{}` and mean no cancellation. Callers that explicitly spell function-pointer/member-pointer types must replace `std::stop_token` with `Horo::CancellationToken` and rebuild; no compatibility overload remains. Existing callers using the default argument need no source change. `RenderGraphInspection.h` directly includes the owning Foundation header; public-header ownership and target dependency direction are unchanged.

Cancellation remains polling-only at the same validation, bounded-copy and JSON-append checkpoints. Failure still returns the existing typed inspection cancellation outcome, no partial snapshot/export, and preserves the prior published snapshot. Token copies/polls do not allocate; cancellation sources remain explicit tooling-owned state. No frame automatically captures inspection. Unit tests retain default/pre-cancel/feed-preservation coverage and add inherited Foundation-token cancellation through capture/export. Two standalone consumers enforce the exact new free-function and frontend member signatures. This is a narrow graph-inspection migration: unrelated uses of standard stop tokens are unchanged.


### Flat material batches

Both `RenderMaterialPass::precedingPasses` and `RenderMaterialExecutionRequest::precedingPasses` now have type `RenderMaterialBorrowedBatch<ExactPass>` instead of `std::span<const ExactPass>`.

The former self-referential standard-span member instantiated `std::span` while its element type was incomplete. That violates the standard-span complete-element requirement; Android NDK r28.2 libc++ diagnoses the problem while declaring the enclosing implicit copy constructor. Adding a default member initializer or an anonymous union did not fix the actual NDK failure and would not establish standard conformance.

The replacement is a material-specific readonly borrowed flat batch with pointer/count storage. It owns no pass, resource, native object or retirement authority, and allocates nothing. It exposes only default-empty construction, const-compatible span/fixed-array construction, data/size/empty, readonly iteration and indexing. Constructors accepting standard spans are templates whose span element is deduced at the actual completed-type call site. Standard-span interoperation uses its ordinary contiguous/sized-range constructor after the pass type is complete. No raw pointer/count constructor is provided; no generic range framework or standard-library suppression is introduced.

Enclosing structs remain aggregates and preserve designated initialization. Ordinary existing std::span assignments and fixed-array initializers remain supported. Batch copies remain trivial and preserve the exact original pointer/count borrow. Existing admission limits, nonrecursive flat-batch rules, synchronous borrow lifetime and submitted-frame lease/resource pins are unchanged. This does not make a borrowed array survive caller storage destruction.

This is a deliberate public field-type and C++ ABI/source migration. Rebuild every engine, backend, app and consumer using MaterialBinding.h together; binary compatibility with previously compiled modules is not claimed. Code spelling the old exact member type must use the new batch type or obtain a standard span after the element is complete. No existing in-repo callers required source edits: production writes standard spans and GL/Vulkan fixtures initialize fixed arrays, both supported directly.

