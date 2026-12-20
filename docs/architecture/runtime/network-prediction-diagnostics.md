# Prediction divergence evidence

[NET-005.8](https://github.com/horocore/horo-engine/issues/1149) adds a
redacted comparison history to the
[network debugger](networking-architecture.md#network-debugger-projection-and-capture).
The producer uses the existing
[fixed-tick input receipt](network-input-history.md) and
[ADR-100](../../adr/100-prediction-capability-tiers-and-determinism-policy.md)
comparison boundary.

## Producer contract

On the owner thread, bind `NetworkPredictionDiagnostics` after the debugger
begins a source and the client receives an autonomous input grant. Rebind
after a new debugger activation, gameplay admission, ownership revision,
object occurrence or input stream. The debugger must outlive the adapter.

The state owner may supply one observation per compared field after accepting
a cumulative receipt. It passes the exact current grant, previous acknowledged
sequence, accepted receipt, and already computed canonical SHA-256 digests
of the predicted and authoritative field at that same tick. The declared
schema/version and field ID identify the comparison. The owner supplies the
absolute correction magnitude in millionths of that field's declared unit.
The observation cannot expose raw values or retain input, component, checkpoint
or restore storage. The producer must enforce its descriptor's observation
budget before calling the adapter.

The adapter checks the grant, tick, sequence interval and gap marker.
Each receipt retires sequences from the previous acknowledged sequence plus
one through the current sequence, inclusive. Even direct debugger observations
must fit `MaximumNetworkInputWindow` newly retired commands. The sequence
number may grow beyond that limit, and the most recent neutral tick may
precede the newly retired interval.
The input ledger enforces any smaller negotiated bound.
Only exact hash inequality admits divergence. Zero digests denote missing
evidence. The magnitude cannot mask a mismatch. A dropped command may require
correction with identical hashes, and a mismatch can occur without input loss.
Neither observation nor its return value may drive a simulation or replay
decision. A host without canonical comparison hooks leaves this history empty.

## Retention and compatibility

The debugger publishes the latest 32 mismatches in observation order. Records
carry the replication session, exact object, ownership revision, input stream,
inclusive acknowledged sequence range, last neutral tick and field comparison.
Within this history, the first mismatch wins for each combination of session,
object identity (epoch, slot and generation), ownership revision, schema
and version, input stream, tick, field and category. A repeated observation
returns false even when the submitted hashes, correction or receipt details
disagree. It cannot evict evidence, consume a capture entry or advance the
capture sequence.
Additional fields or categories for the same retained receipt must agree on both
sequence endpoints and the latest neutral tick. Contradictions consume no entry.
For one retained stream the difference between tick and cumulative sequence
stays constant. Intervals at different ticks cannot overlap. A reported loss
persists until a later decision replaces it with a newer loss. The checks use
simulation order, so late observations and unreported matching ticks are valid.
Eviction, clear or source replacement removes the corresponding duplicate
check. The debugger retains no separate index of past simulation ticks.

The first accepted mismatch since Begin or Clear is also stored in
`firstDivergence`. The panel keeps it at ordinal one after eviction from the
rolling window. Independent streams may use different tick origins, so the
first observation wins. This redacted value survives pause and detach.
After eviction from the rolling window the same evidence may appear again.
Comparisons must still agree with the visible first record on its recipient,
tick origin, retired interval and cumulative loss. Repeating the same field
and category at that tick with different hashes or magnitude is rejected.
Clear removes both the pinned record and the rolling window.

The general capture retains prediction tick markers under its existing pause
and prefix-overflow policy. Live divergence history continues during capture
pause. A clear command resets records and eviction counts at publication.
Old immutable snapshots own their values after detach or replacement.

Rebuild consumers of the expanded `NetworkDebuggerSnapshot` value.
`HoroEngine::NetworkApi` owns the snapshot. Only opt-in producers include
`Horo/Network/NetworkPredictionDiagnostics.h` from
`HoroEngine::NetworkInputHistory`. No dependency from NetworkApi to Input or
any concrete gameplay provider is required.
