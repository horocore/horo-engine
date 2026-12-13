# World Streaming Cell Asset Request Migration

Cell loading now admits the candidate package and its hard-dependency packages as one
bounded `StreamingCellAssetRequest`. Construct the request from the same immutable
manifest, registry snapshot, and `StreamingCellOperationHandle` used for candidate
preparation. The returned move-only controller owns a cancellation root; dropping it or
calling `RequestCancel()` requests cancellation for every accepted provider child.

Poll `State()` without blocking. For immediate publication on the streaming authority,
call `TakeCurrentResult(currentRequestId, currentOperation, registry.Snapshot())`
with the current owner state. Keep it stable through publication. A successful read
requires the same request, a load still in preparation under the same world and cell
fence, and the same registry publication. Separate registries can reuse revision
numbers. A superseded success drains once and returns `CellAssetRequestStale`.
Pending reads and invalid arguments leave the request available for a later poll.

Use `TakeResult()` only to drain or inspect submission-time facts. It has no current
authority to check. Both methods preserve child errors, cancellation, canonical byte
order and the submission revision. Revalidate at commit if publication is deferred.

Hosts must configure a positive `maximumRequests`. Missing registry entries, unresolved
manifest cells, changed canonical dependency slices, stale generations, closed lifecycle,
and over-capacity dependency trees return typed errors; no provider fallback or ambient
registry lookup is performed.
