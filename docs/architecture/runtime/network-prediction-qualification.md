# Network prediction qualification

NET-005.10 exercises the boundaries implemented under [ADR-100](../../adr/100-prediction-capability-tiers-and-determinism-policy.md).
Run `HoroNetworkDebuggerTests "[prediction][qualification]"` in the headless build.
The fixture uses no wall clock, socket, renderer or gameplay simulation.

| Boundary | Scenario | Evidence |
| --- | --- | --- |
| [Input history](network-input-history.md) | Drop the tick 41 jump command. After the server commits neutral input, retry ticks 41–42 and return the tick 41 ACK on separate channels of the same simulated link. | Seed 137, latency three transport ticks and jitter ±1. Two copies of each packet arrive. The first batch admits only tick 42. The second admits nothing. The duplicate ACK is rejected. Two runs reproduce the tick, channel, sequence, length and exact bytes of all four deliveries. Reversing tick 42 movement changes both command payloads while preserving the schedule and both ACKs. |
| [Divergence](network-prediction-diagnostics.md) | Compare the jump edge captured by the client with the edge in the server decision. Fixture field 23 encodes false as byte 0 and true as byte 1. | The accepted receipt publishes one mismatch at tick 41 for sequence 1 with a one-unit error. The hashes cover only the command field. |
| Bounded memory and reconnect | Measure client setup and teardown at one tick, two ticks and the maximum window. Leave tick 42 pending and overflow while its ACK is in flight. | One frame array of `window * sizeof(GameplayInputFrame)` requested bytes plus one fixed control block. Record, resend and ACK processing allocate nothing. Shutdown frees the array while a copied receipt survives. The last receipt releases the control block. Overflow requires resync and invalidates the earlier ACK even with the original grant. Close cancels both ACK copies. A new stream rejects saved ACK bytes even when pending ticks match. |
| Presentation | An owner receives a completed pose repair. An observer holds the earlier pose until a second sample arrives. | Owner visual error drops from one Scene unit to zero in four ticks. The observer interpolates at tick 103 and presents the exact sample at 104. Pause invalidates the mapping epoch. Scene replacement retires the owner blend. |

The presentation case supplies poses directly at the host boundary. An ACK alone cannot supply a corrected pose.
The unbound ledger accepts the ACK for diagnostics. A request to authorize prediction with it returns `ReplicationAuthorityDenied`.
For a separate [same-build convergence check](network-input-history.md#local-convergence-check), run
`HoroNetworkPhysicsPredictionTests "[prediction][qualification]"`. Independent worlds use a local immutable checkpoint
and bounded replay after losing movement at tick 6. The test compares their canonical state hashes at tick 8.

The command mismatch identifies a lost input. It cannot certify determinism or demonstrate rejection of unsupported simulation dependencies.
