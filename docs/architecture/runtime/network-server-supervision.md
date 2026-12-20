# Local server supervision

[NET-007.10](https://github.com/horocore/horo-engine/issues/1170) exposes
`NetworkProductHost::ServerHealth(scene)` at owner-thread safe points.
The host can copy this fixed-size report to a local supervisor. Off-thread
queries return no report. No platform SDK, port or control endpoint is needed.

## Reading the report

- `alive` follows the product runtime from creation through stopping. The
  embedding supervisor owns process liveness after the host stops.
- `ready` requires a running instance, a ready event for the exact listener
  generation, the configured server admission controller and an authoritative
  role published for the requested scene. The report carries that role's
  host generation, scene, world session and authority epoch. A queued or
  staged travel withdraws readiness until a stable world is published.
- `accepting` also requires space in the controller's shared connection
  slots. `peers` counts incoming sessions, including pending handshakes.
  Application-specific roster capacity and player policy still govern joins.
- `draining` excludes new admissions. A shutdown signal withdraws acceptance
  immediately. A terminal listener error latches `unhealthy`, even if a
  late ready event arrives. Observe the terminal report before destroying
  the host to retain startup and frame failures.

## Owner-driven shutdown

Pass the current ready report's exact authority and an absolute session clock
tick to `BeginServerDrain`. A stale generation, elapsed deadline or overlapping
travel is rejected. Stop game-level joins at the same safe point using
[`NetworkGameSession::BeginDrain`](network-game-session.md) if that optional
owner is installed. New inbound connections are closed without admission
and pending handshakes cannot publish. Established peers can finish.
The listener stays owned by the transport through its normal teardown.

Continue driving `RunFrame`. Before each drain frame, the owner checks the
remaining incoming sessions and samples the same monotonic admission clock.
Once the last session has left, or at the deadline, it shuts down through
the canonical runtime and returns `SessionShuttingDown`. A clock failure
also terminates the drain and marks it unhealthy. The terminal report
retains the deadline and number of remaining sessions at forced termination.
Complete the usual worker settlement and `PollShutdown` before releasing
the host. A stalled host cannot drive these checks. A separate supervisor
still owns any operating-system process deadline.
