# Streaming-aware replication interest

[NET-006.8](https://github.com/horocore/horo-engine/issues/1159) connects
[replication routing](multiplayer-replication-architecture.md#interest-management)
to the existing [cell readiness contract](world-streaming-architecture.md#multiplayer-authority-and-editor-isolation).
Hosts with streamed gameplay link `HoroEngine::NetworkStreamingInterest` and
include `Horo/Network/StreamingInterest.h`. Hosts without streaming continue
using the baseline providers and permission policy. Neither NetworkRuntime
nor WorldStreaming acquires a dependency on the other.

## Filtering a recipient cut

At NetworkFlush the host pins the current mapping and supplies the complete
permission-checked route set. For each route it supplies the committed
authority location and the current expected peer command sequence. The host
binds the admitted streaming peer session to the exact recipient and supplies
only authenticated, immutable readiness evidence. The view and its backing
storage must stay alive and unchanged through the call.

When constructing the location projection, capture
`ReplicationWorldCaptureRead::MappingRevision()` in the trailing
`StreamingInterestView::mappingRevision` field. Existing hosts must rebuild and
supply this revision. An omitted or zero value fails closed. If the mapping
changes, discard the view and rebuild the routing evidence, even if the tick
and all visible object IDs remain unchanged. Reacquiring a pin alone cannot
validate earlier locations. The host must also discard projections on a cell
handoff without a mapping change or on a readiness snapshot mutation.

`FilterStreamingInterest` can only remove ordinary routes. A global object
has an explicit row with no source cell or command. A cell-bound object needs
the exact stable partition and cell, current RequireActive sequence, and
an Active proof from the peer's Ready projection. Peer-local epochs and
generations are never compared to authority counters. Missing, released,
pending, unavailable, failed or superseded cells contribute no dependent
gameplay route. Loading alone grants no gameplay authority. Revocation,
malformed cuts, changed mappings, cancellation and saturation reject the
entire filter result.

All Ready proofs in one snapshot must identify the same peer mount epoch.
Each proof identifies its own cell and partition. Only a loaded or active
cell can satisfy RequireLoaded and only an active cell satisfies RequireActive.
A non-Ready record carries no local proof. The host still authenticates the
current mount, since an internally consistent old snapshot cannot prove freshness.

The filter validates the bounded peer snapshot in canonical cell order once,
then performs indexed object and cell lookups for the bounded route set.
Its caller supplies independent scratch storage. The stable subsequence keeps
the original reasons, ownership and schema. The scheduler retains its own
aging, work and byte budgets. Despawn and permission revocation continue on
the reserved lifecycle path regardless of current visibility.

## Retiring an authority cell

At CommitDeferredLifecycleChanges the host pins the post-handoff inventory
of every mapped occurrence and the exact local source fence. A moved or
promoted object remains mapped at its new location. For the non-empty set of
mapped Scene members actually being destroyed, the host calls
`PrepareStreamingRetirement` from the aggregate Scene publication. A mismatch
in source fence, entity generation, object generation, inventory completeness
or mapping revision aborts preparation. The host cancels the work token if
ownership or the source lifetime changes before validation.

The existing replication world prepares the detached mapping delta and
rechecks cancellation and mapping revision at publication. Dropping the
candidate preserves the live Scene and both mapping indexes. After successful
retirement, the mapping owner retains the generation tombstone. Re-entry
requires a new occurrence and fresh active readiness. Loss of peer interest
alone never destroys an authority object.

The headless tests exercise the production Scene group transaction with a
test host, including cancelled destruction. A mounted-world product host must
supply the same inventory, command binding and cancellation contract.
