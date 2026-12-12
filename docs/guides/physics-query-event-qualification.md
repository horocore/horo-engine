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
