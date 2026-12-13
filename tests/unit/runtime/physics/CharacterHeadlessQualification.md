# Headless Character lifecycle qualification

Run `HoroPhysicsTests '[character][headless][reload]'` in both native and
native-omitted builds. The tests use cooked Scene bytes, the runtime Scene
service and the application Scene Physics host. No display or GPU is required.

| Composition | Required observation |
| --- | --- |
| Canonical native | Cancel the old grant on a worker before command closure. A new grant supplies the opposite velocity for the same tick and sequence. |
| Canonical Scene reload | Replace the Scene with one command queued. The retired grant, controller and debug request fail with distinct lifetime errors. Both replacement clocks advance together through the abandoned tick without inheriting input. The detached debug snapshot remains readable. |
| Explicit Null, either build | Reloading an enabled controller fails with `CapabilityUnavailable`. The disabled Scene stays published and neither clock advances. |
| Native omitted | Catch2 reports the canonical reload case as skipped. |

## Qualification record

The focused tests ran on Debian 13 x86-64 with Release settings. The native
build used CanonicalV1 and also exercised Null. The native-omitted build ran
the Null case and skipped the canonical case. Both builds used the test
translation unit linked separately against the corresponding engine libraries.

| Additional coverage | Status for this run |
| --- | --- |
| Installed packaged example and gameplay module binary reload | Skipped. The tests exercise cooked payloads and grant replacement only. |
| Ubuntu 24.04, Windows 11 and macOS 14+ | Skipped. These hosts were unavailable. |
| GPU and display backends | Skipped. No rendering backend was exercised. |

For a product run, include `HoroCharacterSceneProductTests` with
`'[character][scene][headless],[character][scene][cli]'` and record the actual
platform, build and backend. Keep the installed package and binary reload
results separate from the host tests.

## Cooked movement and event gate

Run `tests/HoroPhysicsTests '[character][headless][journey]'` from the build
directory. Each of two cooked Scene revisions publishes one parented controller
over one static plane. At 16,666,667 ns per tick, the controller first moves
horizontally at 2 m/s, then adds 10 m/s upward intent. Expect one `Landed`
fact followed by one `LeftGround` fact, matching terminal state, no dropped
events and no duplicates when reading at the current watermark. The old
cursor must fail after reload. Shutdown must clear the host observation.

The gate allows three Character queries per tick, including two capsule sweeps
and a support body read on landing. With the budget reduced to two, the first
tick must fail with `CapacityExceeded` and keep the Character clock and
transform at tick zero with no event publication. Event and debug readback
must make zero owner-thread C++ allocations.
The allocation window excludes host stepping, cooking and Scene replacement.
See [pressure qualification](CharacterPressureQualification.md) for the
separate many-controller advancement workload.

The focused translation unit ran against Debian 13 x86-64 Release libraries
with CanonicalV1. The native-omitted build skips this journey. Cross-domain
restore, animation, input and gameplay integration remain separate gates.
