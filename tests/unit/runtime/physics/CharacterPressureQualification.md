# Character controller pressure qualification

Run the following from the build directory with testing enabled.

```sh
tests/HoroPhysicsTests '[character][pressure],[character][fast-path],[character][grounding][capacity],[character][command][capacity],[character][capability][capacity]'
```

The many-controller case uses the synchronous empty sweep provider and production
CharacterWorld. Each of 64 controllers submits one horizontal movement per tick.
The default gravity adds an airborne sweep. Two support probes bring the exact
aggregate cost to 256 queries and 128 movement iterations. Over 16 ticks, every
controller must publish each tick without an allocation during advancement.
Each extra queued command must be rejected and counted once. A second world
admits only 255 queries. No controller may publish a partial result on failure.

The one-second per-phase threshold catches stalls on shared test hosts. It does
not certify a real-time frame rate. The metrics validator also checks that a
single active controller cannot report work for the world's unused slots.

Companion cases check contact truncation against a wall and ground with one
retained contact, stable top-K contact and hit reduction, a 64-byte scratch
arena filled in two allocations and a refused extra byte, and command capacity
before and after revocation. These tests use headless providers and owned data.
They do not measure solver throughput, GPU work or device latency. Record the
build, platform and actual result with each validation run.
