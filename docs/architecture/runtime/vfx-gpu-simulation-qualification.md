# GPU Particle Simulation Qualification

This record covers VFX-003, VFX-003.2, VFX-003.3 and VFX-003.4. The normative
execution, observation and fallback requirements remain in
[VFX And Particles Architecture](vfx-and-particles-architecture.md) and the
[Render Backend Parity Contract](render-backend-parity-contract.md).
ADR-124 currently has Proposed status.

## Equivalence policy version 1

`tests/support/VfxGpuQualification.h` owns the executable policy. Vulkan's
`VulkanVfxGpuNativeSmoke.inl` and Metal's `MetalVfxGpuEndToEndFixture.mm` compare
actual normalized native observations with independent deterministic
`CpuParticleSimulator` instances. The native tests seed eight particles from
the CPU initialization path with effect seed `0x123456789abcdef0` and compare
every particle after each of twelve 0.1-second steps. Box emission and authored
speed, size and lifetime ranges produce distinct seed lanes, exposing stream or
particle indexing mistakes as observation mismatches.

The cases are gravity alone, wind alone, simple attraction alone and the ordered
gravity/wind/attraction/noise composition. GPU initialization, force lowering,
native dispatch, submission acknowledgement, bounded asynchronous observation
and CPU reference advancement use their ordinary production contracts.

For finite binary32 values, a property passes when
`abs(actual - reference) <= absolute + relative * abs(reference)`.

| Observation properties | Absolute tolerance | Relative tolerance |
| --- | --- | --- |
| positionX, positionY, positionZ | 0.00002 | 0.0002 |
| velocityX, velocityY, velocityZ | 0.00002 | 0.0002 |
| rotation, age | 0.00002 | 0.0002 |
| sizeX, sizeY, angularVelocity, maximumAge | 0 | 0 |

Particle identity, packed color, custom flags, alive state and reserved observation
words compare exactly. Nonfinite actual or reference values fail. Headless tests
exercise mismatch detection, absolute-boundary inclusion, the next representable
value beyond the boundary, reference-relative contributions for positive and
negative reference values, exact-property rejection and nonfinite inputs for
every property. Changing the formula or limits requires a policy version change
and renewed native evidence.

Missing native compute produces a visible Catch skip containing the existing typed
capability error. Known unavailable Vulkan loader/adapter results retain their
original code and message. Native validation, malformed packages, dispatch failures,
timeouts and numerical mismatches fail. CTest recognizes all-skipped return code 4.

## Budget policy version 1

The opt-in `HoroVulkanVfxGpuBudget` and `HoroMetalVfxGpuBudget` entries each run
65,536 prepared particles with
gravity, wind and attraction, at a fixed simulation delta of 1/60 second. It uses
a 64 by 64 offscreen RGBA8 target, the existing direct billboard draw and an
authored disabled observation policy. Eight warmup frames precede 64 measured
frames. The host declares a finite 128 MiB admission envelope and a 64 MiB renderer
retention slice. Cold preparation, seed construction and shader loading occur
before measurement.

The metric is CPU wall time from ordinary world preparation through graph
scheduling, compute/draw submission and explicit completion observation. The
nearest-rank p95 is sorted sample 61 of 64 and must be at most 16.667 ms.
The executable prints p50, p95, maximum, workload, adapter and budget identity.
The Vulkan fixture observes completion with `DeterministicTest` purpose. Metal
includes native presentation acquisition and its bounded command-buffer completion
poll in the measured interval. These conservative wall metrics include host and
wait overhead, rather than GPU timestamps. Production frame paths retain their
asynchronous submission behavior. Diagnostics must show
zero observation copies and copied bytes throughout this workload.

`HORO_VULKAN_TEST_DEVICE` must name the exact native adapter for a budget run.
The test's loader host rejects other physical devices before selection and prints
the admitted name and raw driver version. A missing named adapter retains the
backend's typed unavailable result. An unset name visibly skips the budget test.
The Windows fixture leases `vulkan-1.dll` from System32. Linux retains its existing
system-loader paths. Locked JSON and HLSL evidence uses canonical LF text digests,
including on CRLF Windows checkouts. Binary shader payload digests remain exact.
The Metal budget uses the selected real device name and requires the same genuine
authenticated family via `HORO_VFX_GPU_ASSET_ROOT` as the equivalence fixture.
Record the macOS version and build as its driver context alongside the emitted
measurements. A missing package or native device remains a visible evidence gap.

## Collecting a native adapter report

### Windows Vulkan

Open a Visual Studio Developer PowerShell with CMake, Ninja, the Vulkan SDK
and the Khronos validation layer available. From the repository root,
configure a separate Release directory once. Select the exact `deviceName`
printed by the driver. Change the example value for another adapter.

```powershell
vulkaninfo --summary | Select-String deviceName
$env:HORO_VULKAN_TEST_DEVICE = 'NVIDIA GeForce RTX 5080'
cmake -S . -B build/gpu -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DHORO_BUILD_RENDER_VULKAN=ON -DHORO_ENABLE_GPU_SMOKE_TESTS=ON -DHORO_BUILD_EDITOR_GUI=OFF -DHORO_BUILD_RENDER_OPENGL=OFF -DHORO_BUILD_AUDIO_SDL3=OFF
cmake --build build/gpu --target HoroVulkanVfxGpuQualification --parallel 4
```

Repeat the device assignment and final command for each installed adapter.
The target builds the smoke executable and runs both force parity and the
65,536-particle budget. It does not qualify sorted draws or visual parity.

### macOS Metal

In a Metal build with GPU smoke tests enabled, export
`HORO_VFX_GPU_ASSET_ROOT` pointing to the authenticated cooked family.
Run `cmake --build build/gpu --config Release --target HoroMetalVfxGpuQualification`
using the corresponding build directory.

### Reports

Both targets write a fresh `vfx-gpu-*.zip` in the build directory, including
when a case fails or skips. Keep the ZIP with the test result. It contains
the logs, available JUnit files, executable digest, checkout revision,
configuration and backend. A modified checkout is marked with `-modified`
when tracked files differ from HEAD. A ZIP alone does not establish a pass.
The Vulkan target requires the driver to report an integrated or discrete
GPU. CPU and virtual devices cannot qualify physical hardware. Use the individual CTest
cases for software coverage.

### Running an existing binary

Run the following command from a writable build directory with a freshly
built smoke executable. Set `SMOKE` to the absolute path of
`HoroVulkanCommandExecutionSmoke` or `HoroMetalGraphExecutionSmoke`.
For Vulkan, set `HORO_VULKAN_TEST_DEVICE` to the exact adapter name.
For Metal, set `HORO_VFX_GPU_ASSET_ROOT` to the absolute cooked package root.

```sh
cmake -DSMOKE="$SMOKE" -P ../../tests/cmake/RunVfxGpuQualification.cmake
```

Each invocation creates a separate `vfx-gpu-*` directory with the host OS,
executable digest, console logs and Catch JUnit output for both checks.
Keep the directory with the build revision and device inventory. The command
returns a failure for missing, skipped or failed cases, Vulkan validation
errors and missing high-count timing data. It attempts both checks even if
the first one fails. A software adapter run exercises the harness only.

## Compute-less tier matrix

The `HoroVfxApiTests` qualification case exercises Baseline, Standard, High and
Ultra with both Unsupported and Unknown compute facts. Each case uses the same
explicit authored CPU variant, identity 73, with 512 particles replacing a
2,048-particle GPU primary. The variant declares 64 bytes per particle and a
4 ms CPU work ceiling. Resolution must record CompatibleCpu, the exact variant,
particle count, 32,768-byte memory projection and capability/policy revisions.
The fixture host binds selected variant 73 to its explicit 512-particle CPU
descriptor, seeds the genuine CPU simulator, and advances gravity for two steps.
All 512 positions, velocities and ages must match the exact binary-fraction
reference. The 64-byte selection cost is authored metadata, not a measurement of
that simulator's native memory. A 4.0001 ms variant and a RequireGPU source both
reject with MissingVariant.

| Authored composition | Permitted result and visible difference |
| --- | --- |
| Dual CPU/GPU primary kernels, PreferGPU, compute unavailable | Same declared CPU primary, full count, CPU cost admission |
| GPU primary plus admitted compatible CPU variant | Exact recorded authored variant, declared reduced count and CPU cost |
| RequireGPU with unavailable compute | Typed rejection |
| Unsupported source features such as spawning, collisions or over-life programs | Typed unsupported before native activation |
| Headless cosmetic source with explicit NullSuppression variant | Recorded suppression under the existing headless resolver contract |
| Gameplay-required source | CPU authority and compatible requirements remain mandatory |

The compute-less matrix covers resolver admission and this fixture host's
authored CPU substitute execution. Native copy, map, dispatch,
completion and driver qualification require the separate native runs. GPU
observations retain their authored cosmetic/diagnostic purpose and never grant
gameplay authority.

## Evidence status

The initial Windows inventory reports Vulkan instance version 1.4.341, NVIDIA
GeForce RTX 5080 with driver 610.88 and AMD Radeon(TM) Graphics with driver
2026.04.17. Inventory alone leaves native simulation, parity and budget evidence
pending. Metal requires a compatible macOS host and the authenticated cooked
package selected by `HORO_VFX_GPU_ASSET_ROOT`.

| Backend and composition | Required evidence status |
| --- | --- |
| Vulkan, Windows RTX 5080 | Native parity and high-count budget pending |
| Vulkan, Windows AMD Radeon | Native parity and high-count budget pending |
| Metal, compatible macOS | External host and genuine cooked package required |
| Compute-less profiles | Headless resolver and CPU substitute execution matrix prepared, test execution pending |
| Null and protocol fakes | Logical ownership/readback evidence only |

Native and headless execution results, exact commands and local analysis status
will be recorded after canonical physical-lock admission permits a bounded batch.

## Acceptance audit on 2026-11-13

| Work item | Existing implementation or added coverage | Remaining acceptance evidence |
| --- | --- | --- |
| VFX-003 / HORO-1716 / #1759 | Child pipeline and qualification sources are present | Available native backends must pass force equivalence and the stated high-count budget; authored fallback outcomes must execute successfully |
| VFX-003.1 / HORO-1708 / #1751 | Closed/Done decision is present in the base; normative VFX documentation specifies opt-in bounded asynchronous observation and CPU fallback | Native and headless runtime evidence is tracked by the implementation and qualification children |
| VFX-003.2 / HORO-1731 / #1774 | Shared SoA-equivalent layout, logical preparation, native force/integration and cooked readback-policy paths are present; unsupported-source and readback-policy regressions exist | Execute logical, frontend, backend and native regression entry points on this worktree; check affected consumers and compute-less composition |
| VFX-003.3 / HORO-1732 / #1775 | Version-one property tolerances, independent CPU oracle, twelve-step native force cases, finite-value and mismatch regression coverage are present | Compile and run headless comparison-policy cases; run real Vulkan parity on both inventoried Windows devices; obtain compatible macOS Metal evidence |
| VFX-003.4 / HORO-1733 / #1776 | Four-profile unavailable/unqualified-compute matrix with genuine CPU substitute execution and the Vulkan and Metal 65,536-particle budget entries exist | Execute fallback cases and native budget runs; record device, driver, build mode, timing distribution, threshold and outcome; retain explicit unavailable-platform gaps |

The delivery branch was rebased onto published parent `3df476ff430a2ad28cd62a8a0c1780ae0fea71bc`.
The targeted Python CI contract checks passed 40 tests after that rebase. Format
and diff checks passed. These checks leave the C++ and native rows above pending.

The earlier full-scope quality check against parent `5d0aff9d6` recorded clean CLI
secrets, incomplete Sonar IDE because the worktree compile database was absent,
and incomplete Codacy coverage for CMake and Objective-C++ inputs. It retained the
Metal fixture's `Lizard_file-nloc-medium` Warning and eight advisory duplication
groups. Fresh full-scope analysis remains required after the final fixes and
compiler context preparation.

The 2026-11-13 coordination policy admits bounded batches through the canonical
physical heavy-build lock. The configure and final-edit preflight attempts found that lock busy and
started no CMake or analyzer child. The latest logs are
`build/vfx-configure-20261113e.log` and `build/vfx-preflight-20261113d.log`. The next bounded VFX batch needs Release configuration
and the `HoroVfxGpuSimulationTests`,
`HoroGpuParticleSimulatorTests`, `HoroVfxApiTests`, `HoroGpuParticleLayoutTests`
and `HoroVfxGpuGraphTests` builds and corresponding CTest entries. Subsequent slots
cover native Vulkan parity/budget runs for the exact NVIDIA and AMD names,
affected option/consumer checks and final analysis. Every heavy child must hold
the canonical repository
lock with its actual open-file handle verified before launch and use one worker.
The published parent's analysis helper now uses one worker for compiler-context
preparation. Fresh full-scope preflight against the PR target remains pending.
Metal evidence requires an accessible compatible macOS host, native device and
genuine package. The draft delivery must retain these incomplete acceptance rows
until actual runtime and quality evidence is recorded.


## Published-head CI evidence on 2026-11-13

The completed PR workflow for `9df83097bfc7bf370f5be7eb6e37cc455ba16c8a`
reported successful Windows/MSVC and Linux/GCC tests, Windows shader contracts,
macOS x64 reference SDK consumers, Android qualification and hosted SonarCloud
and Codacy checks. Its macOS JUnit artifact records 197 passing cases across
`HoroVfxGpuSimulationTests` (15), `HoroGpuParticleSimulatorTests` (7),
`HoroVfxApiTests` (158), `HoroGpuParticleLayoutTests` (9) and
`HoroVfxGpuGraphTests` (8), with no failures or skips in those groups.

The overall CI workflow failed. The Linux shader producer could not download
pinned Lua 5.4.8 because its TLS connection reset. The macOS build then lacked
its required `ui-paint-metal-msl` producer artifact, and native Metal qualification
reported the incomplete build. This evidence does not demonstrate Metal GPU
execution or any measured native budget. The Windows shader report contains
708 passing cases but no Vulkan command-execution or budget entry.

The subsequent Metal budget and actual CPU-substitute execution additions were
not in that published head and require their own compile and execution results.
The refreshed PR target is `origin/codex/editor-improvements` at
`139f8a5ed63ca8698bb3852c9e0cb1eff421dc8d`. Published topic history remains
intact. The resumed full-scope local preflight attempt against that target stopped
at the busy physical build lock before starting an analyzer child. No current
Sonar IDE, CLI secrets or local Codacy result is inferred from hosted checks.


## Separate native parity outcome

`HoroVulkanVfxGpuParity` selects the hidden `[vfx-parity]` case directly and runs
all four twelve-step force scenarios. Its CTest result is independent of the
legacy command suite. Missing compute returns visible skip code 4; passing
unrelated command tests cannot turn that skipped qualification into a pass.
The GPU-enabled Linux CI selection includes this entry and the ordinary command
suite. High-count budget entries remain separate. The explicit selection also
avoids relying on the ordinary suite's truncated success output to infer which
qualification case ran.

## M3 Linux Vulkan evidence for #1775 and #1776

The Release build on Linux x86-64 used GCC 14, Vulkan 1.4.305, Khronos
validation 1.4.309 and Mesa 25.0.7 llvmpipe (LLVM 19.1.7, 256 bits). This
adapter executes Vulkan on the CPU. The runner had a four-core CPU quota.

With `HORO_BUILD_RENDER_VULKAN=ON`, `HORO_ENABLE_GPU_SMOKE_TESTS=ON` and
`BUILD_TESTING=ON`, build the registered command suite and select the exact
adapter reported by `vulkaninfo --summary`. From the configured build directory
with the intended ICD and validation layer available, run

```sh
cmake --build . --target HoroVulkanCommandExecutionSmoke
export HORO_VULKAN_TEST_DEVICE='llvmpipe (LLVM 19.1.7, 256 bits)'
ctest -V --no-tests=error -R '^HoroVulkan(VfxGpuParity|CommandExecutionSmoke|VfxGpuBudget)$'
```

- The registered Vulkan backend passed all four force scenarios over twelve
  steps each using the pinned revision-one additive shader family. This
  exercises compute, draw and readback independently of the revision-two
  view sorting probes. No validation errors were reported.
- The command suite passed four cases and skipped six. The host lacked
  reviewed compiler inputs, the instanced material package and a separate
  transfer queue family. The five headless suites listed in the acceptance
  audit passed 203 tests including the compute-less profile matrix.
- **The 65,536-particle budget failed.** The final run measured 42.181 ms
  median, 109.316 ms p95 and 238.364 ms maximum. Two earlier runs also
  missed the 16.667 ms threshold at 54.243 and 54.514 ms p95. All observation
  copy and storage counters remained zero. These software timings cannot
  establish the budget on the Windows or Metal devices listed above.
