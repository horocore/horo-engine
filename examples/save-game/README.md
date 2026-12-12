# Lantern bridge

This headless example stores a checkpoint's player record in memory. It exercises
the public runtime interfaces with a deterministic clock and fixed fixture IDs.
No user directory, platform account, renderer or editor is needed.

## Run

From a repository build configured with `HORO_BUILD_EXAMPLES=ON` and
`BUILD_TESTING=ON`, run the two commands below. Add `--config Release` to the
build command and `-C Release` to CTest on multi-configuration generators.

```sh
cmake --build build/skeleton --target HoroSaveGameSample
ctest --test-dir build/skeleton -R '^HoroSaveGameSample$' --output-on-failure
```

A successful run prints the following lines and returns zero.

```text
Lantern bridge (migration available)
Restored 3 hearts, shield 0
```

## Follow one save

1. `CaptureCheckpoint` snapshots three hearts at logical tick 42. The adapter
   owns a value copy. When the live player loses two hearts the detached record
   still holds three. Capture at an owner safe point and keep stable participant
   and record IDs across builds. The scene asset and editor document stay unchanged.
2. `Encode` writes an unsigned, single-record v1 archive. Its tiny schema defines
   the complete logical payload as a heart count. Products with multiple owners
   should use the canonical scene codec. The checkpoint itself remains in memory.
   Claim durable checkpoint status only after the actual slot commit succeeds.
3. `Run` advances the mock scheduler. It injects a failed overwrite and verifies
   the last committed bytes. The sample also rejects a damaged copy before
   replacing the player. A production host schedules I/O on workers, checks
   cancellation before commit and reconciles uncertain publication before retrying.
4. `Browse` creates a read-only slot list. A refreshed projection invalidates the
   old load command. UI code should reselect by slot ID and request fresh consent
   if the generation changes. Closing the list does not own or cancel a save.
5. `Diverged` compares two sibling publications and leaves both intact. Timestamps
   alone cannot prove which state descends from the other.
6. `Upgrade` verifies the old record and plans the participant's v1 to v2
   migration. The transform defaults shield to zero. Only the successful detached
   result replaces the live value. A real world with several participants uses
   staged restore and publishes them together.

## Porting the sample

| Host | Storage and recovery policy |
|---|---|
| Headless tests | Use the deterministic memory composition and inject failures. The null composition reports unsupported. |
| Desktop | Resolve a host-approved product namespace, issue fresh generation IDs and use the slot lifecycle for atomic publication. |
| Mobile or console | Honor platform storage capabilities and suspend deadlines. Forced termination can require recovery at next launch. |
| Optional cloud provider | Verify the current account and revision before sync. Stay local on unsupported or offline providers and preserve both branches on conflict. |

The fixture assumes trusted, locally generated input. Apply the product's signature,
scope and content admission policy before decoding external records. Never use
these sample IDs, mock durability assumptions or unsigned-input policy for real
player data.

See [runtime architecture](../../docs/architecture/runtime/save-game-and-persistence.md)
and [slot lifecycle](../../docs/guides/save-slot-lifecycle-migration.md).
