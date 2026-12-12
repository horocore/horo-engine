# Physics resource pressure (PHY-009.7)

Run in a native headless build. The optional tick count accepts decimal integers from
2 through 1,000,000. The default is 256. A longer run changes the duration only.

```sh
cmake -S . -B build/check -DBUILD_TESTING=ON -DHORO_BUILD_PHYSICS_NATIVE=ON
cmake --build build/check --target HoroPhysicsTests HoroPhysicsCollisionTests HoroPhysicsNativeBoundaryTests
build/check/tests/HoroPhysicsTests '[physics][pressure],[physics][jobs],[physics][events][projection]'
build/check/tests/HoroPhysicsCollisionTests '[physics][budget]'
HORO_PHYSICS_SOAK_TICKS=36000 build/check/tests/HoroPhysicsTests '[physics][pressure][tick]'
build/check/tests/HoroPhysicsNativeBoundaryTests '[physics][native][lifecycle]'
```

| Fixture | Capacity and expected outcome |
| --- | --- |
| World 924, no gravity | Fill all 64 body and eight fixed joint slots. One additional admission of each kind must return `CapacityExceeded`. Reset clears the statistics and the replacement world rejects the retained handle. |
| Rolling command queue | 34 total slots with 16 per tick. Queue two consecutive full frames in reverse sequence within each frame. Reject the seventeenth ordinary command and return the seventeenth destruction to its caller for retry. Each tick publishes exactly 16 commands. Maximum pending depth is 32 and final depth is zero. |
| Query batches | Across eight ticks, reject 129 commands, admit 128, alternate cancellation and completion, and reject one further query until the next publication. |
| Contact projection | Sixteen ticks alternate disjoint sets of 128 pairs. Reject one additional callback each tick. With 128 output slots, count one drop on tick one and 129 thereafter. The retained prefix alternates between begin and end events. |
| Native contacts | Four spaced dynamic spheres touch one static floor. With four pair slots and sixteen solver constraints, a fifth sphere drops one event and leaves the fifth body readable. With 32 pair slots and four constraints, the fifth contact fails the step with `CapacityExceeded` and no new publication. Each profile repeats the four-contact step after reset under a fresh world identity. |
| Recovery | Eight C++ allocation failures during canonical world setup must return `CapacityExceeded` and leave zero tracked live bytes and resource counts. After each failure the same runtime must create, step and release a replacement world. Eight injected C++ allocation failures at world preparation must each allow a fresh world to step and unload. The jobs and native lifecycle suites separately check joined failures and resource counters during partial initialization. |

The `PHYSICS_PRESSURE` line reports cumulative command rejections, the slowest
measured fixed tick and teardown in nanoseconds, and peak tracked C++ bytes per
tick. The live allocation probe encloses only `AdvanceFixedTick`. Incomplete
measurements and any remaining tracked bytes at the end of a tick fail the test.
C allocations, native allocator internals and process RSS are outside this metric.
Times are observations on the current host. The world settings define no portable
latency threshold.

The projection fixture exercises callback and output capacity independently of
native broadphase saturation. The settings suite checks the 256 MiB scratch ceiling
and rejects larger budgets. Actual native scratch exhaustion terminates the process
under CanonicalV1 and must be qualified in a separate process. The four-pair test exercises the Horo projection bound. It does not establish
exhaustion of the solver’s internal pair cache or a process-wide memory bound.
