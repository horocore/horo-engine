# Local multiplayer qualification

[NET-010.10](https://github.com/horocore/horo-engine/issues/1205) provides an
offline prerequisite for a release profile. Run it against a trusted, freshly
built headless tree with tests and native physics enabled. Use a single
configuration with the default Catch2 test discovery commands. From the
repository root, with CMake, CTest and Python 3.10 or later on PATH, run

```sh
cmake --build build/net --target HoroNetworkModeHostIntegrationTests \
    HoroNetworkRuntimeTests HoroReplicationInboundApplyTests HoroNetworkApiTests \
    HoroNetworkTransportNullTests HoroNetworkPhysicsPredictionTests HoroNetworkSchemaReleaseTests
python3 scripts/qualify_network_release.py --build build/net \
    --max-cpu-p99-us 50000 --max-ledger-p99-bytes 131072 >network-local.json
```

A profile must choose its own p99 CPU allowance. The example uses an entire
20 Hz tick, the maximum accepted limit. The optional second limit allows
128 KiB for the p99 active replication ledger across all peers in each
workload. An omitted limit appears as `null` in the report. Choose a value
appropriate for the target ABI. Require exit status zero before
continuing promotion. A missing, skipped, renamed or failing case, a changed
test executable, incomplete workload or exceeded budget fails the command.
Keep the JSON with the build revision. Failures before measurement return a
fixed reason. Raw test output and paths stay local.

The selected tests exercise two product hosts with local trust fixtures,
initial synchronization, authenticated gameplay, loss recovery, shutdown
races, bounded queues, malformed traffic and disabled diagnostics. The
deterministic replication fixture measures four combinations of packet
limits, eligible work and peer overlap for 16 peers and 4096 objects.
Each row reports 128 ticks, one tick of simulated latency and a loss setting
of 200 per 10000. Compare timings on the same host class and build profile.
The CPU samples cover the replication fixture only. Ledger bytes count the
resident dormancy records. They exclude allocator overhead and other process
memory. The gate also rejects eligibility ages above the configured 32 ticks
and p99 scheduled payload beyond the per-tick work allowance of one 96-byte
record per unit. The shutdown checks include a generation-bound server drain.

The report identifies the tested binaries by SHA-256. It cannot certify a
packaged executable, a live identity provider or another platform. Keep
artifact identity, signing, native backend and deployment checks in the
owning release profile. This command never publishes or promotes an artifact.
