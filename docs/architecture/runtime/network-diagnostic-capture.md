# Local diagnostic capture (NET-010.5)

[NetworkDiagnosticCapture.h](../../../include/Horo/Network/NetworkDiagnosticCapture.h)
defines an optional offline metadata export from a published
[network debugger snapshot](networking-architecture.md#network-debugger-projection-and-capture).
The host owns the user interaction and the destination buffer. No automatic
export, file write, upload or bundle inclusion occurs.

## Consent and lifetime

1. Show the user which publication, provider and record limit will be exported.
   Keep the default consent disabled. Following explicit approval, copy the
   displayed source, provider, revision, last clear revision, monotonic
   publication time and pause state into `NetworkDiagnosticCaptureConsent`.
   Set a positive maximum publication age and a record limit from 1 to 256.
2. At the host export safe point, supply the latest immutable publication,
   the still-approved consent, the current time on the same monotonic clock
   and a separate output buffer. A queued command must use the approval
   from the original display. Reconstructing consent from a newer publication
   would bypass the user's choice. The encoder has no access to live state
   and cannot detect a caller replaying both an old snapshot and its approval.
3. Consume exactly the returned prefix on `Complete`. Discard the grant when
   consumed or withdrawn. The remaining buffer bytes belong to the caller
   and may contain unrelated data. Every rejection leaves the buffer intact.

A newer publication requires new approval, including after pause, resume,
clear or source replacement. Pause freezes collection and still permits
review of explicitly approved retained records. Clear starts an empty
history and resets its drop counter while preserving the source sequence.
A new source starts at sequence one. The lifetime limit applies to publication
age. Individual observations carry no timestamps, so this format provides
no per-event age guarantee.

## HNDC version 1

All integers are unsigned and big-endian. The maximum size is 4,372 bytes.
The encoder validates the entire retained history, then emits its oldest
approved prefix. It takes no locks, allocates no storage dynamically, performs
no I/O and never calls producers. Run it on the immutable copy outside the
simulation and I/O paths.

| Header offset | Bytes | Meaning |
| ---: | ---: | --- |
| 0 | 4 | ASCII `HNDC` |
| 4 | 1 | Version 1 |
| 5 | 1 | Provider 1 deterministic, 2 native, 3 other |
| 6 | 1 | Pause state 0 collecting, 1 paused |
| 7 | 1 | Reserved zero |
| 8 | 4 | Exported record count |
| 12 | 8 | Collector drops plus omitted records, saturating at the maximum 64-bit value |

Each 17-byte record contains an eight-byte observation sequence, a one-byte
kind and an eight-byte amount. The amount follows the original collector.

| Kind | Amount |
| ---: | --- |
| 1 | Connection event byte count |
| 2 | Published replication count |
| 3 | Accepted RPC count |
| 4 | Local prediction or comparison tick |
| 5 | Relevant object count |

The allowlist excludes all identifiers including connection handles, object
and source identities, all payload fields, addresses, credentials and text.
Counts describe the originating observation and can be cumulative. Summing
them does not establish wire throughput. Provider provenance alone does not
qualify a native backend. The tests in
[NetworkDiagnosticCaptureTests.cpp](../../../tests/unit/runtime/networking/NetworkDiagnosticCaptureTests.cpp)
exercise the owner-thread collector, byte layout, overflow, malformed
metadata and publication changes without opening a network connection.

## Offline review and manual rotation

Pass exactly one returned byte prefix to `DecodeNetworkDiagnosticCapture`.
A successful decode replaces the caller's `NetworkDiagnosticCaptureReview`
with the provider, pause flag, total dropped count and ordered metadata.
The reader works after debugger detachment. It has no debugger reference,
performs no I/O and allocates no dynamic storage. Structural validation
does not authenticate a producer or prove consent. Treat imported counts
as diagnostic observations only.

The decoder accepts only the version, codes and sizes specified above.
Sequences must be nonzero and consecutive within a segment. Empty
segments have zero drops. Truncation, trailing bytes, a second concatenated
segment or a malformed entry leaves the previous review intact. Check
for `Complete` before displaying a new result.

The collector retains the oldest 256 observations until explicitly
cleared. It counts subsequent observations as dropped. To rotate manually
at a host safe point, follow these steps.

1. Request `Pause` for the displayed revision, publish, and confirm the
   paused snapshot. Obtain consent for that publication and encode the
   approved prefix. Validate it offline before releasing the old segment.
2. Keep the existing history if export fails. Clearing is a separate
   user decision. **Clear also removes other debugger histories**, including
   replication, RPC and prediction evidence. Neither encoder nor decoder
   requests a clear.
3. After explicit approval, request `Clear` and `Resume` for the same
   current paused revision. Check both request results and the next
   publication before collecting another segment. Obtain fresh consent
   for each export.
4. Review segments independently. A clear resets the drop count but
   preserves the sequence, including observations dropped at capacity.
   Following 260 observations, a new segment can start at 261. No source
   identity is exported, so sequence numbers cannot establish that two
   segments came from the same session.
