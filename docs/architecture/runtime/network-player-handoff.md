# Player state during overlapping activation

[NET-011.2](https://github.com/horocore/horo-engine/issues/1168) adds an optional
`NetworkPlayerHandoff` to `HoroEngine::NetworkRuntime`. It copies a declared
subset of one player's state between two already committed server worlds.
Ordinary [game sessions](network-game-session.md) retain their existing
non-seamless travel behavior. They allocate no handoff storage and perform no
handoff checks.

## Host contract

1. Before starting a candidate, set a finite overlap deadline on the shared
   admission clock and cap the number of players and candidate assets. The
   host owns asset preparation, scene activation, and teardown. Keep the
   outgoing authority live until the host decides whether to switch.
2. Start the new game with a fresh game generation, scene, world session and
   authority epoch. Admit the same authenticated peer independently and
   confirm its initial receipt in each game. Keep incoming gameplay gated
   during the transition. A reconnect or matching connection numbers from a
   different peer cannot substitute for continuous admission.
3. At a consistent cut, pause changes to the outgoing fields. Construct one
   handoff per participating player on the games' owner thread. Call
   `Prepare` with both current leases, exact player bindings, the transition
   cancellation token and the original exclusive deadline. The source host
   supplies the schema ID, version and one to sixteen fields in ascending
   unique ID order. Each field is a Boolean or a signed or unsigned 64-bit
   integer. The host must exclude secrets and encoded handles. The handoff
   copies these values and declarations into fixed storage, retaining only
   player admission evidence and mapping revisions for validation.
4. During `CommitDeferredLifecycleChanges`, use fresh leases and the target's
   independently declared schema in `Take`. Both admissions must still be
   confirmed and match their original cancellation owners, tickets and
   mapping revisions. An owner attempt consumes pending work even on
   failure. The exact-sized output remains untouched on rejection. Validate
   detached output against game rules before applying it. For a group switch,
   collect and validate all required outputs before publishing any changes.
5. On success, commit the incoming player state, retire the outgoing game
   and publish the new authoritative state. On cancellation, timeout,
   disconnect, drain or validation failure, discard outputs, call `Cancel`
   on pending work and tear down the candidate. Resume the outgoing game
   only if it is still live. The host must enforce teardown even if no
   further handoff call occurs. Stop both games on shutdown.

The capability retains no world lease or game owner and does no asset work.
It cannot resurrect a retired world. Object identities, ownership grants,
RPC queues and prediction histories never cross this boundary. Recreate
objects and validate ownership through the destination's normal lifecycle.
Hosts that cannot keep two independent authorities live use ordinary travel.
