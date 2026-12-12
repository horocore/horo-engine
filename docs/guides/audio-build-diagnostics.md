# Audio asset and build diagnostics

AUD-009.9 exposes `DiagnoseAudioBuild` in `HoroAudioApi`. Call it on the
existing authoring or build owner for each sound definition. It reads a
single immutable target view. It never opens a file, activates a provider or
creates a Build Output session.

## Supply evidence

* Pass the owning sound UUID, authored definition and user-visible
  `SourceLocation`. Supply line and column when the source owner knows them.
* Pass the host's resolved source reference. Leave it unassigned on lookup
  failure. A UUID match alone cannot substitute for the reference kind, the
  contribution or the requested contract version. Supply the actual encoded
  tuple and decoded metadata for clips and streams.
* Use the target's admitted media registry, semantic channel layouts,
  mixer bus descriptors and enabled extension contribution IDs. The target
  layout list describes accepted source layouts after any explicit offline
  conversions. Include the per-clip resident PCM budget in bytes.

## Consume findings

An invalid owning UUID returns an identity error. Otherwise inspect every
finding in the returned report. An empty list means the supplied checks
passed. The report retains the sound UUID, stable Foundation diagnostic
code, property path, copied source location, suggested repair and the
original Audio error identity with its candidate recovery policy.

The host can forward `finding.diagnostic` through its existing diagnostic
adapter. Preserve the message and code. Use the existing navigation policy
to resolve the source and focus the property path. Session creation,
operation correlation, path authorization, retention and presentation stay
with the Build Output owner. Suggested repairs never mutate authored data.

The decoded estimate counts frames times semantic channel count times four
bytes per binary32 sample. It excludes encoded payloads, annotations,
allocator overhead and runtime decoder storage. A missing or invalid media
description has no estimate. The full decoded extent of a stream is useful
for comparison, while its actual runtime charge belongs to stream admission.
Only resident clip references trigger the per-clip residency check.

Run `HoroAudioApiTests "[build]"` to exercise missing and mismatched references,
bus and provider resolution, unsupported media and layouts, navigation,
wide byte arithmetic and exact quota boundaries.
