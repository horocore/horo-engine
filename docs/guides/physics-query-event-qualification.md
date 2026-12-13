# Collision filtering, queries and tick events

PHY-004.11 exercises the [Physics query contract](../architecture/runtime/physics-architecture.md#queries)
without a display or device. Use a single-configuration C++20 build with
`BUILD_TESTING=ON` and `HORO_BUILD_PHYSICS_NATIVE=ON`. The commands below assume
the configured build directory is `build/check`.

```sh
cmake --build build/check --target HoroCollisionPolicyTests HoroPhysicsTests
build/check/tests/HoroCollisionPolicyTests '[collision-schema]'
build/check/tests/HoroPhysicsTests '[physics][query],[physics][events],[physics][query-event-capability],[physics][query-batch],[physics][ccd][filters]'
```

All selected cases must pass. Check that the three native cases selected by
`[query-batch][qualification]` run. A build with the solver omitted cannot
qualify the native rows. Test sources are under `tests/unit/runtime/physics/`.

| Fixture | Required observations |
| --- | --- |
| `PhysicsCollisionSchemaTests.cpp` | Reordering two layers and three pairs preserves the fingerprint. The cross-layer pair overlaps and the profile blocks its channel. Missing or duplicate entries fail with `DescriptorInvalid`. |
| `PhysicsContinuousCollisionTests.cpp` | Installed Ignore and Overlap rows permit motion through the thin wall. |
| `PhysicsQueryTests.cpp` | For world 700, the 20 m ray returns the nearer overlap then the block. A one-slot buffer sets `truncated`. In world 701 the profile and excluded body leave zero hits until triggers are included. A retired sweep source yields `HandleStale`. |
| `PhysicsEventProjectionTests.cpp` | Solid pairs begin, persist and end once. Sensors enter and exit without persistence. Check exact drop counts, fail-tick overflow and incident-body filtering before truncation. |
| `PhysicsQueryEventCapabilityTests.cpp`, world 60 | Revoke before polling. Cancellation and unload preserve `CapabilityRevoked`. Another capability can submit immediately in the same tick. If cancellation committed first, the error stays `QueryCancelled`. |
| World 61 | Two readers poll a completed and a pending batch while the owner unloads. The pending read may observe pending or `CapabilityStale` at the first barrier. After the second barrier both readers must see stale and retain the same committed hit. |
| World 62 | Two equal boxes at z = −5 m tie on distance. The first command excludes the first body. The second returns both in slot order. Reducing its bound to one fails the entire batch with `CapacityExceeded` and preserves the earlier completion. |

Worlds 60–62 use scene generation 7 and fixed tick 1 of 16,666,667 ns.
Failures capture the world and publication revision, plus the reader index for
the unload race. The owner alone executes queries and retires the world.
Workers only poll copied results. This procedure does not qualify off-thread
solver access or immutable broadphase snapshots.

## Cast travel boundaries

Run `build/check/tests/HoroPhysicsTests '[query-travel]'` with native Physics.
The descriptor case accepts 1 m and the hard local cube diagonal for rays,
resident sweeps and inline capsule sweeps. It rejects zero, the next float
above that diagonal, very large finite values, infinity and NaN.

World 8771 places a sphere of radius 0.5 m at Z = −5 m. A ray from the origin
along negative Z with travel `1e19` m must return `DescriptorInvalid`, leave
the caller's hit buffer untouched and consume no batch slot. Retrying at the
diagonal must hit the sphere at 4.5 m within 0.001 m on both paths in the
same tick, with one queued command allowed.

## Mixed query gate

Run the following case on each desktop build with native Physics enabled. Use
the same single-configuration build as above and record the platform, compiler,
build type and commit with the output.

```sh
build/check/tests/HoroPhysicsTests '[physics][native][query-batch][mixed-gate]'
```

`PhysicsQueryEventCapabilityTests.cpp` uses world 9260 and scene generation 7.
It runs 120 fixed ticks of 16,666,667 ns with two boxes of half extent 0.5 m
at Z = 5 m and Z = −5 m. The positive box supplies the sweep and overlap shape.
The ray and sweep start at the origin and travel 10 m along negative Z.
The overlap starts at the target center.

| Check | Pass condition |
| --- | --- |
| Immediate and queued results | Each command returns one hit on the current target body and shape at the exact tick and revision. |
| Distance | Ray, sweep and overlap give 4.5, 4 and 0 m within 0.01 m. The two paths agree exactly in the same run. |
| Queue budget | Three commands complete in one owner pump. A fourth fails with `CapacityExceeded` until the next tick. |
| Replacement before tick 61 | The previous revision fails with `QuerySnapshotStale`. The new body has a distinct handle. |
| Allocation | Each group of three synchronous submissions makes zero owner-thread C++ allocation requests. |

The allocation probe excludes queued result storage, other threads and direct
native allocation. For performance comparisons run five fresh processes on
the same machine. The `PHYSICS_MIXED_QUERY` line reports cumulative immediate
submission time for 360 commands and the slowest three-command interval, both
in nanoseconds. Compare median throughput (`360 × 10⁹ / immediate_ns` commands
per second) and the largest `max_triple_ns` across runs. Timing includes the
first invocation. The gate enforces correctness, work and allocation limits.
Wall-clock measurements require a platform-specific baseline.
