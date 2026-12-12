# XR Foundation Contract Qualification

[XRA-001.8](https://github.com/horocore/horo-engine/issues/2116) qualifies the
backend-neutral foundation contract. Its scope covers the product profiles,
capability evidence, owner generations, coordinate and time domains, session and
frame transitions, and loss or shutdown. Release evidence levels and ownership
follow [ADR-163](../adr/163-xr-tooling-diagnostics-privacy-and-qualification-ownership.md).

## Reproduce the foundation matrix

Configure an XR-disabled graph to verify that applications can omit the native
backend and SDK. Configure a separate native-enabled build to exercise the
backend-neutral and OpenXR dispatch contracts together. The OpenXR tests inject
deterministic dispatch and resource adapters. The commands below use Ninja and
assume the intended platform compiler is on `PATH`.

```sh
cmake -S . -B build/xr-foundation-off -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON -DHORO_BUILD_EDITOR_GUI=OFF -DHORO_ENABLE_IMGUI_UI_TESTS=OFF -DHORO_BUILD_XR_OPENXR=OFF -DHORO_VERIFY_XR_DISABLED=ON
```

Run the backend-neutral matrix from the repository root with Python and
`defusedxml` installed. The four Catch targets build their Core, API, View Plan,
Runtime and fake host header consumers through CMake dependencies. Build the
Input Bindings header consumer explicitly. The standalone public fake runtime
consumer must also run to verify that shutdown reaches `Destroyed`.

```sh
set -e
build=build/xr-foundation-off
cmake --build "$build" --target HoroXRCoreTests HoroXRApiTests HoroXRRuntimeTests HoroXRActionBindingTests \
  HoroXRInputBindingsPublicHeaderConsumer HoroXRFakeRuntimePublicHeaderConsumer
selection='^HoroXR((Core|Api|Runtime|ActionBinding)Tests::|FakeRuntimePublicHeaderConsumer$)'
ctest --test-dir "$build" -R "$selection" --show-only=json-v1 > "$build/xr-foundation-cases.json"
ctest --test-dir "$build" -R "$selection" --no-tests=error --timeout 60 --output-on-failure --output-junit xr-foundation-results.xml
python3 scripts/dev.py qualify-xr-foundation --discovery "$build/xr-foundation-cases.json" --output-junit "$build/xr-foundation-results.xml"
```

The verifier requires each named scenario in `XR_FOUNDATION_EVIDENCE` and
matches every discovered case to one successful JUnit result. Keep both
reports with the configuration and build logs. The reports alone cannot
verify compile-only consumers, SDK exclusion, or physical device behavior.

To add injected OpenXR dispatch evidence, run the separate native-enabled
matrix below. Keep its results separate from the backend-neutral reports.

```sh
cmake -S . -B build/xr-foundation -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON -DHORO_BUILD_EDITOR_GUI=OFF -DHORO_ENABLE_IMGUI_UI_TESTS=OFF -DHORO_BUILD_XR_OPENXR=ON -DHORO_BUILD_RENDER_VULKAN=ON
cmake --build build/xr-foundation --target HoroXRCoreApiPublicHeaderConsumer HoroXRViewPlanPublicHeaderConsumer HoroXRApiPublicHeaderConsumer HoroXRRuntimePublicHeaderConsumer HoroXRFakeRuntimeHostCompositionConsumer HoroXRInputBindingsPublicHeaderConsumer HoroXRCoreTests HoroXRApiTests HoroXRRuntimeTests HoroXRActionBindingTests HoroXROpenXRTests
ctest --test-dir build/xr-foundation -R "^HoroXR(Core|Api|Runtime|ActionBinding|OpenXR)Tests::" --timeout 20 --no-tests=error --output-on-failure
```

| Contract | Evidence level | Reproducible exercise |
|---|---|---|
| Native XR omitted and headers remain target-owned | StaticContract | XR-disabled dependency-policy configure plus the XR API, Runtime, Input Bindings, and fake host consumers |
| Backend-neutral identity, time, spaces, tracking, and view shapes | DeterministicFake | `HoroXRCoreTests` checks identities, tracking snapshots, and pose and time domains. `HoroXRApiTests` checks projection limits and mono, stereo, and quad render plans. Unsupported production view configurations reject intact. |
| `XRProjection1_0` and `XRTrackedInteraction1_0` admission | DeterministicFake | `HoroXRRuntimeTests` exercises every required feature, checks all unavailable state categories under both profiles, and verifies explicit optional fallback or disablement, finite limits, and stale plan rejection. |
| Session, frame, and tracking transitions | DeterministicFake | `HoroXRRuntimeTests` checks wrong-thread use, invalid order, partial preparation rollback, cancellation, focus or tracking loss, runtime replacement, repeated Ready transitions, cleanup debt, and shutdown. |
| Canonical Input handoff | DeterministicFake | `HoroXRActionBindingTests` exercises the Input cutoff, owner and revision fencing, neutral state on profile loss, cancellation, and declared fallback. |
| Loader and native lifecycle boundaries | DeterministicFake | `HoroXRCoreTests` exercises loader absence, system and runtime availability, and policy failure. `HoroXROpenXRTests` checks native dispatch order, partial enumeration, frame/image and action cleanup, and explicit retry after staged failure. |

Keep the configuration result and CTest output with the tested revision,
compiler, and platform. A native-enabled build with injected dispatch is still
deterministic fake evidence.

The XRA-001.8 run on Windows x64 with MSVC 19.44.35229 and CMake 4.3.1
in Debug passed the XR-disabled graph check and built the four header consumers
that existed at the time.
All 249 headless CTests passed (60 API, 63 Runtime, 14 Input Bindings, and
112 OpenXR dispatch tests). The run used no real runtime session or device.

The modular build was also checked in Debug on macOS arm64 with AppleClang
21.0.0 and CMake 4.1.2. With `HORO_BUILD_XR_OPENXR=OFF` and
`HORO_VERIFY_XR_DISABLED=ON`, configuration confirmed that the native targets
and SDK were absent. The four backend-neutral suites passed all 182 CTests
(56 Core, 22 API, 86 Runtime, and 18 Input Bindings). To reproduce this subset,
use the backend-neutral matrix above. Its current selection includes the
additional standalone public shutdown test.

On 2026-12-12, a Linux x86-64 build with GCC 14.2.0, CMake 3.31.10,
Release flags `-O0 -DNDEBUG` and `HORO_BUILD_XR_OPENXR=OFF` passed all 246
backend-neutral CTests (75 Core, 33 API, 115 Runtime and 23 Input Bindings).
The Core and Runtime suites also passed with successful assertions printed.
This second run detects allocation probes that accidentally include reporter
work. Run it from the build directory after building the four targets above.

```sh
ctest -R "^HoroXR(Core|Api|Runtime|ActionBinding)Tests::" --timeout 20 --no-tests=error --output-on-failure
./tests/HoroXRCoreTests -s -r compact
./tests/HoroXRRuntimeTests -s -r compact
```

This Linux run used deterministic fixtures. Native dispatch, hardware behavior
and optimized frame timings remain unmeasured by this run.

## Controller, hand and consent evidence

[XRA-003.9](https://github.com/horocore/horo-engine/issues/2136) also needs the
simulator and the editor's consent and output controls. Use a GUI-enabled build
with testing enabled and native XR disabled. These cases run without a display.
Use Python with `defusedxml` installed. Run from the repository root and
retain the revision, build flags, discovery manifest and CTest report together.
The verifier checks that the matrix scenarios are registered, each selected
case is enabled and labelled for headless XR, and every discovered case ran
successfully exactly once. Update `XR_INPUT_EVIDENCE` in `scripts/dev.py` when
renaming a required case or replacing it with equivalent coverage.

```sh
set -e
build=build/xr-input
cmake --build "$build" --target HoroXRCoreTests HoroXRRuntimeTests HoroXRActionBindingTests HoroXRSimulatorTests HoroEditorXrSetupModalTests
selection='^Horo(XR(Core|Runtime|ActionBinding|Simulator)|EditorXrSetupModal)Tests::'
ctest --test-dir "$build" -R "$selection" --show-only=json-v1 > "$build/xr-input-cases.json"
ctest --test-dir "$build" -R "$selection" --no-tests=error --timeout 30 --output-on-failure --output-junit xr-input-results.xml
python3 scripts/dev.py qualify-xr-input --discovery "$build/xr-input-cases.json" --output-junit "$build/xr-input-results.xml"
```

| Area | Headless exercise | Remaining evidence and owner |
|---|---|---|
| Controller bindings | Action Binding checks control conflicts, profile fallback, plan limits and stale revisions before input registration. Simulator covers independent grip and aim loss, disconnect while unfocused, replacement and shutdown. | XR Input verifies actual profile paths and hot-plug behavior on the declared runtime. |
| Fixed-step gameplay | Simulator replays a cancelled axis followed by committed movement through the player collection. The fixed update sees no cancelled movement, one press across catch-up ticks and one release after a neutral frame. | Application composition verifies real device sampling at the host cutoff. |
| Hands | Core checks palm and joint cutoff agreement, conflicting space generations and gesture derivation. | Hand tracking owner measures confidence and loss behavior on supported devices. |
| Gaze | Editor XR Setup exercises rejected grants, retry, distinct pointing and rendering choices, and combined withdrawal. | Privacy and platform owners verify actual permission denial, revocation and sample retirement in the native session. |
| Haptics | Editor XR Setup checks output receipts and cancellation eligibility. Runtime checks unsupported activation and preservation of the prior script. | XR Input verifies output and cancellation on focus loss, disconnect and shutdown with a capable provider. |

These cases qualify individual contracts only. An unavailable feature or a rejected
request provides no evidence of successful device output. The release gate below
still applies.

## Open release evidence

These rows record evidence outside this foundation run. The release qualification owner
checks every required product tuple and its current evidence before signing off.
An unrun or blocked required row leaves that tuple unqualified.
Use the [shared XR device smoke protocol](xr-device-qualification.md) to collect
evidence for each declared physical tuple.

| Evidence | Status | Owner and work |
|---|---|---|
| Real OpenXR loader/runtime/host session | NotRun | Application composition and OpenXR backend owners exercise declared runtimes and platform tuples under [XRA-002.9](https://github.com/horocore/horo-engine/issues/2126). |
| Physical headset, controller, haptics, and input across declared profiles | NotRun | XR Input and device qualification owners record physical evidence under [XRA-003.9](https://github.com/horocore/horo-engine/issues/2136) and the device entries under [XRA-007](https://github.com/horocore/horo-engine/issues/2166). |
| Renderer/driver presentation, loss recovery, and timing on physical devices | NotRun | Renderer and OpenXR backend owners qualify external-image and compositor behavior under [XRA-004.9](https://github.com/horocore/horo-engine/issues/2146). |
| Tracked interaction, Runtime UI, and comfort in product composition | NotRun | Runtime UI, interaction, and accessibility owners qualify end-to-end behavior under [XRA-005.8](https://github.com/horocore/horo-engine/issues/2155). |
| Supported desktop and standalone product tuples, packaging, and release evidence | NotRun | Product platform and release qualification owners assemble the exact build, driver, connection, profile, capability, and device evidence under [XRA-007.8](https://github.com/horocore/horo-engine/issues/2174). |
