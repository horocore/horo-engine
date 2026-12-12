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
