# Rigid body qualification (PHY-003.10)

Run the headless Catch2 target with the canonical solver enabled.

```sh
cmake -S . -B build/check -DBUILD_TESTING=ON -DHORO_BUILD_PHYSICS_NATIVE=ON
cmake --build build/check --target HoroPhysicsTests
build/check/tests/HoroPhysicsTests '[transform],[ccd],[activation],[dynamics],[mass-properties],[physics][settings]'
```

## Four-tick trajectory

The fixture in `PhysicsContinuousCollisionTests.cpp` uses world 863, scene generation 7,
zero gravity, a 0.05 m thick wall at x = 0 and a sleeping 0.2 m cube at x = −3 m.
The captured collision profile blocks the pair. Failure output includes render rate,
body slot and generation, tick, and the sampled fraction or invalid delta where applicable.

| Stage | Pass condition |
| --- | --- |
| First 60 Hz tick | The cube remains asleep with discrete collision and 1 kg observed mass. |
| Retry tick 2 at 16,666,666 and 16,666,668 ns | Both calls return `DescriptorInvalid`. Publication revision and sleeping state stay unchanged. |
| Tick 2 at 16,666,667 ns | The queued 2 kg mass, 400 m/s launch and linear cast take effect together. The same awake body stops within −0.30 < x < 0.15 m. |
| Ticks 3 and 4 | The awake body retains the new mass, handle and motion quality. |
| Presentation at 30, 60, 120 and 144 Hz | Each rate uses a fresh world. All four poses and both velocity vectors match the 60 Hz run exactly on the same build and machine. Sampled x differs from the weighted endpoints by less than 0.00001 m. The authored seed stays unchanged. |

CanonicalV1 admits only the 60 Hz fixed schedule. The world settings suite checks
rejection of other schedules. The render loop advances an integer phase by 60 per
sample and subtracts the render rate per fixed tick. This includes ticks with no
presentation and ticks with multiple samples.

## Boundary checks

- `[transform]` requires one generation per slot, stale-handle rejection after replacement,
  exact finite translation at the endpoints and midpoint of opposite float limits, atomic
  publication on missing snapshots, and owner-thread checks. Extreme coordinates exercise
  the detached pose evaluator only.
- `[activation]` checks sleep recovery, shutdown, reset, and foreign-thread observation.
- `[mass-properties]` checks SI mass and inertia against primitive and compound fixtures.
  Two 1 kg cubes with 0.125 m edges retain their centre-of-mass inertia within a relative
  tolerance of 10⁻⁷ at common X offsets of 0 and ±8191 m. Detached analytic inputs also
  exercise a 10⁹ m reference offset, unequal masses in both orders, signed products of
  inertia and rejection when the actual moments exceed float range. These checks do
  not expand the solver's local world bounds.
- `[dynamics]` checks typed controls, authority, bounds, and ordering. The native trajectory
  uses the supported velocity mutation. It does not claim solver integration of every
  standalone force and torque command.
- With native Physics omitted, the portable checks still run. The omitted-mode tests
  require explicit capability failure and cannot qualify the trajectory.
