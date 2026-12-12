# Acoustic debug capture

AUD-014.6 captures a single control update in an owned numeric snapshot. The
capture has no callback entry point, scene extraction, provider hook, bake
reader, timer or queue. Keep snapshots in bounded control storage and choose
an explicit sampling interval. A consumer can retain a copy after the source
scene and its provider retire.

## Collect existing evidence

1. During ordinary topology publication use the two-argument
   `AudioRoomTopology::Update` to capture rooms and portals. Failed updates
   preserve the previous evidence. Reuse this copy until the next publication.
2. Keep the exact geometry stamp with the batch. Supply the report from a
   successful `AdvanceAudioAcousticPaths` for that publication. The report
   records the listener, tick, elapsed milliseconds, provider generations and
   actual quality ceilings. A zero path ceiling selects direct occlusion alone.
3. On the host, retain previously decoded region probes with their trusted
   bake identities and measurement times. Use the same monotonic time base as
   the path report. A current dependency can be pending or installed. A
   diagnostic probe does not establish that playback used it.
4. Pass optional measured worker CPU nanoseconds and resident bytes for the
   update. Omit unavailable measurements. Call `CaptureAudioAcousticDebug`
   on the serialized control owner. Consume the output only on success.

## Interpret the snapshot

Each snapshot fits within 16 KiB. It includes at most 32 rooms, 128 portals,
16 accepted sources with up to eight arrivals each, and 16 probe readings.
Visible prefixes follow report and probe order. Omission counts expose
truncation. Rejected scalar results are counted separately from accepted
direct values with a path fallback. The probe age in milliseconds equals
`elapsedMilliseconds - sampledMilliseconds`.

The snapshot records oldest scalar age, deadline age and accumulated misses,
budget drops, fallback count and the quality ceilings for this tick. Invalid
counts, stale topology or geometry, a mismatched provider, and incompatible
visible probe identities leave the prior snapshot untouched. Never relabel
that earlier snapshot with the new tick. No host code or resource pin is
retained by the snapshot.
