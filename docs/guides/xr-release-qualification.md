# XR 1.0 release qualification

Use the [XR device smoke procedure](xr-device-qualification.md) for each
declared release tuple. The release matrix must include a standalone Reference
tuple and a PCVR Reference tuple. PCVR may be tethered or wireless streaming.
Declare both separately when offering both modes. Qualify every additional
support claim against its own package and physical result.

## Reproduce the examples

Start with the [XR simulator sample](../../examples/xr-simulator/README.md).
Use its normal Play path, the focus and session-loss scenario, a fresh session
reset, and Stop Play. The simulator evidence covers synthetic Input and owner
lifecycle. The headless `HoroXRSimulatorSampleContract` checks the integrated
CLI on live controls, a maximum-length replay, hand tracking and terminal
session loss. It checks that an invalid joint radius cannot replace the last
successful capture and that the next valid session can run.

```sh
cmake --build build/xr-foundation-off --target HoroXRSimulatorSample
ctest --test-dir build/xr-foundation-off -R '^HoroXRSimulatorSampleContract$' --no-tests=error --output-on-failure
```

Use the focused examples below to observe capability boundaries.
Run them from a build configured with `BUILD_TESTING=ON`.

| Example | Run | Observe |
| --- | --- | --- |
| Controller input | Replay `Scenarios/synthetic-movement.json` in the simulator sample | Observe the cube move as the authored `gameplay.move` action crosses the Input cutoff. At replay end, confirm neutral input and an unavailable preview. |
| Hand tracking | Replay `Scenarios/hand-tracking.json` in the simulator sample | The second left-hand sample omits the index fingertip and moves the palm. Both yield a consumed preview, and the cube stays still throughout. |
| World-space UI | Run the authored canvas and OpenXR projection fixtures below | Attach a small canvas to a Scene object. Check its rendered panel, occlusion and interaction admission. |
| Comfort | `HoroRenderVulkanTests "[xr][application][play][locomotion][teleport]"` on the Linux installed-application fixture below | Compare primary teleport, reduced-motion opt-in, reduced-motion opt-out, and a package with no reduced-motion teleport binding. Check that the selected route reaches the Character commit. |

These examples exercise deterministic or simulator paths. For physical smoke,
repeat the corresponding flows on the selected device with the release package.
Use the setup view or package probe to confirm the chosen runtime, renderer and
permissions. If a requested capability is unavailable, retain its typed error
and follow the admitted fallback for that product. For missing display data,
check the runtime's enumeration support and record an explicit limitation. If
tracking stops, verify neutral input before recovering or replacing the session.
Keep exported evidence redacted and scoped to the permission and consent that
were active during the run.

### Try the authored World Canvas example

Open the [World Canvas example](../../examples/xr-world-canvas/README.md)
to cook and inspect the shipped project assets. For automated checks, run the
two fixtures below.

The [authored canvas fixture](../../tests/integration/renderer/EditorVulkanPresentationSmoke.cpp)
creates a world-space canvas with a single green panel. It registers the cooked
UI document and attaches the canvas to a Scene object through `UiCanvasComponent`.
Build `HoroEditorVulkanPresentationSmoke` on Windows or Linux with Vulkan Editor
support and `HORO_ENABLE_GPU_SMOKE_TESTS=ON`. Use a display and set
`HORO_EDITOR_VULKAN_ASSET_ROOT` and `HORO_VULKAN_UI_PAINT_ASSET_ROOT` to the
matching cooked shader roots. Run:

```sh
build/tests/HoroEditorVulkanPresentationSmoke '[native-smoke][vulkan][gui][viewport][authored-canvas]'
```

The fixture uses the real project UI paint source and Vulkan renderer. It admits
interaction after the test supplies a successful presentation receipt. The
[OpenXR projection fixture](../../tests/unit/runtime/xr/OpenXRRealVulkanReprojectionSmoke.inl)
starts with a prepared canvas snapshot and exercises the installed OpenXR host
with a scripted runtime. On Linux, set `HORO_XR_PLAY_NATIVE_COOK_ROOT` and
`HORO_VULKAN_UI_PAINT_ASSET_ROOT` to the matching package roots and run:

```sh
build/tests/HoroRenderVulkanTests '[xr][application][play][reprojection][native-positive][canvas]'
```

Observe the XR projection use the presented canvas, then rebuild synthesis
history when the canvas leaves the view. Record both fixtures as deterministic
evidence. Record device visibility and controller interaction in the physical
smoke procedure for the selected release tuple.

### Try the reduced-motion teleport example

The [installed XR Play teleport fixture](../../tests/unit/runtime/xr/OpenXRApplicationLifecycleTests.cpp)
authors a `select` action and a left-controller Aim pose. Its `locomotion`
binding selects actor `17`, an artificial movement speed of 2.5 m/s, and a
6 m teleport limit. For the configuration with arm swing, the fixture adds
left and right Grip poses and authors `reducedMotionTeleport` as a separate
route. The route is selected only when both `xr.locomotion.reduced_motion`
and `xr.locomotion.teleport_when_reduced` are enabled.

Run the comfort command above after building the Linux fixture. Watch the
fixture's Comfort projection distinguish Available, Selected and Unavailable.
Only primary teleport and the selected reduced-motion route should query and
commit the target. For a physical run, confirm the matching route and limits
in **XR Setup**, then record the actual comfort result for that release tuple.

## Reproduce OpenXR backend checks

In a test build with `HORO_BUILD_XR_OPENXR=ON`, exercise the native adapter
with scripted dispatch and run the package evidence validators independently.
This lane needs the OpenXR and Vulkan headers supplied by the test build.

```sh
cmake --build build --target HoroXROpenXRTests HoroOpenXRInputClockTests
ctest --test-dir build -R '^(HoroXROpenXRTests|HoroOpenXRInputClockTests)::' --no-tests=error --output-on-failure
python -m pytest -q tests/python/test_xr_device_qualification.py tests/python/test_xr_release_qualification.py
```

On macOS arm64 in Debug, the scripted dispatch and clock suites passed 202
CTest cases with the Vulkan renderer disabled. The Python suite passed 229
cases covering package receipt validation and release evidence admission.
Record these results as deterministic evidence. Keep installed-product and
physical runtime/device results in their own matrix entries.

On Linux, configure the build with testing, Editor, Vulkan, and the OpenXR
backend enabled. Build the native application fixture and terminal launcher.

```sh
cmake --build build --target HoroRenderVulkanTests horo-engine
build/tests/HoroRenderVulkanTests "[xr][application]"
ctest --test-dir build -R '^HoroXRPackageLaunchContract$' --output-on-failure
```

Use the configured build directory in all three commands. The installed
application fixture exercises the native dispatch path with a scripted
runtime. It covers session creation, frame admission, event backlog, loss,
replacement, and teardown. The terminal test covers package ownership,
receipt validation, and process retirement. Retain these results as
deterministic fixture evidence. Record unavailable runtime or headset
combinations as `NotRun` in the device matrix.

## Assemble the matrix

Prepare a version 1 JSON matrix with these fields.

| Field | Contents |
| --- | --- |
| `schemaVersion` | Integer `1`. |
| `sourceRevision` | Exact lowercase Git object ID of the release source, with 40 or 64 hex digits. |
| `reviews` | An object with `foundation`, `backend`, `input`, `renderer` and `interaction` keys. Each review has `owner`, `status`, `sourceRevision`, `evidenceLevel` and `artifactSha256`. The owner accepts results against that source revision, including relevant normal, unsupported, replacement and shutdown behavior. Keep deterministic, simulator, runtime and physical levels labeled in the review. |
| `tuples` | An array of rows with a unique `id`, planning `category`, and named `owner`. Each row also has an explicit `releaseClaim` boolean, a `declaration`, a `requiredOptionalChecks` array and a `recordSha256`. |

The interaction review references a JSON report with integer `schemaVersion`
1 and the review's exact `sourceRevision` and `evidenceLevel`. Use
`DeterministicFake` for headless tests with fakes. A `StaticContract` review
cannot establish that the interaction scenarios ran. The `scenarios`
object contains `ray`, `directTouch`, `worldSpaceUi`, `locomotion`,
`reducedMotion`, `trackingLoss`, `captureCancellation`, `invalidTeleport`,
`sessionRestart`, `unsupportedInteraction`, and `shutdown`. Each scenario
has a `status` and an `artifactSha256` for the redacted test output stored
in the evidence directory. JSON scenario outputs follow the same 64 KiB limit
and private field checks as device observations. Embedded `sourceRevision` and
`evidenceLevel` claims must match the review, including inside arrays. Review
opaque logs manually for private information. A scenario passes when its expected behavior is
observed, including rejection or cancellation where expected. If a scenario
is blocked or unrun, keep the interaction review open and record the gap with
its owner. Convert older interaction reviews using their original test
outputs or rerun the missing scenarios. Physical qualification still requires
the separate observations bound to each claimed device tuple.

Each claimed row has a complete smoke `declaration` with `tuple` and
`testPlan`. Use `requiredOptionalChecks` to require `haptics` and
`optionalMR` when the product claims them. When reporting a positive `optionalMR` result,
add the exact `mixedRealityCapabilities` list to the declaration.
Each claimed capability must have its OpenXR route in the tuple's admitted
extensions. Passthrough requires `XR_FB_passthrough`. Native anchors require
`XR_MSFT_spatial_anchor`, and persistence also requires
`XR_MSFT_spatial_anchor_persistence`. Plane tracking and plane-backed hit
testing require `XR_EXT_future`, `XR_EXT_spatial_entity` and
`XR_EXT_spatial_plane_tracking`. Light estimation requires
`XR_ANDROID_light_estimation`.
An unrun claim has a null
`recordSha256` and blocks the gate. A Conditional or Future planning row
uses `releaseClaim: false`. Its declaration and record may be null while
the device owner investigates. If a planning row attaches a smoke record, the
checker verifies its bytes, category, and any declared tuple and test plan. It
reports the record's evidence level and result as planning information. A
simulator observation or a blocked device remains outside release qualification.

Every claimed smoke record must include `provenance.sourceRevision` from the
tested package's build provenance. It must match the matrix's exact source
revision. Older records without this field remain readable by the device
validator. To qualify them for a release, recover the revision from the original
build provenance or repeat the device test with a traceable package.

For each passing display check, store a separate runtime display capture as
JSON. Use `schemaVersion: 1`, the smoke record's exact `tuple` and `provenance`,
and the observed `refreshMilliHertz` and ordered `viewExtents` arrays. Reference
its digest in both `display.evidenceSha256` and the `displayEnumeration` check.
The release checker compares the values and rejects captures from another run
or connection mode. If an older record points to a generic artifact, transcribe
the original runtime capture into this format or repeat the display check.

Each claimed row also has `renderTimingLimits` with `minimumDurationNs`,
`minimumFrameCount`, `maximumPeakFrameIntervalNs`, `maximumMissedDeadlines`,
and `maximumSwapchainFailures`. Use the limits from the declared test plan.
The `renderTiming` check references a separate JSON capture with `schemaVersion: 1`,
the smoke record's exact `tuple` and `provenance`, and these integer measurements:

| Field | Measurement |
| --- | --- |
| `targetRefreshMilliHertz` | Selected rate from the run's display capture. |
| `durationNs` | Sum of the consecutive, positive frame intervals in the sample window. |
| `frameCount` | Number of measured intervals, one for each frame counted in the window. |
| `peakFrameIntervalNs` | Longest of those same intervals. |
| `missedDeadlines` | Number of measured frames that missed the deadline. |
| `swapchainFailures` | Number of measured frames with a swapchain failure. |

Exclude time outside the measured intervals, including leading or trailing
time without a completed interval. The release gate rejects elapsed totals
that cannot be reconciled with the observed peak and frame count. It also
checks every declared limit.
For older records, use the original run's timing measurements to create the
capture and update the check digest, or rerun the timing check with the declared
limits. Planning rows need no timing limits until they are claimed.

For `setup`, `input`, `comfort`, `lifecycle`, and `recovery`, store the
redacted observation and a JSON receipt for each check. Store the same files
for `haptics` reported as `Passed` or `PassedWithLimitations`, including when
the matrix row leaves haptics out of `requiredOptionalChecks`. The receipt
contains `schemaVersion: 1`, `evidenceLevel: "PhysicalDeviceQualification"`,
the smoke record's exact `tuple` and `provenance`, the `check` name, and the
observation's `artifactSha256`. Set the check's `evidenceSha256` to the digest
of the receipt. The gate checks both files and verifies the receipt belongs to
that check and run. One observation can support several checks in its original
run. Other claimed tuples in the same matrix require their own observations,
including when they connect to the same headset in a different mode.
Each generic check receipt references the observation bytes directly. Both
checkers reject a JSON check receipt used as an observation, including receipts
outside the declared check set. JSON observations must fit the 64 KiB record
limit. An observation with a qualification identity must use schema version 1
and identify the same product tuple and smoke run. If it declares an evidence
level, use `PhysicalDeviceQualification`. Those checks also apply to records
embedded in a JSON object or array.
Both checkers reject known private XR fields in structured observations,
including nested device serial numbers, raw poses, gaze samples, camera frames,
and room geometry. Gaze checks cover history and singular or plural origin,
direction, pose and sample fields under both `gaze` and `eye_gaze`, including
arrays of gaze records. Aggregate sample counts remain reportable.
Export aggregate results and redact sensitive content from opaque logs and
media before including them as evidence.
The product build, package receipt, smoke summary, and Android or Desktop XR
preflight receipts cannot serve as physical observations. Use the dedicated
preflight fields for those receipts.
The release checker reserves declared product and preflight artifacts across
the entire matrix, including planning rows, before validating any observation.
A build, package receipt or diagnostic artifact from another tuple cannot fill
a physical check.
An Android diagnostic APK or preflight receipt also cannot identify the product
build or package receipt of any claimed tuple in the matrix. For standalone
Android, the release checker also rejects the qualification host library and
qualification package or deployment provenance in either product artifact,
even when the optional Android preflight is absent.
A Desktop preflight receipt likewise cannot identify a build or a standalone
package. A PCVR row may use its own verified Desktop preflight as its package
receipt when the two roles share the same file.
An installed Desktop component digest identifies that component only. It cannot
identify a product build, package receipt or preflight receipt. Subsystem reviewers
store their own report and may reference these artifacts from it. Declared smoke
records, verified observations, check receipts, and Android host qualification
artifacts cannot serve as subsystem review reports.
Display, render-timing, and reported mixed-reality captures also belong to the
original run and cannot be referenced as another tuple's physical observation.
Adding metadata to these captures preserves their specialized evidence role.
For older smoke records, create receipts from the original
observations if their test run is known. Otherwise repeat the affected checks.

For `optionalMR` marked `Passed` or `PassedWithLimitations`, store a redacted physical-device result
as JSON with `schemaVersion: 1`, `evidenceLevel: "PhysicalDeviceQualification"`,
and the smoke record's exact `tuple` and `provenance`. Add a `capabilities`
object keyed by the names in the declaration. Allowed names are
`passthrough`, `spatialAnchors`, `spatialAnchorPersistence`, `scenePlanes`,
`environmentHitTesting`, and `lightEstimation`. Each entry contains boolean
`operation`, `consentDenial`, `revocation`, `fallback`, and `shutdown`
results. Live anchors also require `relocalization`. Persistent anchors
also require `restore` and `staleLocalization`. Record the passing results
as `true` and reference the JSON digest in `checks.optionalMR.evidenceSha256`.
Use `requiredOptionalChecks` to make a passing result a release condition.
An unclaimed result may remain `NotRun`. For older positive results, recover
the capability list and typed capture from the original smoke run or repeat
the MR checks.
Record failed or unavailable device work in the smoke check status. Keep raw
images, geometry, gaze, anchor tokens, and diagnostic payloads out of this record.
The release owner verifies the underlying observations before approving a claim.

For each declared MR capability, start with consent denied and record the
fallback. Grant access in a new admitted session, exercise the feature, then
withdraw consent while an observation or native operation is active. Verify
that the feature stops publishing and that shutdown retires the provider.
For anchors, compare a fresh localization with a stale or missing restore
after session replacement. For planes and hit testing, check that previously
observed geometry cannot satisfy a placement query after withdrawal. For light
estimation, verify the renderer returns to its neutral environment input.
Record only the result and the capability state for each transition.

A packaged PCVR release claim requires Vulkan and a successful Desktop OpenXR
preflight receipt. The matrix accepts Windows and Linux in `hostPlatform` and
records the operating system version in `hostVersion`. The current Windows
package stops before native activation until its OS ABI load policy is admitted.
Record that preflight as blocked and keep the Windows tuple out of release
support claims while the prerequisite is missing. Keep other PCVR combinations
in planning rows until the package supports their host and renderer.
[Windows installed loader policy](xr-loader-preflight-migration.md#windows-installed-loader-input)

Store the exact product stdout from
`horo-engine --probe-xr-package ... --connection tethered` or
`--connection wireless-streaming` and set the matrix row's
`desktopPreflightSha256` to its SHA-256 when the package receipt
is a separate file. In that case, set `desktopComponentSha256` to the verified
installed OpenXR component digest from the package provenance. The gate compares
this digest with the component reported by the preflight. If the tuple already
refers to the preflight receipt as its `packageReceiptSha256`, both fields can
be omitted. Set
`desktopPreflightSha256` to null to record an unrun preflight. The gate
reports such claims under their assigned owner. The receipt must match the
same executable, runtime and HMD, runtime version, host, renderer, and declared
connection mode as the physical evidence. Generate a separate receipt for each
connection mode. For wireless streaming claims, the physical tuple also identifies
the headset-side streaming application and OS with `streamingClient`. Desktop
preflight establishes the host-side identity. Use the physical run for the
client identity and observations.
Version 3 appends a bounded `display=` field containing a
refresh rate count, ascending rates in millihertz, a view count, and ordered
width and height pairs. A zero rate count means enumeration was unavailable.
The XR 1.0 matrix requires exactly two ordered views in the physical display
capture and in a version 3 Desktop receipt. Version 2 receipts remain usable
for setup evidence because they carry no view measurements. The single-device
checker can also validate four-view measurements for post-1.0 work.
Each release claim requires the remaining physical checks for its declared
connection mode.
The editor Setup view reports unavailable refresh rates or view sizes when the
corresponding inventory is incomplete. A rejected request shows its own guidance
alongside the previous test result and its retained observations.

The XR 1.0 standalone release route requires Android with Vulkan and a
matching physical Android host qualification. Other standalone platforms and
renderer combinations can be recorded as planning rows.

For a standalone Android claim, an optional `androidPreflight` object can
attach the exact JSON stdout from a successful `project.py android-deploy
--runtime openxr` invocation. It contains `receiptSha256` for those stdout
bytes, `apkSha256` for the independently selected diagnostic APK,
`deviceBuildSha256` for the Android build fingerprint recorded independently
for the physical run, the diagnostic `profile`, and `adbConnection` (`usb`
or `tcpip`). Store the diagnostic APK and receipt in the same evidence
directory as the physical record. The checker verifies the source revision,
package and device build, connection, runtime version and process retirement.
It uses the deployer's Android package profile to check the observed ABI and
any API level reported by the receipt. The package's application, renderer and
ABI inventory also have to match that profile when reported.
The checker compares the receipt's provenance, diagnostic host and OpenXR
loader digests with the corresponding entries in the pinned APK. The embedded
provenance must also declare the same source revision, package profile, ABI
inventory and selected ABI image digests. The deployer verifies the APK
signature before installation.
When deployment uses `--expect-runtime-version`, the checker verifies both the
selected version and the observed version against the physical run's tuple.
When the cold OpenXR instance can enumerate the primary stereo recommendations,
the receipt includes both recommended widths and heights in runtime order.
Those recommendations provide setup context. The physical run must still
capture session display modes, refresh rates and view extents for its own tuple.
Use the signed `android-qualification-openxr-quest-development-session` CI
artifact with `android-deploy --runtime openxr --require-openxr-session` to
record the bounded Vulkan/OpenXR session test. To assemble the same diagnostic
variant locally, add `--openxr-session-probe` to the normal signed OpenXR
assembly command. The deployer waits for session creation, reference-space and
swapchain-format enumeration, and session retirement from the same process as
cold discovery. The receipt includes the two capability counts and the selected
ABI. When available, its optional `vulkan13` record contains the Vulkan version
interval reported by OpenXR and the admission outcome. For an eligible interval,
the Activity test asks the same OpenXR runtime to create and retire a Vulkan 1.3
device with dynamic rendering, synchronization2 and timeline semaphores explicitly
enabled. If the independent Vulkan 1.1 OpenXR session census fails, the receipt
preserves the retired Vulkan 1.3 observation and reports the session failure.
Older receipts may omit `vulkan13`. Frame, input and display qualification still
come from the physical run.
Use the signed `android-qualification-openxr-quest-development-renderer-session`
artifact and `android-deploy --runtime openxr --require-openxr-renderer-session`
to check the session created on the canonical Vulkan renderer's device. The
corresponding assembly option is `--openxr-renderer-session-probe`. The process
reports its separate `openxrRendererSession` census after retiring the session
and renderer. Current receipts identify the renderer's application API in
`vulkanApiVersion` and preserve the session's optional
`displayRefreshRates` inventory. The runtime supplies the ascending integer
millihertz values through `XR_FB_display_refresh_rate`. Unsupported, unavailable,
denied, or incompatible enumeration leaves the list empty and keeps the session
result. This preflight inventory complements the release run's separately
verified display and timing captures.
Pass `--require-openxr-projection-target` to require its separate
`openxrProjectionTarget` result for the retired stereo swapchain and image views.
The result records extent, format, view count, and image count. Physical
projection still requires submitted headset frames.
Add `--openxr-action-input-probe` alongside `--openxr-renderer-session-probe`
when assembling the renderer qualification APK. The signed renderer-session CI
artifact includes this option. Pass `--require-openxr-action-input` to capture
`openxrActionInput` on deployment. It records three scalar actions, one pose
action and a committed neutral Input frame after source revocation and native
retirement. The deployment requires successful renderer session census and a
stereo target outcome from the same process, including a recorded target refusal.
Controller sampling and interaction still require physical qualification.
Use the signed `android-qualification-openxr-quest-projection-development`
artifact and `android-deploy --runtime openxr` to record one stereo frame
accepted by the runtime. The immersive profile requires frame evidence by default.
To assemble this variant, choose
`qualification-openxr-quest-projection-development` and add `--openxr-frame-probe`
alongside the renderer session and action Input options. This profile uses a
dedicated immersive Activity identity and targets Android API 34 for Quest 3.
Assembly and deployment inspect the final APK's compiled manifest. They require
the Khronos and Meta immersive categories on the same launcher Activity,
its declared lifecycle flags and native library, Quest 3 metadata, and the
OpenXR runtime broker queries.
The Activity waits for session readiness and uses the runtime's monotonic clock
conversion and predicted Local views. It clears an acquired image on the Vulkan
renderer, retires the GPU work, releases the image and submits two views in one
projection layer. The `openxrFrame` receipt records the selected ABI, two views
and one accepted frame after teardown. A failed frame records its error code
and can also carry a redacted failure `phase`. This distinguishes Activity
pause, runtime event or reference-space notices, frame opening and completion,
and bounded attempt or retirement outcomes. Failed frame evidence leaves the
deployment partial. An OpenXR interval capped at Vulkan 1.2
can admit the dedicated shader-free clear route when the selected device exposes
the required KHR extensions and feature bits. Its renderer receipt records
`1.2.0`; the independent cold `vulkan13` observation can still report
`runtime-api-unsupported`. Physical qualification still records
headset display behavior, performance and controller interaction.
Android deployment also checks that the foreground user is consistent before
installation, launch, and evidence publication. A user switch invalidates the
run. The receipt omits the Android user number.
The OpenXR deployer checks the Android kernel boot timestamp before installation,
launch, cleanup and receipt publication. A changed timestamp invalidates the
run even when the adb target and system build are unchanged. Cleanup stops
only a process attributed to the original boot. The receipt omits the timestamp.
Cleanup rechecks the selected ADB transport immediately before stopping the
attributed process. A transport mismatch prevents the stop request and the
deployment receipt stays partial.
Every standalone Android release row must include
`androidHostQualificationSha256`, the digest of its reviewed physical
[Android host matrix result](android-window-presentation.md#physical-host-matrix-run).
The XR smoke record must identify its observed build, ABI and API in
`provenance.androidDeviceBuildSha256`, `provenance.androidAbi` and
`provenance.androidApi`. The release checker matches those fields and the
headset, OS version, renderer and source revision to the host result. The checks
must reference redacted host scenario artifacts in the evidence directory,
separate from the completed deployment report and diagnostic package.
The host result must also reference the successful Vulkan Android deployment
through `deploymentSha256`. The checker verifies the report bytes and requires
the same source revision, build, ABI and API, a confirmed physical ADB connection,
a pinned APK and a crash-free native presentation with an accepted frame.
The host receipt, deployment report, diagnostic APK and provenance digests,
and host scenario artifacts cannot identify a product or satisfy a physical
XR smoke check anywhere in the release matrix.
When cold discovery is attached, it must agree with the same build, ABI and API.
The standalone device checker can still read legacy records. The release gate
requires the matched host qualification before any standalone Android claim passes.
The checker accepts only the typed fields emitted by the redacted deployment schema.
Unknown or invalid fields are rejected without printing their contents.
The diagnostic APK and its preflight receipt have separate digests from the
product binary and product package receipt named by the physical smoke record.
The checker rejects any digest shared between these two sets of artifacts.

Store the exact tested executable, package receipt, physical smoke record,
every referenced check observation, and each subsystem review as files in a
local evidence directory. Name each file after the lowercase SHA-256 of its
contents. Preserve the artifact provenance and original format with the run.
The CLI reads JSON inputs up to 64 KiB and verifies evidence artifacts up to
512 MiB.

```sh
python scripts/qualify_xr_release.py xr-release-matrix.json --evidence-dir xr-evidence
```

The command reports missing, stale and failed reviews and tuple results with
their owners. Passing the command verifies the matrix and referenced bytes.
The release qualification owner reviews the captured observations, grants
approval, and records known limitations before publishing a support claim.

## Meta Quest 3 reference route

For [XRA-007.11](https://github.com/horocore/horo-engine/issues/2270), plan a
Reference standalone row with the exact Quest 3 Android build, ABI, renderer,
and OpenXR runtime. Qualify that Android host configuration before the
physical XR run. Use the Quest diagnostic package for the cold-discovery
receipt, then run the shared smoke checks on the separate product package.
Record the active Touch Plus profile and controller behavior, session timing,
refresh and view extents. Check hand tracking and passthrough when the runtime
advertises them and the product grants access. [Meta device comparison](https://developers.meta.com/vr/essentials/compare-devices/)

Keep any cable Link and Air Link qualification in separate Tethered and
WirelessStreaming rows. USB or TCP/IP in the ADB receipt identifies the
diagnostic transport for the standalone run. The standalone and PCVR rows
remain `NotRun` until their own packages and physical observations qualify.

Use the `android-qualification-openxr-quest-development` workflow artifact
for the ARM64 Quest-specific cold-discovery profile. On Windows, when ADB omits
the USB marker, the deployer requires an exact match to one present USB device
in Windows PnP before recording the connection as USB.

An `installed_package_update_incompatible` result can occur when a previous
workflow signed the same application ID with a different disposable key.
Check the signing identity before replacing the package. An
`installed_package_newer` result means the device rejected a downgrade.
Use a compatible build. The deployer never uninstalls an existing app to
resolve these failures because doing so can erase its local data.

## SteamVR PCVR qualification routes

Use a separate planning row for each headset, host and connection route. The
rows below are `NotRun`. Keep `releaseClaim` false and leave the declaration
and record empty until the exact test configuration is selected. Confirm the
SteamVR system-default OpenXR runtime with the packaged Desktop preflight.
During physical smoke, record the active profile on each hand, including any
fallback, and measure runtime-advertised refresh rates and per-view extents.

| Ticket | Planning category and route | Device-specific checks |
| --- | --- | --- |
| [XRA-007.15](https://github.com/horocore/horo-engine/issues/2274) | Reference PCVR, Valve Index tethered | Confirm the Valve Index controller profile and its application mappings. Check grip and aim, tracking recovery with the installed base stations, and the haptic pulse and stop on each controller. [Valve base stations](https://www.valvesoftware.com/en/index/base-stations) |
| [XRA-007.16](https://github.com/horocore/horo-engine/issues/2275) | Compatibility PCVR, original HTC Vive tethered | Confirm the Vive controller profile, including trackpad, trigger, and grip bindings. Exercise tracking loss and recovery with the installed base stations. Record missing actions or layout limitations separately from runtime and renderer failures. [OpenXR Vive controller profile](https://registry.khronos.org/OpenXR/specs/1.0-khr/html/xrspec.html#_htc_vive_controller_profile) |
| [XRA-007.17](https://github.com/horocore/horo-engine/issues/2276) | Compatibility PCVR, HTC Vive Pro 2 tethered | Record the VIVE Console display mode and active controller profile. Apply the declared frame limits to the observed render extents and record peak GPU memory, its units, and the measurement tool during that window. Qualify any separately advertised connection with its own declaration. [VIVE Pro 2 display settings](https://www.vive.com/eu/support/vive-pro2/category_howto/changing-display-settings.html) |

The same SteamVR version can serve several headsets. Each claimed row still
requires a matching package preflight, smoke record and same-run observations.
Run the shared input, display, timing, comfort, haptics, lifecycle and recovery
checks for each device. Keep observed optional-feature limitations with that row.

## Future and conditional headset routes

Start with the [shared smoke protocol](xr-device-qualification.md) and
record each route as a separate planning row with `releaseClaim` false
and `recordSha256` null. Promote a route to a release category only after
the qualification owner approves the required evidence. The device and
release checkers reject Desktop OpenXR preflight
tokens in physical observations, including when a launch log surrounds them.
Keep deployment diagnostics with the package setup evidence.

| Ticket | Candidate route | Qualification prerequisites |
| --- | --- | --- |
| [XRA-007.24](https://github.com/horocore/horo-engine/issues/2283) | Conditional native PlayStation XR | Obtain licensed platform access, use the official toolchain, and ship a test package for an approved Horo console target. Record the console and headset versions and run the shared smoke checks there. The Windows PS VR2 adapter path has its own runtime and feature inventory, including different haptics and eye-tracking availability. [PlayStation PC and console comparison](https://www.playstation.com/en-us/support/hardware/ps-vr2-console-pc-difference/). |
| [XRA-007.25](https://github.com/horocore/horo-engine/issues/2284) | Future Android XR standalone | Qualify the exact Android OS, API level, ABI, device and renderer through the [Android host matrix](https://github.com/horocore/horo-engine/issues/2265). Select the on-device runtime by the measured configuration. The Khronos registry lists Galaxy XR and Aura separately. Enumerate the interaction profiles, refresh rates and view extents on the selected device. [Android XR OpenXR guide](https://developer.android.com/develop/xr/openxr), [Khronos conformance registry](https://www.khronos.org/conformance/adopters/conformant-products/openxr). |
| [XRA-007.26](https://github.com/horocore/horo-engine/issues/2285) | Future Vision Pro interoperability | Use the path-specific decision below to scope a host, client and runtime combination before scheduling a physical run. |
| [XRA-007.27](https://github.com/horocore/horo-engine/issues/2286) | Future Magic Leap 2 standalone mixed reality | Qualify the Android host tuple and signed package, then observe controller and spatial input, runtime permission denial and withdrawal, and environment blending for the admitted MR capabilities. Record the blend mode and observed behavior. The separately registered remote-render route is deprecated by Magic Leap and remains available to previously licensed Enterprise users. [Magic Leap OpenXR manifest guide](https://developer-docs.magicleap.cloud/docs/guides/openxr/getting-started/android-manifest-settings/), [Magic Leap remote rendering guide](https://developer-docs.magicleap.cloud/docs/guides/remote-rendering/remote-rendering-openxr/). |

These routes are `NotRun` for Horo. Record results against the exact host,
package, renderer, connection and headset tuple. Evaluate optional
capabilities against the declared profile and retain permission or runtime
limitations in the qualification record.

## Apple Vision Pro interoperability decision

The Apple Vision Pro target stays in **Future investigation** under
[XRA-007.26](https://github.com/horocore/horo-engine/issues/2285). The
investigation reviewed vendor documentation, the OpenXR conformance registry,
and Horo's platform targets on 2026-11-26. It found a conformant host runtime
for streaming, a separate Apple-native development path, and no qualifying
Horo device result for either path.

| Path | Evidence and Horo decision |
| --- | --- |
| Native Horo app on visionOS | Apple documents a custom Metal renderer driven through Compositor Services, with ARKit providing tracking. Horo's [Metal baseline](../adr/030-metal-platform-and-feature-baseline.md) covers a different platform scope. A visionOS port needs its own signed host, package, lifecycle, tracking and renderer integration. Status: unsupported in the current Horo product. [Apple's custom renderer guide](https://developer.apple.com/documentation/CompositorServices/drawing-fully-immersive-content-using-metal). |
| Native OpenXR runtime on visionOS | The Khronos registry reviewed for this decision lists the Vision Pro streaming entry on a Linux x86-64 host with Vulkan. It lists no on-device Vision Pro OpenXR tuple. The ratified Metal graphics binding specifies how a runtime exchanges Metal resources. An OpenXR loader and that extension alone cannot establish runtime availability. Status: unsupported in the current Horo product. [Khronos conformance registry](https://www.khronos.org/conformance/adopters/conformant-products/openxr), [Metal binding specification](https://registry.khronos.org/OpenXR/specs/1.1/html/xrspec.html#XR_KHR_metal_enable). |
| Host OpenXR over CloudXR | Khronos lists the NVIDIA CloudXR Runtime streaming-to-Vision-Pro tuple for OpenXR 1.0 and 1.1 on Linux x86-64/Vulkan. NVIDIA documents a visionOS client and Apple documents a foveated client path. The Horo application would run on the host. The headset would receive frames and supply admitted input over the stream. Status: first interoperability candidate, pending Horo qualification. [NVIDIA's CloudXR runtime guide](https://docs.nvidia.com/cloudxr-sdk/latest/usr_guide/cloudxr_runtime/getting_started.html), [Apple's foveated streaming guide](https://developer.apple.com/documentation/foveatedstreaming/streaming-a-cloudxr-application-to-apple-vision-pro-with-foveation). |
| Compatibility apps and community streaming | A compatible iPad or iPhone app runs in a window. ALVR describes a separate PC/SteamVR streaming path for Vision Pro. Neither supplies a Horo qualification record. Any ALVR test requires its own host runtime, driver and client tuple and cannot inherit the CloudXR result. Status: outside the current Horo release scope. [Apple's compatibility guide](https://developer.apple.com/documentation/visionos/determining-whether-to-bring-your-app-to-visionos), [ALVR project](https://github.com/alvr-org/ALVR). |

Keep planning rows free of unobserved runtime and device values. This row
registers the streaming investigation without creating a release claim.

```json
{
  "id": "vision-pro-cloudxr",
  "category": "Future",
  "owner": "xr-platform",
  "releaseClaim": false,
  "declaration": null,
  "requiredOptionalChecks": [],
  "recordSha256": null
}
```

For a CloudXR follow-up, start with the documented Linux x86-64/Vulkan
conformance entry. NVIDIA documents application-managed runtime lifecycle as a
Linux integration path. Confirm the host can initialize that runtime and admit
a connected client before scheduling Horo's product qualification.
[NVIDIA runtime management guide](https://docs.nvidia.com/cloudxr-sdk/latest/usr_guide/cloudxr_runtime/runtime_mgmt_api.html)

Record the exact headset model and identify the client application and visionOS
build in `streamingClient`. Record the host runtime version, OS, loader,
renderer and driver, connection mode, interaction profile, admitted extensions, signed Horo
package, and test-plan revision. Use the [device smoke procedure](xr-device-qualification.md)
to record runtime-enumerated views and refresh rates, tracking and input
neutralization, measured stream and render timing, comfort, and disconnect
and recovery. Exercise optional capabilities only when advertised and
admitted. Qualify each alternate host or client path independently.

Reopen the native OpenXR decision when a reproducible on-device conformant
runtime and graphics binding are available. Evaluate a native Apple-framework
port as a separately scoped backend against Horo's
[XR contracts](../architecture/runtime/vr-ar-architecture.md), including
session lifecycle, per-view rendering, tracking and input, permission
withdrawal, and signed packaging. Reject a release claim when the proposed
path lacks its required runtime, cannot meet those contracts, or lacks the
physical evidence for its exact tuple.

## Open qualification work

| Evidence | Status | Owner |
| --- | --- | --- |
| 1.0 standalone reference declaration and matching physical run | NotRun | Release qualification and standalone platform owners |
| 1.0 PCVR reference declaration and matching physical run | NotRun | Release qualification and desktop OpenXR owners |
| Other advertised modes and device tuples | NotRun | Device qualification owners in [XRA-007](https://github.com/horocore/horo-engine/issues/2166) |
| Integrated release package smoke, timing and recovery | NotRun | Release package, renderer and OpenXR backend owners |
