# Authoritative game session

[NET-007.6](https://github.com/horocore/horo-engine/issues/1166) provides
`NetworkGameSession` in `HoroEngine::NetworkRuntime`. A listen or dedicated
host opts in after installing its own [player policy](network-player-roster.md).
The reference executable continues to decline unprovisioned connections.

1. At committed scene activation, call `Start` with a fresh, never reused game
   generation and a current authority lease. Numeric scene and epoch equality
   alone cannot substitute a different world. The owner retains cancellation
   evidence and the descriptor, leaving object mappings free to retire.
2. On server peer activation, use the admission controller's exact peer and
   operation generation in `Join`. Keep the returned binding locally. Route
   incoming work through the authenticated peer, never a packet-supplied ticket.
3. At initial publication call `StageInitial` with the lease and stream stamp
   used for capture. Call `ConfirmInitial` only after validating the exact
   stream receipt on that route. A mapping change requires a newer capture.
   Retries do not extend the initial deadline.
4. Use one positive monotonic admission clock. Call `Advance` on each network
   tick, including idle ticks. Before dispatch and again before committing
   delayed work, acquire a fresh lease and call `AdmitPlay`. Keep the returned
   cancellation token with the job. Continue enforcing object occurrence,
   ownership and per-RPC checks separately.
5. On peer loss call `Disconnect`. Confirmed players may reconnect strictly
   before the grace deadline under the same verified principal, on a fresh
   route and operation. This replaces the slot revision, cancels previous work
   and requires a new initial receipt. Unconfirmed slots release immediately.
6. On committed non-seamless travel the old world's cancellation reaches jobs
   immediately. Advance the old session to release remaining slots and start
   a fresh game on the new world. A staged candidate leaves play intact.
   During host shutdown call `Stop` before releasing peer and world owners.

All lifecycle operations and final ownership release belong to the host thread.
The policy may stop the game during admission. Nested joins are declined.
The first terminal cause is retained. The owner creates no threads or sockets.

`NetworkGameSessionTests.cpp` uses activated peers, real replication mappings
and deterministic ticks to cover admission, receipt identity, replacement,
timeout, cancellation, travel, callback shutdown and final release.
