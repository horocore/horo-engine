# Replication scale qualification (NET-006.9, #1160)

[ReplicationScaleTests.cpp](../../../tests/unit/runtime/networking/ReplicationScaleTests.cpp)
exercises the baseline spatial provider, recipient policy, dormancy ledgers,
per-peer scheduler, world budget and simulated transport together. Each
workload replays in reverse peer order. The test compares every tick's integer
measurements and each peer's ordered object slots selected before transport.
Process timings do not influence simulation or gate success.

## Reproduction

Use a Release configuration with testing enabled, the Development network
product profile, editor GUI disabled and all render backends disabled.

```sh
cmake -S . -B build/net -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON \
  -DHORO_NETWORK_PRODUCT_PROFILE=Development -DHORO_BUILD_EDITOR_GUI=OFF \
  -DHORO_BUILD_RENDER_OPENGL=OFF -DHORO_BUILD_RENDER_METAL=OFF -DHORO_BUILD_RENDER_VULKAN=OFF
cmake --build build/net --target HoroNetworkRuntimeTests
ctest --test-dir build/net -V -R '^HoroNetworkRuntimeTests::Replication scale'
```

The sample below used Debian 13 x86-64 on a shared AMD EPYC 9V74 virtual
machine, GCC 14.2.0, C++20, `-O3 -DNDEBUG` and Catch2 3.15.0. The qualification
translation unit and the scheduler, world budget and dormancy sources were
linked directly against the Release libraries for the focused run. The registered test runs the same fixture.

## Workload and bounds

- Each run has 128 ticks at 20 Hz. A single owner thread rebuilds a shared
  index of 4,096 stationary points each tick. Each of 16 peers has two
  disjoint rows of 128 points one metre apart. The rows start near
  ±4,000,000,000,000,000 mm. Viewers move 500 mm per tick and teleport to
  the opposite row on tick 65. Inclusive entry and exit radii are 12 and 13 m.
- Each peer has a 256-visit spatial reservation, 48 candidate slots and 48
  route slots. An off-screen owner stays relevant and a second off-screen
  object follows a group subscription toggled every 16 ticks. Leaving routes
  release their dormancy ledgers. Every fourth lane slot changes each 16 ticks,
  the others every tick. Even and odd slots exercise near and distant cadence
  with intervals of one and three ticks. Five quiet ticks permit sleep.
- Each eligible record costs one message, 96 payload bytes, one field and one
  modeled microsecond. A peer can schedule at most eight records per tick.
  The first two profiles replenish 15,360 and 3,840 bytes per second respectively.
  They retain the direct per-peer scheduling path and a world ceiling of 128
  modeled microseconds.
  The initial credit and bucket ceiling both equal one second of traffic.
  The scheduler reports any continuously eligible miss at 32 ticks.
- The third profile uses 15,360 B/s and a competing world reservation. Before
  gathering each tick, all 16 peers request eight scheduling units apiece.
  Each peer also reserves 256 interest units, 48 capture units and 48 object
  slots. Those three ceilings cover the workload in full. Only scheduling is
  oversubscribed, with 67 modeled microseconds available for 128 requested.
  `ReplicationWorldBudget::Reserve` issues four or five to each peer. Each
  peer has at least eight eligible records and must consume exactly its grant
  through `ScheduleReserved`. Across each 16-tick block every peer must schedule
  67 records before loss. This checks rotation of the three extra units each
  tick independently of the aggregate fairness score. Replay reverses demand
  submission and dispatch order.
- Each peer has an independent in-memory `DeterministicTransport` in
  `Simulated` mode with seed 1160 plus the zero-based peer index. It uses
  one channel, one tick of latency, 2% complete-message loss, no jitter,
  duplication, reordering or extra shaping, and eight single-fragment slots.
  A simulated loss consumes scheduled bytes and leaves the object eligible
  for retry. The fixture commits a send only after queue admission and checks
  the next drain, stale scheduling generation, final disconnect and shutdown.

## Observations

Each cell gives the nearest-rank p50 / p95 / p99 across 128 whole-world ticks
in forward peer order. The second CPU row reports an independent repeat.

| Metric per tick | 15,360 B/s per peer | 3,840 B/s per peer | 15,360 B/s with world contention |
| --- | ---: | ---: | ---: |
| Process CPU, µs | 644 / 845 / 978 | 596 / 653 / 684 | 659 / 699 / 712 |
| Repeat process CPU, µs | 654 / 836 / 1,417 | 679 / 925 / 3,548 | 676 / 816 / 2,691 |
| Occupied dormancy ledger bytes | 93,312 / 96,768 / 96,768 | 93,312 / 96,768 / 96,768 | 93,312 / 96,768 / 96,768 |
| Charged spatial visits | 1,152 / 1,200 / 1,200 | 1,152 / 1,200 / 1,200 | 1,152 / 1,200 / 1,200 |
| Modeled scheduling work, µs | 128 / 128 / 128 | 32 / 64 / 128 | 67 / 67 / 67 |
| Scheduled payload bytes | 12,288 / 12,288 / 12,288 | 3,072 / 6,144 / 12,288 | 6,432 / 6,432 / 6,432 |
| Simulated losses, messages | 3 / 6 / 6 | 0 / 3 / 5 | 1 / 3 / 4 |
| Deferred records | 80 / 184 / 288 | 328 / 367 / 384 | 194 / 299 / 349 |
| Oldest eligible record, ticks | 2 / 3 / 3 | 13 / 16 / 17 | 4 / 6 / 6 |
| Jain fairness, parts per million | 997,510 / 999,070 / 1,000,000 | 1,000,000 / 1,000,000 / 1,000,000 | 986,413 / 993,613 / 993,613 |

The direct runs scheduled 1,572,864 and 451,584 bytes with 351 and 98 simulated
losses. Both used all available credit within their message ceilings. The
contended run scheduled 823,296 bytes with 177 losses, consuming all 67
scheduling units each tick. Each peer scheduled 536 records over eight
rotations. Maximum eligibility ages were 4, 17 and 7 ticks respectively.
Age starts at continuous eligibility and includes the current queue decision,
excluding dormant time and network transit. Jain's index uses each peer's
accepted message count after loss, with equal weighting. The minimum tick
scores were 990,117, 955,681 and 968,750 parts per million. All integer results
repeated exactly.

## Interpretation and limits

Process CPU uses `std::clock` on Linux and includes index construction,
fixture bookkeeping, all peers, transport drain and submission. It excludes
initial setup, final shutdown and reporting. The varying tails preclude a
real-time guarantee. Scheduling work units are synthetic cost inputs.

The major fixed fixture storage occupied 1,202,816 bytes by summing the
16 peer objects, 4,096 spatial points and one shared scratch structure.
With NET-006.6 decision scope validation the same fixture occupies
1,204,736 bytes on this platform (48 decisions × 40 additional bytes).
The later weighted scheduler and settings checks bring the same fixture
to 1,205,504 bytes. The separate cohort structure occupies 2,952 bytes for
the demand and share arrays and the world budget handle. This excludes the
budget's internal heap storage and the optional wrapper's padding.
Occupied ledger bytes count live ledgers times `sizeof(ReplicationDormancy)`
within that storage. These measures exclude transport heap storage,
allocator overhead, framework state, telemetry arrays and process RSS.

This workload supports only the stated disjoint lanes, synthetic payloads,
single-thread execution and deterministic transport. It does not qualify
crowded overlapping views, streamed cell destruction, Scene capture, wire
encoding, native network backends, other machines or higher object or peer
counts. See [ADR-101](../../adr/101-interest-priority-and-network-budget-model.md)
for the scheduling contract.
