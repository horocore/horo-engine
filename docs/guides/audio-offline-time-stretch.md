# Pitch-preserving offline time stretch

AUD-004.14 provides `OfflineTimeStretch` in `HoroAudioDsp`. Prepare an exact
input and output length for a complete mono or stereo clip. Both clips share
a single sample rate from 8 to 384 kHz. A longer destination plays more
slowly at unchanged pitch. A shorter one plays faster. Keep the live voice
and resampler playback-speed controls at unity. No runtime mixer insert or
streaming speed change is enabled by offline preparation.

## Signal and storage contract

Use disjoint 64-byte aligned planar binary32 spans with exact lengths. Omit
the right span for mono. Nonfinite input, mismatched rates, aliases and
incorrect sizes fail before writing. Success consumes and produces exactly
the declared frame counts. Unity copies even a single frame exactly. Each
clip is limited to 2^24 frames. Non-unity durations must be between half and
twice the original, with both lengths at least four rounded 10 ms hops.

The worker uses waveform similarity overlap-add. It searches half a hop
either side of the nominal source position and minimizes the summed squared
difference against the preceding output overlap across both channels.
The shared position preserves stereo phase relationships. The first and last
windows align with the clip endpoints. Complementary linear fades retain
constant signals and finite headroom. Transients may repeat or smear, and
very low pitches with periods longer than the search range may lose
coherence. Qualify the intended material before choosing this provider.

## Admission and completion

Reserve both caller-owned PCM buffers and the immutable prepared object.
The previous output overlap supplies the reference, so no additional sample
scratch or persistent history is allocated. The complete input must already
be available. There is no leading output delay, extra drain call or tail.
A cancelled operation publishes zero frames. Preflight cancellation leaves
the destination unchanged. Cancellation during synthesis clears the output.

The work ceiling counts scalar sample reads and writes. It charges an input
scan and possible destination clear, then either a unity copy or an initial
two-hop window followed by joins. Each join reserves three accesses per
window sample for blending. Each searched join also reserves two reads per
window sample for every candidate in the full search radius. The final join
uses the exact source endpoint. These conservative counts are per channel
and exclude allocator overhead and wall-clock scheduling. Budget rejections
identify PCM bytes, state bytes or sample accesses separately.

Run `HoroCoreAudioDspTests "[stretch]"` for numerical pitch and phase checks,
exact duration, storage, cancellation and admission regressions.
