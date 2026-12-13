# Native scene updates

Native body creation, scene batches, event collection, and continuous collision processing.

## Driven fixed joint qualification

Use a single-configuration build with `HORO_BUILD_PHYSICS_NATIVE=ON`.
Run the headless [constraint tests](../../../../tests/unit/runtime/physics/PhysicsWorldConstraintMutationTests.cpp)
with the following commands.

```sh
cmake --build build/check --target HoroPhysicsTests
build/check/tests/HoroPhysicsTests '[physics][native][constraint][driven]'
```

The driver is a kinematic box translating along X at 1 m/s and rotating about Y
at 0.5 rad/s. A fixed joint holds a 1 kg dynamic box at the driver's local
(2, 0, 0) m anchor under default gravity. Each run takes 600 steps of 16,666,667 ns.

| World | Schedule | Acceptance |
| --- | --- | --- |
| 8860 | One uninterrupted joint | Anchor error stays below 5 mm. |
| 8861 | Cancel before tick 30, publish before 60, repeat | Same bound and under 1 mm deviation from 8860 at each tick. |

For both schedules the distance between corresponding unit X and Y directions
must stay below 0.005. The follower must finish past X = 9 m and Z = 1 m.
Each of the ten cancelled candidates and ten replaced handles must be stale.
The sole constraint slot must remain occupied until final teardown.

This fixture exercises a kinematic driver. Motor commands, break thresholds and
cross-platform bitwise reproducibility remain outside its coverage.
