# Optional server historical queries

NET-011.1 adds an opt-in state adapter for server game rules that need an
earlier committed value. The host chooses one scalar field of the authenticated
player's own authoritative object. A request can propose a tick. The server
decides whether that player, action and tick are eligible under game rules.
Keep this capability inside the server. Never expose a raw field selector,
grant or read result as a generic RPC.

## Fixed-tick integration

1. Bind the authority [input ledger](network-input-history.md) to the current
   role via `NetworkInputHistory::CreateBound`. At setup, call
   `ServerHistoricalQuery::Create` with that ledger, its host-issued grant,
   an approved field and a window from two ticks through the negotiated input
   window. Skip creation for games that do not use this feature.
2. On the owner thread, consume the input for the next server tick. Commit
   simulation through the ordinary fixed-tick pipeline. Use
   `ReplicationStateCapture` with `ExactCommit` so equal values get the
   current tick too. Call `Retain` with the same ledger, fresh grant and
   capture coordinator. A missing command still produces a committed neutral
   decision and its state can be recorded.
3. Before the next decision, call `Read` for the requested tick. Only a
   non-missing command on the current tick authorizes a read. For window W
   and latest retained decision T, the earliest eligible tick is T − W + 1
   or the first granted tick, whichever is later. T itself is excluded.
   Missing samples, expired ticks, future ticks and late packets cannot
   supply a substitute result. On failure, skip compensation.
4. Destroy the query before a correction, restore, reconnect, role change or
   source replacement. Start a fresh history after the authoritative commit.
   The host owns correction boundaries. An in-place correction without a
   lifecycle change cannot be inferred from scalar values. A revoked ledger,
   committed role change, mapping replacement or capture shutdown invalidates
   access even when old samples remain in memory.

## Storage and adapter limits

Each opted-in field owns one ring of W tick tags and detached scalar variants.
The host budgets the number of fields and players. Each retention overwrites
one slot. Reads use an exact tag and a direct index. Weak ledger and capture
references reserve no capture slots. A disabled game allocates no query ring.

Only canonical boolean, signed or unsigned 64-bit integer and double values
are supported. The adapter returns a copy and calls no live mutation, restore,
collision or physics API. Strings, buffers, arbitrary target objects and
historical collision tests are outside this adapter. Restore remains the
responsibility of the existing simulation owner.

`ServerHistoricalQueryTests.cpp` uses real encoded player input, bound roles
and committed captures to exercise delayed delivery, loss, expiration,
correction resets, source substitution and lifecycle revocation.
