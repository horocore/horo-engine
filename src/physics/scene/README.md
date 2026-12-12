# Physics scene integration

Turns authored scene bodies and controllers into a plan and prepares their runtime publication.
Start with [PhysicsSceneActivationPlan.cpp](activation/PhysicsSceneActivationPlan.cpp) for planning and
[PhysicsSceneActivationLifecycle.cpp](activation/PhysicsSceneActivationLifecycle.cpp) for lifecycle transitions.
Capture and restore of an existing scene live in [scene state](../scene_state/).

- [`activation/`](activation/) · Scene activation planning
- [`publication/`](publication/) · Scene physics publication

## Scene activation and Play qualification

Run the headless Catch2 suite from a configured single-configuration build. Use
`HORO_BUILD_PHYSICS_NATIVE=ON` for the canonical cases. A null-only build covers
the ownership and publication checks but cannot qualify native body bindings.

```sh
cmake --build build/check --target HoroPhysicsTests
build/check/tests/HoroPhysicsTests '[physics][scene][activation],[physics][play]'
```

[PhysicsSceneActivationTests.cpp](../../../tests/unit/runtime/physics/PhysicsSceneActivationTests.cpp)
uses [shared fixtures](../../../tests/unit/runtime/physics/PhysicsSceneActivationTestSupport.h).
Require zero failures and confirm that the selected backend ran the applicable rows.

| Fixture | Required outcome |
| --- | --- |
| Null, two scenes with runtime ID 1 | Swapping owners fails with `QuerySnapshotStale` even if all numeric evidence matches. |
| Null, move object 1 to X = 5 m | Both stale and refreshed views fail with `QuerySnapshotStale` after the structural commit. |
| Canonical, one-body limit | A two-body replacement fails with `CapacityExceeded` and the old body remains valid. |
| Canonical, two Play sessions, one tick of 16,666,667 ns | Only the advanced session reaches tick 1. Reload starts at tick 0. |
| Canonical, synchronous tick observer | Reload and stop fail with `InvalidState` during the tick. Reload succeeds after the tick. |

On stale publication the active world must survive, the pending candidate must
clear and a new preparation must succeed. After successful replacement the old
body handle must fail with `HandleWorldMismatch`. Play always starts a fresh
solver world. Solver state migration is outside this matrix.
