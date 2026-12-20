# Authority player roster

[NET-007.3](https://github.com/horocore/horo-engine/issues/1163) adds
`Horo/Network/NetworkPlayerRoster.h` to `HoroEngine::NetworkRuntime`. Hosts
opt in above the [canonical admission controller](networking-architecture.md).
No transport event, handshake or credential result allocates a player slot by
itself. The roster cannot create gameplay objects, choose object ownership or
authorize Scene writes.

## Host contract

Create one roster per game generation and admission controller on the host
owner thread. Pass a unique game `NetworkSessionGeneration`, a positive
capacity up to `MaximumProtectedAdmissions` and an `INetworkPlayerPolicy`.
Use the controller's trusted server-side `OnSessionActivated` arguments for
`Admit`. Forward the returned denial to the admission owner. Native close,
activity deadlines and authentication remain with the existing lifecycle.
Hosts with no account policy continue to deny admission.

The roster checks `AdmitGameplay` and supplies the policy only the verified
`NetworkPrincipalId`. Each eligible request, including a reconnect, needs
an explicit Allow. Exceptions and unknown decisions reject the request.
The synchronous callback runs on the owner thread. Nested mutations fail
closed, except that shutdown may cancel the operation. The roster checks
the peer again before publishing a ticket. It retains a weak peer reference
and an opaque principal reference. Account data, proofs and channel secrets
stay with their existing owners.

## Lifetime and reconnect

Use the same positive monotonic owner clock for all calls, including
`IsActive`. A successful join receives the lowest free one-based slot.
Its ticket includes the game generation and a non-wrapping revision.
Keep it in trusted host state. The reference alone conveys no authority
and must never serve as a wire credential. The game owner associates the
ticket with its authenticated reconnect flow.

A game can retain its roster across world travel. Replace world grants,
mappings and synchronization jobs independently. A ticket cannot resolve
a network object or validate a Scene generation. Changing the game or
replacing the admission controller requires shutting down the old roster
and choosing a fresh game generation.

When a peer terminates, the game owner calls `Disconnect` with its exact
ticket, even if the weak peer has expired. Zero grace releases the slot.
Positive grace reserves it until the exclusive deadline. The slot still
counts against capacity. `Expire` sweeps elapsed reservations and leaves
lost active peers for the host's explicit grace decision. `Release` drops
either kind immediately, including after failed initial synchronization.

| Condition | Admission outcome |
| --- | --- |
| Active duplicate or fresh join for an already reserved principal | Duplicate |
| All slots occupied or reserved | Full |
| Policy denies the principal | Banned or Rejected |
| Expired peer or matching reservation at its deadline | TimedOut |
| Swept or invalid ticket, wrong principal, replayed connection or stale clock | Stale |
| Off-thread, nested or shutdown admission | Unavailable |

A reconnect requires the same authenticated principal, a fresh connection
and a newer operation generation. Each success advances the slot revision
and retires the previous ticket. A per-transport-slot generation watermark
survives release. Independent handshakes may complete out of order. Roster
storage is allocated at startup. Admission and expiry scan at most the
configured slot count. Ticket lookup uses direct indexing. Shutdown clears
both live and reserved slots and releases the policy.

Run the `[network][roster]` cases for registration, duplicate and capacity
checks, timeout publication, reconnect, shutdown and callback lifetime.
The tests use real peer lifecycles with injected local decisions. No account
service or transport provider is required.
