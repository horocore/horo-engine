# Audio Architecture

## Purpose

This document defines audio asset loading, device ownership, mixer and voice
models, scene integration, streaming, real-time thread rules, lifecycle,
editor tooling, middleware boundaries, and observability.

[ADR-062](../../adr/062-audio-runtime-ownership-and-update-order.md) is the
single normative owner of process/control/callback authority, runtime and device
state transitions, scene-context barriers, suspend/recovery, fatal failure, and
teardown order. This document owns the broader audio subsystem model and summarizes
that lifecycle decision.

## Core Decisions

- Engine audio APIs are backend-neutral.
- One audio control runtime owns lifecycle and exactly one selected output
  composition. The selected adapter owns native device objects; the integration
  model declares whether Horo or middleware owns the final mixer/voices.
- The audio callback performs no heap allocation, blocking I/O, logging, or
  contended locking.
- Canonical mixer/DSP blocks use 64-byte-aligned planar binary32 samples and an
  explicit Horo speaker, Ambisonic, or discrete channel order under
  [ADR-063](../../adr/063-audio-sample-format-and-channel-layout.md).
- Game and scene code use typed handles and enqueue commands.
- Decoding and streaming I/O occur outside the real-time thread.
- Audio assets use the common asset identity, cooking, and cache contracts.
- Spatial profiles distinguish optional provider fallback from required-capability
  activation failure under
  [ADR-066](../../adr/066-spatial-provider-and-required-capability.md).
- Headless hosts may omit audio or use a null backend.
- Core audio targets a practical Unity/Godot-level foundation: sources,
  listeners, buses, 2D/3D playback, streaming, basic effects, and profiling.
- The 1.0 product includes the typed extension contracts, basic spatial and
  environmental baseline, native backends, authoring, and qualification. Capture,
  procedural synthesis, advanced acoustic propagation, adaptive music systems,
  and middleware implementations remain Post-1.0 capabilities.
- Procedural graphs compile to separate immutable sound generators and reuse the
  ordinary AudioFrontend, voice, spatialization, mixer routing, and lifecycle
  contracts under [ADR-071](../../adr/071-procedural-audio-graph-ownership.md).
- Middleware selects either event bridge or backend replacement before runtime
  construction; one runtime has one final mixer/device owner under
  [ADR-072](../../adr/072-audio-middleware-integration-model.md).

## Product Boundary And Roadmap

This document is the normative target architecture, not an implementation-status
inventory. An M0 architecture decision may define a safe extension seam for a
Post-1.0 feature without promoting that feature into 1.0. Likewise, a parent
capability milestone records the product checkpoint that requires the integrated
outcome; it is not dependency order. Native `blocked by` relationships, not issue
numbers or milestone numbers, own technical execution order.

[AUD-001.12](https://github.com/HoroCore/horo-engine/issues/691) is the M0
reconciliation checkpoint for this document. The parent capability milestones are:

| Capability | Product checkpoint | Boundary summarized here |
|---|---|---|
| [AUD-001](https://github.com/HoroCore/horo-engine/issues/524) Real-time runtime, clock and commands | M3 — Alpha | Process/control/callback ownership, bounded transport, clocks, Null and teardown |
| [AUD-002](https://github.com/HoroCore/horo-engine/issues/536) Assets, codecs and streaming | M4 — Beta | Audio/AST cook authority, resident/streamed media and codec contributions |
| [AUD-003](https://github.com/HoroCore/horo-engine/issues/550) Voice playback and concurrency | M4 — Beta | Voice identity, admission, priority, virtualization and completion |
| [AUD-004](https://github.com/HoroCore/horo-engine/issues/561) Mixer, automation and DSP | M5 — 1.0 | Constrained bus DAG, effects, ramps, latency, tails and publication |
| [AUD-005](https://github.com/HoroCore/horo-engine/issues/576) Spatial audio | M5 — 1.0 | Core renderer plus typed optional/required provider policy |
| [AUD-006](https://github.com/HoroCore/horo-engine/issues/586) Environmental audio | M5 — 1.0 | Basic raycast occlusion, material contribution, zones and environment sends |
| [AUD-007](https://github.com/HoroCore/horo-engine/issues/594) Devices and backends | M5 — 1.0 | Qualified native desktop, SDL3 reference and Null peers |
| [AUD-008](https://github.com/HoroCore/horo-engine/issues/606) Timeline and music transport | M5 — 1.0 | Sample-clock transport and cross-system scheduling; not adaptive-music policy |
| [AUD-009](https://github.com/HoroCore/horo-engine/issues/615) Authoring and mixer tools | M5 — 1.0 | Production-path preview, asset/source/mixer/settings/debug workflows |
| [AUD-010](https://github.com/HoroCore/horo-engine/issues/626) Diagnostics and qualification | M5 — 1.0 | Bounded metrics/faults, signal/RT tests and platform qualification |
| [AUD-011](https://github.com/HoroCore/horo-engine/issues/637) Extension contracts | M5 — 1.0 | Versioned codec/DSP/spatial/acoustic/service capability and Audio RT ABI seams |
| [AUD-012](https://github.com/HoroCore/horo-engine/issues/644) Capture and voice I/O | Post-1.0 | Reserved permission-aware capture/recording/NET/speech boundary |
| [AUD-013](https://github.com/HoroCore/horo-engine/issues/654) Procedural audio | Post-1.0 | Reserved compiled sound-generator and editor graph boundary |
| [AUD-014](https://github.com/HoroCore/horo-engine/issues/664) Advanced acoustics | Post-1.0 | Rooms, portals, diffraction, baked/geometric propagation and advanced reflections |
| [AUD-015](https://github.com/HoroCore/horo-engine/issues/672) Adaptive music | Post-1.0 | Gameplay/package orchestration over the 1.0 music transport |
| [AUD-016](https://github.com/HoroCore/horo-engine/issues/681) Middleware | Post-1.0 | Reserved event-bridge/backend-replacement, bank and distribution boundary |

The 1.0 extension ABI must be capable of hosting later packages, but passing its
contract does not make AUD-012 through AUD-016 required 1.0 implementations.
Post-1.0 sections below define compatibility and ownership constraints only.

## Normative Contract Map

Detailed ADRs are the single owners of their decisions. This document projects
them and must not redefine a competing rule:

| Concern | Single normative owner | Delivery boundary |
|---|---|---|
| Runtime/control/callback lifecycle, clock mapping and teardown | [ADR-062](../../adr/062-audio-runtime-ownership-and-update-order.md) | AUD-001, 1.0 foundation |
| Processing sample representation and channel layout | [ADR-063](../../adr/063-audio-sample-format-and-channel-layout.md) | AUD-001, 1.0 foundation |
| Audio/AST import, cook, cache and runtime media boundary | [ADR-064](../../adr/064-audio-asset-and-cook-boundary.md) | AUD-002, 1.0 |
| Mixer bus/send/return topology and deterministic compilation | [ADR-065](../../adr/065-mixer-topology-and-constrained-dag.md) | AUD-004, 1.0 |
| Spatial provider identity, required capability and fallback | [ADR-066](../../adr/066-spatial-provider-and-required-capability.md) | AUD-005, 1.0 |
| WASAPI/Core Audio/PipeWire/SDL3/Null backend strategy | [ADR-067](../../adr/067-platform-audio-backend-strategy.md) | AUD-007, 1.0 |
| Music transport and cross-system clock/semantic ownership | [ADR-068](../../adr/068-music-transport-and-cross-system-ownership.md) | AUD-008 transport in 1.0; adaptive policy Post-1.0 |
| Audio extension capability identity, RT ABI, trust and unload | [ADR-069](../../adr/069-audio-extension-capability-and-abi.md) | AUD-011 contract in 1.0 |
| Capture, recording, network voice and speech boundaries | [ADR-070](../../adr/070-capture-and-voice-io-ownership.md) | AUD-012, Post-1.0 |
| Procedural graph assets, compilation and generator execution | [ADR-071](../../adr/071-procedural-audio-graph-ownership.md) | AUD-013, Post-1.0 |
| Middleware event bridge and backend replacement | [ADR-072](../../adr/072-audio-middleware-integration-model.md) | AUD-016, Post-1.0 |

## Layer Model

```text
Scene / Gameplay / Cinematic / Animation / Editor / Streaming
                         |
                         | owned typed snapshots and intent
                         v
                  AudioFrontend / API
                         |
                         | validate, normalize, map clocks, stage
                         v
              Audio control runtime (owner thread)
               assets  voices  graphs  device state
                         |
                         | immutable generations + bounded commands
                         v
                 real-time render core
        voices -> generators/DSP/spatial -> mixer Master
                         |
                         v
         selected platform/middleware/Null output adapter
```

Producers never share mutable ECS/editor/asset state with Audio control or the
callback. Control is the only state-transition and publication authority. The
callback consumes one preallocated render epoch and emits bounded facts; it does
not perform policy, discovery, recovery, compilation or ordinary diagnostics.
Backend device APIs and native handles remain private to the selected adapter.

The `audio-core` profile builds the shared Audio API, DSP, command queues, mixer,
voice rendering, capture buffers and metrics without a native device adapter.
Its headless tests use the Null backend. The product build also runs the mixer
allocation checks that launch a separate process and the native device tests.

## Authority Matrix

| Concern | Authority | Callback access |
|---|---|---|
| Product composition, omitted/Null/device/model selection and fallback list | Application/process host | None |
| Runtime/device/scene-context states, command validation, graph publication and completion reconciliation | Audio control runtime under ADR-062 | Immutable epoch plus bounded commands/acknowledgements only |
| Persistent asset identity, cache, staging, publication and package delivery | AST/PKG/Release | No registry/file/package access |
| Codec/layout/loop/gapless/cook/runtime-media semantics | AudioModel/AudioCook under ADR-064 | Prepared decoded/stream blocks only |
| Bus topology, routes, DSP order, buffers, latency and tails | Mixer compiler/control under ADR-065 | Immutable compiled plan and preallocated state |
| Scene transforms, physics/world queries and acoustic facts | Scene/Physics extraction and admitted providers | Prepared numeric source/listener/acoustic inputs only |
| Native device objects, format conversion and callback registration | Selected backend adapter | Exact private native buffer/callback boundary |
| Editor documents, undo/redo, selection, solo/meters and preview UI | Editor | No widget/document state |
| Metric storage/export, formatting and profiler UI | OBS/control adapters | Preallocated counters and bounded records only |

## Clock And Scheduling Authority

The output callback's generation-scoped `AudioSampleClock` is authoritative for
the sample at which audible state changes. It is not wall, simulation, sequence,
animation, media or device-policy time. Audio control owns immutable correlation
snapshots that map admitted producer clock evidence into the current sample epoch.
Only resolved sample/buffer targets enter the callback.

Device reset, suspend/resume, backend/runtime replacement and transport seek create
named discontinuities or new generations. The same integer frame in another epoch
is not the same time. Producers retain semantic occurrence/request IDs and their
own clocks; callback observations are evidence returned through control, not
authority to rewrite a gameplay, sequence or animation playhead. Wall time is for
deadlines/diagnostics and never schedules audible work directly.


### Offline PCM and WAVE export

`HoroAudioOffline` is the synchronous headless processing adapter. The host
prepares a separate Audio epoch with resident voices, one mixer publication and optional sealed sample automation.
Export callers decode admitted stream media to bounded resident PCM before
creating their export voices. Live stream owners have latency-driven underrun
behavior and the offline adapter rejects them before processing.
The adapter advances that epoch by sample count and converts the mixer's
planar output to an owned interleaved float buffer. The source cutoff splits
the export block exactly. The mixer then receives silent input for the host's
declared bounded tail. The adapter holds no native device and leaves Null's
lifecycle simulation independent.

`HoroApplicationAudioExport` uses the same processing path to write float32
speaker WAVE through the caller's scoped publication authority. It retains
finite headroom, encodes speaker semantics in WAVE channel-mask order and
publishes complete output atomically. Cancellation and pre-commit failure
preserve previous destination bytes. The operation receipt records irreversible
publication independently of later durability errors.

Cinematic callers supply a prepared Audio plan at this application boundary.
Sequencer retains authored timing intent under ADR-120. Audio owns the clock
correlation, media readiness, sample automation and retirement.


## Runtime Ownership

```text
AudioRuntime
  +-- AudioDevice
  +-- MixerGraph
  +-- VoiceRegistry
  +-- StreamBuffers
  +-- CommandQueue
  +-- EventQueue
```

This tree is the native/event-bridge composition. A backend-replacement adapter
may privately own the final mixer/voices and omit corresponding native runtime
objects only after ADR-072 capability preflight; it still participates in the same
AudioRuntime state, frontend, scene-context and completion authority.

The process host owns `AudioRuntime`. A game runtime may create one scene audio
context per active scene or listener policy.

The host resolves `Omitted`, `Null`, or `Device` composition before construction.
The audio control runtime is the only authority that commits runtime/device
transitions and owns scene contexts, registries, graph generations, command
normalization, and completion reconciliation. A selected backend owns native
device objects and callback registration. The callback owns only its currently
published preallocated render-core epoch and bounded acknowledgements/events.

Implementation status on 12 September 2026: `AudioLifecycleReconciler` is the
bounded control-owner record for accepted operations and callback-visible voice/
resource generations. Scene unload closes its exact context until the ordered
barrier is acknowledged. Device reset and shutdown close global admission and
require matching callback-quiesced evidence plus native-detachment proof before
releasing tracked references. Pending operations receive retained typed terminal
outcomes before scene/runtime ownership disappears; partial startup and repeated
shutdown follow the same state machine without invoking a device from destruction.

Scene, gameplay, cinematic, editor, asset, and streaming systems are typed
producers. They submit owned value snapshots and commands through Audio API or an
application audio capability; Audio Runtime does not include/query editor, GUI,
MCP, CLI, gameplay, mutable ECS, or Scene Runtime internals. Scene contexts are
generation-checked client handles and unload through the ordered barrier defined
by ADR-062.

## Handles

```cpp
template<typename Tag>
struct AudioHandle {
    AudioRuntimeId owner;
    uint32_t slot;
    uint32_t generation;
};

using AudioClipHandle = AudioHandle<AudioClipHandleTag>;
using AudioVoiceHandle = AudioHandle<AudioVoiceHandleTag>;
using AudioBusHandle = AudioHandle<AudioBusHandleTag>;
```

Handles are process-local, registry-owned, and generation checked. The non-zero
`AudioRuntimeId` owner prevents a numerically equal slot/generation from another
runtime replacement from aliasing current state. Slot generations never wrap;
an exhausted slot is retired permanently. Asset IDs remain the persistent
identity for clips and sound definitions through distinct `AudioClipId` and
`AudioSoundId` wrappers. `AudioBusId`, `AudioParameterId`, and `AudioEventId` are
distinct stable numeric identities resolved before real-time processing.

Malformed, foreign-owner, stale, capacity-exhausted, and generation-exhausted
handles produce distinct `horo.audio` errors. Operation-specific error messages
carry bounded owner/slot/generation context; callers branch only on the stable
descriptor code. Native device identifiers never enter these public values;
`AudioDeviceId` is a generation-scoped Horo handle.

`AudioIdentity.h` supplies the exact callback epoch and default output role
to the editor preview switch command in `AudioComponentPreviewOutputSwitch.h`.
Device discovery resolves the role in the selected backend's catalog.
Device timing validates the epoch in observed callback facts.

## Internal Processing Format

[ADR-063](../../adr/063-audio-sample-format-and-channel-layout.md) is the single
normative owner of real-time sample representation and channel layout. Mixer,
voice, bus, DSP, spatializer, resampler, and extension processing consumes
borrowed `AudioPlanarBlockView` values: one contiguous binary32 plane per ordered
semantic channel, at least 64-byte plane alignment, common valid/capacity frame
counts, and positive-zero silence/padding. Persistent descriptors and prepared
graph generations own `AudioChannelLayout`; callback blocks carry only an
`AudioChannelLayoutView` whose span is bounded by the retained graph epoch.

Speaker presets have exact Horo orders; channel count alone is never identity.
Ambisonics uses ACN order and SN3D normalization (AmbiX), with orders 0–3 admitted
only when profile/provider limits permit. Discrete channels carry no speaker
meaning. Native/file/middleware layouts map explicitly at adapters and never leak
their format enums into runtime contracts.

Sample rate is an explicit checked value in every block and published render plan;
there is no universal hidden 44.1 kHz or 48 kHz mixer constant. Source, cooked,
decoded, effective mixer and native-device rates remain distinct with provenance.
Layout conversion never changes rate, and resampling never reinterprets channel
roles. Rate conversion is prepared outside the callback and executes only through
a bounded admitted resampler plan.

### Resampler admission and implementation boundary

Hosts may explicitly prepare `SpeakerLayoutConverter` for same-rate mono,
stereo, 5.1 and 7.1 speaker blocks. Matrix version 1 follows speaker roles
across channel permutations. A stereo fold weights center and same-side
surrounds by 1/√2. Mono averages that fold. A 7.1 to 5.1 fold sends each back
channel to its corresponding side with weight 1/√2. Each row whose absolute
weights sum above unity is normalized. LFE maps only to LFE. Unmatched
upmix outputs stay silent. Device negotiation remains explicit.

`HoroAudioApi` owns `AudioResamplerPlan`: immutable control-thread metadata, not a
device, callback, state allocator or working audio renderer. `Prepare` owns a copy
of the request and reserves per-instance sample-product, history-byte and
look-ahead limits before a future processing state can be published. Failure does
not mutate a live plan. Existing identity/error consumers require no migration;
the new header is additive and owned only by `HoroAudioApi`.

The baseline accepts explicit input/output rates from 8,000 through 384,000 Hz,
1–64 unchanged semantic channels, and 1–16,384 output frames per call. Clip pitch
is a finite multiplier in [0.125, 8]; the resulting input-frame step
`inputRate / outputRate * pitch` must be in [1/64, 64]. No implicit device rate,
channel remapping, clamping, fallback quality or silent budget reduction is allowed.
Mix-to-device conversion accepts only unity pitch. Pitch changes playback duration;
independent pitch-preserving playback speed remains unavailable and non-unity
requests return `audio.operation.unsupported`, including invalid/non-finite speeds.

The explicit quality choices are two-tap unfiltered Linear and windowed-sinc
Sinc32/Sinc64. Linear is not an anti-aliasing quality guarantee. Sinc support expands
by `ceil(max(1, inputStep))` during downsampling, up to 4,096 taps, to retain its
input-domain low-pass support. Look-ahead is half the effective tap count in input
frames; history storage is `channels * taps * sizeof(float)`. The processing
reservation is `channels * maximumOutputFrames * taps` sample products, computed
in 64 bits after bounds checking. These are deterministic admission costs, not
wall-clock timing or a whole-runtime CPU/memory budget. Caller input/output planes
and any prepared coefficient storage require separate ownership/reservations.

Plan creation implements admission only. The DSP target below supplies scalar/SIMD
streaming processing, reference validation and an opt-in CPU qualification harness.
Each target host/profile still requires its own deadline admission. No device or voice
path may advertise a configured runtime based solely on successful plan creation.
A SIMD implementation must use the same
plan, limits and channel/phase order and pass the scalar reference suite before
explicit non-callback dispatch selection; no callback feature probing is allowed.

The following numerical primitive in private `HoroAudioDsp` prepares 1,025 phase
rows (1,024 intervals) outside the callback. Its bank costs
`1025 * taps * sizeof(float)` separately reserved bytes, independent of channel
count. Sinc rows use a Hann window with cutoff `0.9 / max(1, inputStep)` relative
to input Nyquist and per-phase DC normalization. Linear rows contain only
`1-phase, phase`. Processing interpolates adjacent rows and accumulates a channel's
circular history in double precision without allocation, locks or transcendental
calls. The owner must validate history width, finite samples, ring index and phase
before this private primitive; it must also perform the ADR-063 output safety
policy. The bank never clips intermediate headroom.

This is the finite windowed-sinc/table-interpolation approach described in
[Julius O. Smith's Windowed Sinc Interpolation](https://www.dsprelated.com/freebooks/pasp/Windowed_Sinc_Interpolation.html),
with Horo-owned window, cutoff, table resolution and budget choices. Reference
tests exercise individual impulses against direct double-precision coefficients,
unity DC, exact linear ramps, circular ordering, and a 96-to-48 kHz fixture that
passes a 1 kHz tone and attenuates a 30 kHz tone. Those fixtures do not certify a
universal passband/stopband specification or real-time CPU deadline.

`AudioResampler` is the additive public processing owner in `HoroAudioDsp`; it
does not make AudioApi depend on DSP. Control creates its coefficient bank and
plan-reserved history, then transfers exclusive ownership to one processing
thread. Moves/replacement/destruction require quiescence; replacing storage is
off-callback work. The object never retains input/output spans and never queries
a device, layout service or ambient runtime. Callers preserve one semantic layout
in plan channel order. Buffer prefixes require ADR-063's 64-byte plane alignment,
sufficient storage and nonoverlapping output/input and output/output regions.
Malformed calls return fixed-size status without consuming input, writing output,
or changing phase. General error formatting belongs outside the callback.

For a neutral pitch, the converter retains an integer remainder modulo the
output rate. Exact input and output clock boundaries coincide even after many
blocks. An actual pitch change continues from the same fractional position in
floating point until reset. With neutral pitch and nonempty input, the number
of output frames including the tail is
`ceil((inputFrames + taps/2 - 1) * outputRate / inputRate)`.

Input is consumed only to satisfy the next output's look-ahead. The caller retains
and re-submits unconsumed frames. A zero-capacity output call is a no-op and does
not adopt an end marker. Fractional input position is shared by all channels and
remains in [0,1); only bounded relative integer advances are retained, eliminating
ever-growing counters and callback-boundary phase resets. Input starvation does
not insert silence or advance the timeline. An explicit end marker is adopted
only after all input on that call has been consumed. Subsequent empty-input calls
drain at most `taps` virtual zero input frames and retain the finite filter tail;
Complete is terminal until Reset. Empty streams produce no output. Reset clears
history, fraction, look-ahead and end state without reallocating and deliberately
discards the previous tail; it does not reconfigure rate/pitch/quality.

Process bounds output by the admitted maximum and offered input by
`maximumOutputFrames * 64 + taps`. Actual input consumption is demand-driven;
sample sanitization touches only consumed input and produced output. Buffer
alias validation is at most quadratic in the admitted 64-channel limit. Reset
clears at most `channels * taps` samples. These additional bounded costs must be
included in measured callback admission, not confused with the kernel's
sample-product reservation alone. Non-finite input and overflowing/non-finite
output become silence with a bounded per-call count; subnormal and signed-zero
samples become positive zero without erasing normal low-level audio or ordinary
over-range internal headroom. Unproduced output storage is untouched.

Regression coverage includes partition-invariant output across qualities/pitches,
channel isolation, headroom, reset/move, starvation, zero-length blocks, empty and
terminal streams, overlap/alignment/size rejection, fault/silence policy and zero
ordinary C++ heap allocations in Process/Reset.

`AudioResamplerExecution` selects Scalar or Simd explicitly at Create. Unsupported
or unknown execution requests return `audio.operation.unsupported`; the default is
the scalar reference, not automatic backend selection. Preparation stores one
immutable evaluator pointer. `SupportsSimd` reports the compiled baseline: ARM64
NEON where enabled and SSE2 on supported x86 builds; no callback CPU probing or
dispatch mutation occurs. Native types/intrinsics stay private to AudioDsp. The
implementations follow the [Arm intrinsic reference](https://arm-software.github.io/acle/neon_intrinsics/)
and [MSVC x64 ISA baseline](https://learn.microsoft.com/en-us/cpp/build/reference/arch-x64).
At an exact table phase, both modes read only the matching row. Scalar processing
uses four independent double sums indexed by logical tap modulo four, preserving
rotation invariance. Between phases, scalar conversion interpolates each
coefficient in double precision. For four or more channels and sinc rows of
up to 128 taps, a fixed 128-double scratch row shares that interpolation
across the channels of one output frame. Wider filters use the same formula
per channel. A fixed array holds at most 64 double results before the output
sanitization step. Both buffers are local to the render call.
SIMD processes each ring half with bounded two-lane loads and a scalar odd tail,
never by loading across its end. Scalar/SIMD summation order differs; qualification
allows 2e-12 absolute error for normalized kernel fixtures and 3e-6 absolute error
for normalized streaming fixtures, while each mode is independently bitwise
partition-invariant. Scalar and SIMD are not promised bit-identical across CPUs.

### Local CPU qualification

`HoroAudioResamplerBenchmark` is an explicit `EXCLUDE_FROM_ALL` target, not a noisy
default CI timing test. Run it in a headless Release build without coverage or
sanitizers. It preallocates and warms the state for 100 calls, then measures 1,000
complete Process calls per mode/quality/profile with a steady clock. The
eight-channel 88.2 kHz case exercises fractional interpolation alongside
the exact 96 kHz case and the 44.1 kHz stereo reference. Input is
synthetic repeated finite blocks; preparation and reporting are outside timing.
Each call produces 256 frames at 48 kHz (5,333.33 microseconds). The harness rejects
a fixture whose measured P99 exceeds 10% of that period per instance. This envelope
does not reserve the remaining callback for an arbitrary number of voices: the
host must admit the aggregate cost of voices, mixing, validation and other DSP.
Rates, channels, pitch ratios, block sizes and machines outside these fixtures
require separate qualification and appropriately bounded plan reservations.

Recorded on 2026-09-04: Apple M3, macOS 15.5, AppleClang 17.0.0, CMake Release
(`-O3 -DNDEBUG`), headless, no coverage/sanitizers, scalar versus ARM64 NEON.
The two profiles below passed the 10% P99 envelope at every quality level. Their Sinc64 results follow.

| Profile | Scalar mean / P99 (µs) | SIMD mean / P99 (µs) | SIMD P99 / callback |
|---|---:|---:|---:|
| Stereo, 44.1→48 kHz, 64 taps | 46.728 / 54.417 | 14.733 / 17.583 | 0.330% |
| 8 channels, 96→48 kHz, 128 taps | 316.168 / 336.583 | 94.731 / 105.625 | 1.980% |

These are local wall-time observations, not worst-case execution-time guarantees
or x86 performance claims. Core scalar/SIMD regression tests run in ordinary CI;
platform deadline qualification remains an explicit host/release activity.

```bash
cmake -S . -B build/audio-resampler-release -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=ON -DHORO_BUILD_EDITOR_GUI=OFF -DHORO_BUILD_RENDER_OPENGL=OFF \
  -DHORO_BUILD_RENDER_METAL=OFF -DHORO_BUILD_EXAMPLES=OFF
cmake --build build/audio-resampler-release --target HoroAudioResamplerBenchmark --parallel 8
build/audio-resampler-release/tests/HoroAudioResamplerBenchmark
```

Internal buses may exceed nominal `[-1, +1]` full scale. Declared DSP/limiter
nodes own intentional saturation; one finite safety clamp occurs immediately
before native output conversion. Denormals normalize under the approved callback
floating-point environment, non-finite samples enter bounded fault policy, and
no per-sample logging occurs. ADR-063 owns the complete conversion, silence,
tail, denormal, clipping, and validation rules.

`AudioApi` now owns the additive `AudioFormat.h` value boundary: owning and borrowed
channel layouts, exact speaker presets, canonical ACN/SN3D metadata, checked
processing-format admission and backend-neutral native PCM representation facts.
The processing profile admits 8–384 kHz and at most 64 channels, matching the
resampler baseline. `AudioChannelRole` is a typed speaker/discrete/ACN variant;
equal numeric indices across families do not share meaning. Speaker adapters may
report explicit unique native role order, while canonical presets retain ADR-063
order. Layout conversion and resampling remain separate operations.

Layout views borrow retained immutable owners and reject direct temporary-owner
construction; callers still own epoch lifetime enforcement. Native PCM metadata
describes coding, packing, byte order, significant bits and low padding without
native pointers or enums. This does not implement sample conversion, planar block
storage, callback lifetime tracking or a device negotiation engine. Existing
callers need no migration; the public-header consumer and headless format tests
cover this additive boundary.

## Audio Assets

[AUD-002](https://github.com/HoroCore/horo-engine/issues/536) delivers this
resident/streaming asset baseline by M4 — Beta as part of the 1.0 product.
[ADR-064](../../adr/064-audio-asset-and-cook-boundary.md) is the single
normative owner of the Audio/AST import, cook, cache, publication, and runtime
media boundary. AST owns stable identity, admitted source access, generic
orchestration, dependency-aware cache and atomic publication. Audio owns source
extraction, codecs, schemas, profile semantics, transforms, deterministic domain
fingerprints, logical cooked outputs, and runtime compatibility validation. The
Assets implementation does not depend on Audio; the application host registers
the Audio contribution through the generic catalog.

Together, the generic pipeline and Audio contribution import and cook:

- decoded short clips
- streamed music or ambience
- channel layout and sample-rate metadata
- loop points
- loudness and normalization metadata
- per-platform compression, quality, and streaming policy
- duration
- original and cooked sample rate
- bit depth and sample format
- channel count
- seek tables for streamed or compressed audio
- encoder delay and padding for gapless playback
- loop start/end expressed in sample frames

Runtime loading validates cooked format and backend capability. Source files are
not decoded synchronously inside the audio callback.

Core asset support includes `wav` and `ogg` source audio. Additional formats may
be provided by packages or platform-specific importers, but scenes and packages
reference the cooked `AudioClip` identity, not decoder-specific files.

Loop metadata is sample-frame based, not millisecond based. Music loops and long
ambience must preserve encoder delay and padding information so packaged builds
can perform gapless looping where the backend supports it.

Dialogue and localized voice clips are resolved before they reach the audio
runtime. Locale-aware asset resolution belongs to the asset/configuration
pipeline; audio components and commands receive the resolved `AssetId` for the
selected locale.

### Audio Variation Container

A single `AudioSourceComponent` may reference either a single `AudioClip` or an
`AudioVariationContainer`. The container owns multiple clip references and a
selection policy so that repeated one-shot playback does not repeat the exact
same asset:

```cpp
enum class VariationSelection {
    Random,
    RoundRobin,
    Shuffle,
    WeightedRandom
};

struct AudioVariationContainer {
    std::vector<AssetId> clips;
    VariationSelection selection;
    float minPitchDelta;
    float maxPitchDelta;
    float minGainDeltaDb;
    float maxGainDeltaDb;
    uint64_t deterministicSeed;
};
```

The runtime resolves the container to a concrete clip at voice creation time,
before the clip enters the audio callback. Variation containers are small assets
that live next to `AudioClip` assets and are authored through the same import
pipeline.

The M2 schema baseline represents resident clips, streamed media and deterministic
variation containers as versioned, bounded Audio-owned values in `HoroAudioApi`.
Validation is side-effect free and rejects invalid semantic formats, sample-frame
ranges, duplicate local identities, unordered seek anchors, non-finite loudness or
variation values and unsupported schema versions before cook publication. This
baseline contains no source path, cache key, native format, decoder pointer or live
audio handle; import, codec selection, cooking and runtime streaming remain separate
responsibilities.

The initial `HoroAudioCook` contribution consumes the bounded WAV/Ogg importer
through an invocation-scoped AST source view and emits a versioned PCM binary32
payload with an exact-target compatibility manifest. Its resolved profile records
container/codec, exact binary32 quality, sample rate, semantic layout, compression, resident/stream threshold,
stream chunk size, encoder delay/padding and target-override provenance. The
built-in encoder currently supports uncompressed PCM at the decoded source rate
and layout; requests for another codec, compression or unavailable rate/layout
conversion fail planning with a typed error rather than silently falling back.
PCM output has zero encoder delay/padding. The manifest preserves effective
settings and target-override provenance alongside source container/codec,
decoder, toolchain and configuration digests. A streamed choice yields bounded
seekable PCM chunks inside the logical AST payload; it does not create a second
Audio cache or publication authority. AST owns generic artifact staging and
publication, while the Audio strategy validates its manifest on both fresh cooks
and exact cache hits.

Cook schema v3 additionally retains source-authored loop regions as validated
half-open frame ranges. The independent PCM chunk entries are exact byte/frame
seek anchors; PCM has zero encoder delay, padding and preroll. The explicit
`preRollFrames` and `loopCrossfadeFrames` profile fields currently admit zero only:
the policy is exact wrap, without an implicit overlap or frame subtraction.
Unsupported nonzero requests fail planning.
WAV sampler loops requiring reverse/ping-pong playback, fractional-frame endpoints
or finite repeat counts are rejected as unsupported before decoding because the
current schema cannot preserve those semantics. A loop need not align to a chunk;
the worker caps decoding at its exclusive end and seeks to its begin. Reference
PCM tests require zero cursor error and bit-exact samples, including the authored
boundary jump; they do not promise to remove a discontinuity already in the source.

`AudioStreamingService::StageReplacement` binds one separately retained immutable
provider generation and reserves its complete stream charge alongside the old
stream. Only the same asset and processing format are compatible; duration and
codec may change after ordinary validation. Candidate ports remain unavailable
until `CommitReplacement` observes valid prefetched media. Failed/cancelled or
abandoned candidates retire independently and preserve the last good stream.
Stopping or retiring a predecessor cancels pending replacements for that exact
generation. A committed successor remains independent. Stop and shutdown
prevent new port attachments. The host still releases existing retirement
pins and retires each cancelled candidate after callback detachment.
The selected baseline policy retains existing voices on their old ports and
starts new replacement ports at frame zero. Commit never retargets an existing
voice, fades samples, or releases the predecessor. Voice control owns any explicit
fade/restart transition and detached retirement, using the ordinary voice lifecycle
contract. Candidate preparation creates no second asset registry, cache or worker
pool. Per-stream source leases keep provider code alive through decoder release.

Stream snapshots expose ring fill/capacity, reserved sample/scratch/package bytes,
cumulative worker decode nanoseconds, scheduler submission rejections, terminal
failure and underrun counts. The aggregate snapshot retains invalid-request and
byte/slot-budget rejection counters separately from callback starvation, even after
stream retirement. Decode timing excludes open, seek, scheduler wait and callback
work; it is diagnostic evidence, not a deadline guarantee. Current control-observed
starvation causes distinguish pending workers, positioning, suspension, scheduler
overload and terminal states. These observations do not reconstruct historical
callback causality. Rate limiting coalesces exact underrun deltas without a diagnostic
queue or dropped reports; counters saturate instead of wrapping. No callback
formats text, measures wall time, submits jobs, decodes media or releases leases.

Migration: schema v1/v2 cooked artifacts require ordinary AST recooking and cache
invalidation through the changed `AudioCookSchemaVersion` fingerprint. Runtime
never falls back to source files. Rebuild native consumers of the additive cook,
stream snapshot and service declarations. Their public headers remain owned by
`HoroAudioCook` and `HoroAudioApi`; generated consumers plus the explicit streaming
consumer cover the existing target boundaries. Authored media duration is bounded
to 2^40 frames, matching the ordinary runtime streaming envelope; larger descriptors
fail validation without normalization. Direct runtime decoder calls now reject
non-finite PCM before committing cursor progress; callers discard failed output.
Stream admission now borrows its request for the call and creates its owned copy
inside the typed allocation-failure boundary. Existing lvalue/rvalue calls remain
source-compatible; member-function pointer declarations must use the new const-reference
signature. This avoids an allocating MSVC Debug container move terminating before
the service can return its typed capacity failure.

### Loudness And Metering Metadata

Cooked audio assets carry loudness metadata for mixing, normalization, and
platform compliance:

```text
- integrated LUFS
- short-term LUFS (optional)
- true peak dBTP
- RMS
- normalization gain
- broadcast compliance tag (optional)
```

The mixer may use this data to auto-level sources or to report loudness to
platform certification tooling. Loudness values are computed during import/cook,
not on the real-time path.

The Audio import worker derives a bounded multiresolution min/max waveform,
unweighted RMS, sample peak, and EBU R128/ITU-R BS.1770 gated integrated and
terminal-three-second loudness and true peak from the decoded source blocks.
Unavailable measurements (for example, integrated loudness of silence or a
short-term window on a clip under three seconds) stay absent; they are not
manufactured from RMS or sample peak. Normalization gain targets -23 LUFS only
when integrated loudness is available. The pinned analysis implementation is a
private AudioImport dependency, never a public or callback dependency.

Cook schema v3 retains the v2 analysis result alongside the PCM payload in one AST
artifact. The analysis has its own version and digest; cooked inspection validates
the bounded waveform pyramid and finite measurements before exposing it to editor
or runtime callers. Inspection receives only cooked bytes and never opens or
re-decodes the source. Resident PCM, import decode-block, and waveform storage
estimates are derived from admitted counts, not observed allocator usage. Existing
schema v1/v2 artifacts require an ordinary AST recook; there is no parallel Audio
metadata cache or source-of-truth sidecar.

The importer result now groups its former flat `waveform`, `loudness`, and
`samplePeak` members under `analysis`, including the waveform pyramid and byte
estimates. The only in-tree consumer of that result is the Audio cooker; it was
migrated with the schema change. Downstream source import clients must read the
new grouped value rather than maintain parallel flat metadata fields.

### Decoder Plugin Interface

Codec support is extensible through the asset cooking pipeline, not by adding
decoder-specific branches to runtime playback.

```cpp
class IAudioSourceReader {
public:
    virtual AudioByteCount Size() const = 0;
    virtual Result<AudioByteCount> ReadAt(
        AudioByteOffset offset, std::span<std::byte> destination) = 0;
};

class IAudioDecoder {
public:
    virtual bool CanDecode(AudioFormatTag format) const = 0;
    virtual DecodeResult Decode(IAudioSourceReader& source,
                                AudioDecodeOutput& output) = 0;
};
```

This C++ interface illustrates the internal strategy shape; it is not a stable
third-party binary ABI. Package codecs use the versioned capability/ABI and owner-
lease rules in ADR-069 while preserving the same semantic boundary.

Audio owns the decoder registry and its typed codec/container semantics. Import
and cook invoke a pinned registry snapshot through the Audio contribution while
AST retains source limits, cancellation, cache, staging, and publication
authority. Runtime loaders consume cooked audio payloads and validated stream
metadata. Packages may add Opus, ADPCM, MP3, platform-native codecs, or
middleware bank decoders by registering Audio decoder plugins without changing
Assets or runtime scene code. Registration order is not selection policy, and a
plugin cannot publish files or retain the AST-owned source reader. The reader is
valid only for the current invocation, enforces admitted total/read/seek budgets,
uses caller-provided bounded destination storage, rejects overflow and out-of-range
reads, and never implies that the complete source is resident or contiguous.

`AudioMediaFormatRegistry` is the inert metadata boundary beneath that future
decoder registry. Container and codec identities are independent, PCM carries an
explicit `AudioPcmFormat`, and resolution admits only an exact registered tuple.
Consequently, detecting WAVE or Ogg never claims that an embedded codec is valid.
The snapshot copies bounded contribution metadata and contains no probing logic,
decoder callbacks, source extensions, registration side effects, or selection
policy.

## Audio Components

### AudioSourceComponent

`AudioSourceComponent` is the core scene emitter component. It describes a
playback source without exposing backend voice handles. The implementation uses
the typed Audio reference and playback policy values below:

```cpp
struct AudioSourceComponent {
    AudioSoundReference sound;
    AudioSoundPlaybackDefaults playback; // bus, gain, pitch, loop, priority, concurrency and spatial mode
    AudioSceneLifecyclePolicy sceneLifecycle;
    bool enabled;
};

struct AudioPlaybackRequest {
    AudioSceneContextHandle sceneContext;
    AudioSoundReference sound;
    AudioPlaybackSettings playback;
    AudioSceneLifecyclePolicy sceneLifecycle;
};
```

Runtime playback creates voices through the audio frontend. Persistent scene
data never stores `AudioVoiceHandle` or another prepared voice/resource handle.
Transient `AudioPlaybackRequest` values carry only the generation-checked scene
context and semantic playback policy; the Audio control owner resolves resources
and admits a voice. Native clip sources resolve `sound` to a
cooked `AudioClip` payload, either directly or by expanding an
`AudioVariationContainer`. Middleware event sources resolve through the
middleware event bridge described below.

`AudioSpatialMode::TwoD` is a complete direct-to-bus path. It does not require a
listener, spatial provider, provider capability or spatial-provider activation;
only `ThreeD` requests enter the provider-resolved spatial path. A legacy
two-dimensional source may still carry its authored doppler bit, but that bit
does not make the request depend on a spatial provider. Scene teardown uses the
request's scene context and lifecycle policy, so closing a context rejects late
requests and unloads its admitted voices through the ordered Audio barrier.

Scene files written with the former boolean `spatial` field are migrated to the
typed `spatialMode` value on load; new files always write `"2d"` or `"3d"`.

In **event middleware** mode the native Horo mixer remains active. The bridge
must reserve a proxy slot in `VoiceRegistry` for each middleware event so that
core voice limits and virtualization policy apply to the combined native +
middleware voice budget. Any private vendor playing handle is owned by the
bridge and never leaves it; Horo exposes only `AudioEventInstanceId`. The proxy
slot carries the same priority, bus, and virtualization metadata used by native
voices. If the bridge cannot create a proxy slot, the event is rejected according
to the same policy as a native voice. Backend
replacement mode may own physical voice allocation, but it still consumes the
effective Horo budget and reports admission, steal, virtualization and completion
through stable Horo observations.

Event bridge does not open a second final output. Its prevalidated vendor stems
enter ordinary Horo buses as bounded source blocks while Horo retains Master and
device ownership. Backend replacement owns the final vendor mixer/device; native
Horo sources coexist only when the adapter preflights explicit feature mapping or
`HoroSubmixInput` support.

### AudioListenerComponent

`AudioListenerComponent` defines the listener transform used for 3D audio,
usually attached to the active camera. A scene may contain multiple authored
listeners, but the runtime listener policy selects the active listener
deterministically.

Common policy:

```text
Camera
  [x] Main Audio Listener
```

If no active listener exists, 3D sources either fail validation or play through a
documented fallback policy. They must not silently use an arbitrary camera.

## Mixer Graph

[ADR-065](../../adr/065-mixer-topology-and-constrained-dag.md) is the single
normative owner of legal bus/send/return topology, feedback policy, deterministic
processing order, graph compilation, publication, and retirement. The mixer is a
constrained DAG: every non-Master bus has one primary parent route, sends add
explicit cross-tree routes, and all audio plus same-block control dependencies
must remain acyclic. Baseline feedback paths, including implicit one-block-delay
feedback, are rejected before a graph can reach the callback.

The default mixer template contains named buses:

```text
Master
  +-- Music
  +-- SFX
  +-- UI
  +-- Voice
  +-- Ambient
```

The default core bus/category set is:

| Bus | Purpose |
|---|---|
| Master | Final output control. |
| Music | Music and adaptive music stems. |
| SFX | Gameplay sound effects. |
| UI | Runtime game UI sounds. |
| Voice | Dialogue and voice lines. |
| Ambient | Long-running ambience and environmental beds. |

Buses use stable `AudioBusId` identity; their names and authoring positions are
presentation data. One `MasterOutput` root feeds the output adapter. Sends carry
stable route IDs, typed pre/post-fader taps, gain, and explicit destinations;
return buses are ordinary typed buses with one primary route toward Master.

Buses support typed gain, mute, pause, routing, and effect descriptors. The Audio
control runtime compiles complete immutable render-plan generations off the
callback. Compilation validates the rooted primary tree, combined DAG, layouts,
providers, and budgets, then derives one stable-ID topological order and canonical
incoming-route/voice/effect accumulation order. Graph changes commit through a
bounded `SwapMixerGraph` command at a buffer boundary. Failed or stale builds
leave the last good generation active, and old plans retire only after matching
callback acknowledgement and owner-lease/tail policy completion.

Rendering uses the ADR-065 pull model. Each source publishes immutable pre/post-
fader taps into compiled storage; a destination clears its own accumulator, then
pulls completed source taps in canonical route order. Sources never push into a
destination accumulator, so destination clearing cannot erase upstream signal.

`HoroEngine::AudioMixer` owns `Audio/MixerGraphCompiler.h` and the private
compiler/executor. It consumes the existing MixerAsset, AudioDsp and AudioCommands
contracts; there is no backend or core-node implementation dependency. Compilation
copies all retained metadata, uses stable-ID Kahn order and sorted incoming route
tables, and reserves disjoint pre-fader, post-fader and insert-work planes. DSP
state is per insert; scratch is reused only across sequential inserts. Profile
limits bound schema sizes, frames, voice count, fan-in/out, aligned backing storage,
scratch and declared callback work before preparation succeeds.

Inserts admit matching semantic layouts, one main input/output, an optional
second port for a required sidechain signal and zero declared latency by
default. Set `maximumLatencyFrames` to admit bounded cumulative latency.
Compilation aligns parallel routes, direct input and detector signals at each
join and charges delay lines to storage and work budgets. A bypassed insert
copies the main input and the host preserves its declared delay. Active nodes
own their declared delay. `DspLatencyFrames()` reports the master delay.
Conversion, auxiliary ports and other control dependencies fail explicitly.
An explicit control-only factory translates persisted effects into owned
prepared `IAudioDSPNode` strategies and declares bounded operations per frame;
returned nodes retain their provider/code leases. A missing factory never silently
skips an authored effect. Bounded insert history survives ordinary blocks; graph
replacement and shutdown explicitly cancel that generation's tails, with no
implicit overlap or migration. For natural completion, render with no voices
until `drainFrames` reaches zero. This conservative bound includes serial
tails and the longest aligned path. Active sidechain inserts also account for
the detector tail before adding their own response. DSP faults invalidate all delay history.
Pause suppresses direct voice input
but preserves routing; the voice owner remains responsible for paused clocks.

`PublishReload` explicitly requests history preservation for authored bus
gain or mute changes. It requires an acknowledged source generation, a newer
asset revision, unchanged catalog, profile, routes and effects, and a nonzero
matching provider migration key on each insert. Providers must change that
key whenever prepared code or state ceases to be interchangeable. Automation
bindings require ordinary replacement. Incompatible, stale or over-budget
requests leave the active graph untouched. At the accepted boundary the
complete DSP owners and backing storage move together, including delay history
and pending tails. The new meter begins a fresh generation. The fader reaches
the new target on the last requested frame, up to one maximum callback size.
A second reload ramps from the current amplitude. Displaced owners retire on
control after acknowledgement.

`AudioFrontend::PublishMixerReload` submits compatible fader edits through
the same control staging queue as the initial graph. Only the original voice
binding follows these swaps, because the compatibility check preserves bus
identity and ordering. The owner observes the adopted generation after
`Pump` reconciles the completed block.

`AudioFrontend::ReadMixerMeter` reads the most recent complete window for the
exact plan identity. The callback and the single control reader exchange three
fixed pages. A slow reader can miss intermediate windows. A graph change or
render fault clears the previous reading, and a failed read leaves the caller's
destination unchanged.

`MixerGraphRuntime` retains at most one active and one pending plan, with a combined
backing-byte budget. The control owner submits the existing `AudioSwapGraphCommand`
through scene-gated `AudioCommandStaging`. The host dispatcher passes its consumed
graph record to `Render` at the beginning of a whole processing block and dispatches
all other command kinds to their own executors. Queue consumption is not execution
proof. Runtime/epoch/context, pinned revisions, monotonic generation, exact storage
handle and accepted sequence must match. Rejected, stale or saturated publication
retains caller ownership and leaves the active generation intact. The callback
never looks up a registry or rebuilds topology. Direct voice inputs use already
resolved bus indices and exact graph generations in stable voice-slot order;
Return buses reject direct voices. The host retains and validates voice resources.

A lock-free sequentially consistent pending-plan mailbox publishes only fully
prepared storage. The callback performs at most three atomic operations per block
boundary, with no atomic operation in the sample loops; stronger ordering keeps
publication and completed-block reclamation in one total order.
The callback publishes a sequence acknowledgement after all sample/node accesses
in the block end. Control `Reconcile` can then destroy the replaced generation.
Future stale commands cannot obtain a retired slot pointer from that mailbox.
Rendering faults produce complete admitted silence, reset insert history and
retain the active ownership island for control recovery. `Close` rejects new
publication and requests callback quiescence; active and queued plan ownership
remains retained until the owning host validates exact-epoch native stop/join,
including completion of every in-flight reader and impossible future entry, and
passes that proof to `CompleteShutdown`. A final graph-local silent callback is
unnecessary after this proof; parent lifecycle matching quiescence and detachment
remain mandatory at their owning boundary. `Close`, queue consumption, silence,
or timeout alone never authorize release. Partial startup follows the same
explicit detached cleanup. Runtime destruction itself requires stopped/joined
callback and reconciled transport work; no destructor joins a device.

Contract fixtures use absolute sample tolerance `2e-6` for analytical gain/send
signals and verify canonical order, immutable tap retention, failed preparation,
saturated retry, stale handles/voices, fault silence and guarded lease retirement.
General allocation and deallocation counters cover the actual render call.

[ADR-066](../../adr/066-spatial-provider-and-required-capability.md) is the single
normative owner of spatial provider identity, typed capabilities, profile
resolution, activation preflight, fallback, runtime failure, and observability.
Each output/listener context resolves one `SpatialRenderProfile` to a prepared
provider before callback publication. Buses and voices select modes supported by
that provider; they do not discover providers during rendering.

The profile may resolve the core stereo panner or a custom spatializer:

```cpp
enum class SpatialProcessStatus : std::uint8_t {
    Rendered,
    RenderedSilence,
    Fault,
};

struct SpatialProcessResult {
    SpatialProcessStatus status;
    AudioSpatialFaultCode fault;
};

class IAudioSpatializer {
public:
    virtual SpatialProcessResult ProcessSpatial(
        const VoiceSpatialInput& input,
        VoiceSpatialOutput& output) noexcept = 0;
};
```

This virtual interface is an internal semantic sketch, not the third-party ABI.
External spatial providers use ADR-069's family-specific versioned Audio RT table;
backend-native types and compiler-specific C++ ownership never cross the seam.

The core provides an explicit deterministic stereo provider. Packages may register
HRTF, Ambisonic, platform-native, or middleware spatializers with typed stable IDs,
capabilities, limits, layouts, ABI, owner leases, and real-time declarations.
Spatializer processing consumes prevalidated per-voice spatial input and ADR-063
blocks; it must not query scene, physics, configuration, files, package discovery,
or network from the real-time thread.

`SpatialProcessResult` is a fixed-size allocation-free callback result, not a
general diagnostic object. `Fault` carries a stable bounded code; the callback
overwrites the admitted output range with ADR-063 positive-zero silence and emits
the detailed preallocated fault record owned by ADR-062. Providers never allocate,
format a message, log, or invoke control/host failure handling from `ProcessSpatial`.

A spatializer computes per-voice 3D positioning, such as panning, HRTF, or
object-based spatial rendering. DSP nodes process bus-level signals such as
filters, reverb sends, or ambisonics decoding. A spatializer that needs bus-level
processing may internally use DSP nodes, but its public contract to the mixer is
per-voice positioning.

An optional profile may use core stereo only when its persisted policy explicitly
allows fallback and core satisfies every remaining hard content/layout limit. The
result is a durable observable `ActiveFallback` generation naming the requested
and selected providers and reason. A required missing/incompatible provider or
capability fails activation preflight; it never starts unnoticed with stereo.
Runtime faults follow the same policy through control-owned prepared generation
replacement. The callback emits a bounded fault and compiled silence behavior; it
does not select or instantiate a fallback.

User volume settings are configuration values. Per-frame GUI controls do not
directly edit backend state.

The editor may expose mute, solo, volume, routing, meters, and preview controls.
Only gain, mute, pause, routing, and effect changes are runtime mixer state.
`Solo`, meter visibility, and preview overrides are editor-session/debug state
and must not be serialized as packaged-game mixer behavior unless an explicit
debug profile requests it. Runtime-affecting controls submit mixer graph changes
through the audio frontend; they do not edit backend state directly.

## Effects And DSP Boundary

[AUD-004](https://github.com/HoroCore/horo-engine/issues/561) delivers the
core mixer/DSP baseline for M5 — 1.0. Built-in nodes may use private C++ strategies;
third-party nodes use ADR-069 rather than this illustrative virtual interface.

Core effects are intentionally small and deterministic:

- gain
- low-pass filter
- high-pass filter
- reverb send

Core effects and custom submix effects use the same DSP node contract:

```cpp
class IAudioDSPNode {
public:
    virtual Result<void> Prepare(const AudioDSPContext& context) = 0;
    virtual void Process(AudioBuffer& buffer) = 0;
};
```

`Prepare()` runs outside the real-time callback and may validate descriptors,
allocate fixed buffers, and build immutable processing state. `Process()` runs
on the real-time path and must not allocate, block, log, access files, or invoke
unbounded user callbacks. Nodes that do not declare this contract at graph
build time are rejected by the mixer graph validator.

`HoroEngine::AudioDsp` now supplies `Audio/CoreAudioDSPNode.h` on the prepared
`AudioDSPNode.h` contract: gain, mono/stereo pan, and matched-exponential first-order
low/high-pass filters. Gain and filters preserve all admitted speaker, discrete,
and canonical Ambisonic layouts. Pan explicitly accepts Mono/Stereo speaker inputs
and emits Stereo; it performs equal-power mono pan or stereo balance with unity
center, without inventing multichannel/spatial routing.

Construction owns immutable descriptors on control; preparation binds the declared
bounded aligned host state and selected frame bound. Process/Reset allocate no
storage and never retain block/parameter views. Parameter snapshots carry explicit
linear segments in descriptor order: the first sample advances one ramp step,
zero ramp uses the target immediately, and control supplies the next segment's
start and remaining duration. Filter history survives blocks; reset clears it;
copy/silence bypass freezes it. Exact corresponding-plane in-place processing is
admitted, while partial/cross-plane aliases fail before mutation. Nonfinite input
or output faults clear output/history; finite internal headroom is preserved.

The one-pole coefficient is `exp(-2*pi*cutoff/sampleRate)`; high-pass is the input
minus the matched low-pass. Cutoff admission is 1 Hz through 0.45 times sample
rate. Filters declare a conservative 32-time-constant tail at the minimum cutoff;
the node reports the remaining budget and clears exhausted history, while the
graph owns explicit silent input and tail scheduling. Numerical fixtures use
absolute sample tolerance 2e-6 and steady-state frequency-response tolerance 2e-4.
These baseline primitives do not install a mixer, schedule automation, or deliver
extension/procedural graph execution.

Graph validation runs whenever a mixer graph is built or modified:

- in the editor when a bus graph or effect chain is authored
- at scene load time
- when a package hot-reloads an effect node

Validation is a contract check: the node must advertise whether it allocates,
blocks, or calls user code during `Process()`, and the validator rejects nodes
that do not match the real-time-safe contract. Static verification is preferred
where possible, but the minimum requirement is explicit declaration and
runtime rejection before the node reaches the audio callback.

For AUD-004.14, `ConvolutionReverbNode` copies a same-rate mono impulse of 1–256 finite taps on
control. Direct FIR processing preserves each admitted channel independently and adds zero algorithmic
latency. Leading silence belongs to the response. The final normal nonzero tap index T bounds the tail.
The host supplies T binary32 history samples per channel and one shared scratch window of T plus the
maximum block frames. Preparation rejects insufficient scalar work or storage. Parameter 1 ramps the
wet fraction from 0 to 1. Bypass freezes history. Numeric faults silence the requested block and clear
the tail. This prepared insert performs no asset I/O or sample-rate conversion.

Advanced effects such as convolution reverb, granular synthesis, procedural
node audio, platform-specific spatial audio, and middleware DSP are package or
extension features. The real-time callback may execute prevalidated DSP state,
but it must not allocate, block, or invoke unbounded user code.

[ADR-071](../../adr/071-procedural-audio-graph-ownership.md) is the single
normative owner of procedural graph asset identity, compilation, deterministic
inputs, extension nodes, editor boundaries, runtime limits and retirement. A
procedural graph is a separate compiled sound generator for one voice; it is not a
mixer graph, bus DSP chain, adaptive-music state machine or executable editor
document. The contract is fixed at M0 for compatibility, while implementation and
product delivery remain AUD-013 Post-1.0.

### Procedural Audio Graphs

AST provides stable identity, dependencies, cache, staging and publication under
ADR-064. AudioModel owns stable node/pin/link/parameter/trigger IDs and typed graph
semantics; AudioCook validates an immutable source snapshot and emits a versioned
`CompiledSoundGenerator`. Editor node position, selection, undo state, preview
history and widget IDs are excluded from runtime semantics and cook identity.

`GeneratorKernels.h` provides independent, one-sample voice-local state.
Analytic sine, triangle, saw and square read normalized phase before advancing
by up to half a cycle per frame. Shapes are unfiltered. PCG RXS-M-XS 64/64
takes an explicit seed and stream ID and maps the upper 24 bits to [-1,1).
ADSR advances before emission, skips zero-duration stages and retriggers from
the current level. The sampler consumes one frame from a leased same-rate plane
per call with optional full loop. Plans may share a mono cell across outputs
or instantiate independent nodes. Each kernel declares state, scratch and
per-sample work. No callback view is retained.

`CompiledSoundGenerator::Compile` accepts a schema 1 audio-domain snapshot
and returns a detached plan with canonical little-endian HSNG bytes for
host fingerprinting. An input pin is a stable node ID and ordinal. A node
has one output. Tone consumes a frequency scalar at pin zero. Scale consumes
an audio signal then a scalar. Sum and product require two audio signals.
Control values are finite and frequency intervals stay within Nyquist.
All terminals must reach the ordered mono or stereo outputs. A shared
output cell explicitly duplicates one signal. The lowest ready node ID
wins ties. Each sample dependency pins a clip, digest and same-rate length.
The host supplies resolved resources and owns publication. Unknown revisions
fail admission until explicitly migrated. No earlier authored schema exists.

The baseline graph is an acyclic typed signal/control plan. Its compiler uses
canonical node and link IDs for order, resolves dependencies, constants, layout/
rate adapters and fixed instance/scratch storage, and rejects hidden/unbounded
work. Random/noise nodes consume an explicit instance seed and stable stream ID;
ambient entropy, wall time, thread ID and global random state are forbidden. The
same artifact, format/block schedule, parameters/triggers, seed and resources must
produce the profile's declared deterministic numerical result.

`GeneratorVoicePool` reserves a contiguous window of host voice slots for a
single compiled program. Preparation checks combined work, slot storage,
sample cells and pinned same-rate resource costs before copying PCM and
allocating all instance state. The host resolves current mixer generation
and route and supplies a borrowed `MixerVoiceInput` in the admitted layout.
Start requires a free slot and strictly newer voice generation. Virtual
blocks advance kernel state and emit silence. Restart reuses the initial
seed. Numeric overflow silences the entire block and retires only that
voice. Only rendered blocks enter the mixer. The host detaches callbacks
before destroying the pool on control.

`RenderScheduled` accepts a bounded, pre-resolved span for one voice
generation and one half-open block of local frames. Start and Restart reset
this local frame count. Operations have strictly increasing (frame, compiled
instruction index) keys. The full span must pass identity, range, ordering,
capacity and type checks before any state advances. Binary gates take effect
before the addressed sample. Parameter ramps begin there, reach the target
on the final ramp sample and continue across silent virtual blocks. A later
target starts at the last emitted value. Each frame advances each node once
and each event is consumed once. Compiler revision 2 charges gate state and
event validation. Recompile revision 1 plans for scheduled rendering.

`AudioFrontend::PrepareGeneratorBatch` resolves typed parameter and event
addresses on control against one exact asset revision. It sorts by instruction
index and rejects duplicate or unknown targets before publishing any value.
The host retains the complete batch and stages a reference through the
ordinary scheduled queue. At the matching sample boundary dispatch it to
`GeneratorVoicePool::ApplyBatch` before rendering the next slice. The returned
completion identifies the request, frame and disposition. Return it through
the host's control queue. Request IDs strictly increase for a voice generation,
including across restarts. A stale voice, clock, scope, revision or repeated
request cannot change parameters. Contributions use the same numeric schema.
Rebuild native consumers of the expanded command variant.

AUD-013.9 headless qualification exercises all nine built-in payload types in a stereo plan at 48 kHz.
The generator tests compare canonical bytes across all 63 cyclic node/link ordering pairs and pin the
dyadic signal and signed Q23 noise samples for a 16-frame schedule. Every virtual prefix from zero to
15 frames preserves the audible suffix. Tests cover a replacement prepared while the previous pool
retains a pending ramp, revision and generation fences, replay after restart, and explicit seed changes.
The two-slot workload runs at the admitted operation and memory ceilings. Allocation and free counters
and the participating callback allocation and lock hooks stay clear across measured render operations.
These checks qualify the scalar runtime and detached pool handoff. They do not measure hardware CPU
time or exercise editor publication.

For AUD-013.8 the control owner detaches playback before calling
`GeneratorVoicePool::ProfileOffline`. One reset scratch voice replays a bounded
block at unity gain without events. Wall time determines whether this block ran
longer than its sample duration. Process CPU seconds can include other threads,
can round to zero and are absent if the clock fails or wraps. A second replay
stores each node's signal in topological order to measure that node including
input gathers. These measurements do not sum to the render time. Temporary
history holds at most 256 × 16,384 floats on control. Neither pass advances live
voices. The report includes active and prepared slot counts and per-voice
charges. Admission still uses deterministic work and memory limits. Optional
failure details identify the asset and revision, the limiting dimension, the
charge and the ceiling. Node-level failures also identify the first instruction
to exceed that ceiling. Event reserves and aggregate pool limits apply to the
whole graph.

Audio control prepares each generator instance outside the callback, pins its
asset/provider generation, admits declared state/scratch/work/latency/tail/event
and voice costs, then publishes it through the ordinary voice boundary. The
callback writes the prepared generator into a borrowed ADR-063 output block and
continues through normal voice gain, pitch, spatialization and ADR-065 bus routing.
It cannot compile, allocate, perform I/O, discover services or mutate topology.

Parameters and triggers use stable typed IDs and the normal generation-tagged,
sample-boundary AudioFrontend scheduling path. Gameplay or an adaptive-music
package may push values and create a generator voice, but the graph cannot read
gameplay/ECS state, choose music transitions, schedule other voices or own a
clock. It may receive admitted music phase/sample evidence only as an explicit
typed input under ADR-068.

Extension nodes use the closed versioned `audio.generator.node` family layered on
ADR-069. Native callback code must satisfy the Audio RT ABI, trust, resource limit,
fault and lease contracts; a generic extension callback or scripting/editor object
cannot execute in the callback. A generator cannot create buses, sends, returns or
effects, and a mixer DSP capability does not implicitly grant generator-node use.

The Editor owns graph document lifecycle, node presentation, commands, undo/redo,
localized diagnostics and preview controls. Audio owns schema validation,
compilation, runtime admission and faults. Preview compiles a revision-pinned
candidate and instantiates it through the same AudioFrontend/voice/mixer path used
by packaged games; stale results are discarded when the document revision changes.

AUD-013.7 provides `SoundGeneratorDocument` in the full headless
`HoroEngine::EditorAudioAuthoring` target. The owner copies an admitted source,
orders node and link records by stable ID and preserves speaker order. A
transaction may insert, replace or remove nodes and links and reassign existing
output channels. The 64-command bound applies before candidate construction.
Every edit, undo and redo must compile as a complete candidate under the
original profile before a new revision becomes visible. History retains up to
64 semantic transactions within 1 MiB. A preview captures an immutable compiled
program for the exact document instance and revision. Existing voices keep their
program while the host prepares a replacement through the normal voice path.
The document never calls the callback or stores a device handle.

### Accessibility mix and cue timing

`PrepareAccessibilityMix` builds an optional post-master mono matrix and one
snapshot for the host's music, effects and dialogue faders. The host resolves
the complete snapshot with `PrepareMixerSnapshot` before it publishes either
change. Dialogue clarity attenuates competing buses without raising dialogue
gain. Reduced and night range require a dedicated master compressor with
the core threshold and ratio parameters. A full-range request restores unity
ratio on that insert. Existing hosts retain their output path by default.

`ObserveAudioCueStart` retains the semantic producer's session-qualified
`CaptionCueId` and the observed sample clock. The host correlates that clock
to simulation ticks. Caption eligibility, settings and presentation stay with
their respective semantic and accessibility owners, including during mute,
missing device or failed playback.

### Bus Sidechain And Auto-Ducking

A host opts into automatic ducking by returning a `SidechainDuckNode` and
`MixerDSPStrategy::sidechainSource` from its insert factory. The source bus
must have the same layout as the target. Its post-fader tap feeds a required
second input on the insert. This dependency counts toward fan limits and
participates in cycle detection and execution order without adding a mix send.

For each frame the node compares the largest absolute detector sample across
channels with its threshold. Attack and release smooth one linked linear gain
on the target. Both detection and gain run in the callback on the current
block, including when automation renders one frame at a time. Bypass freezes
the envelope and reset restores unity. Manual mix changes remain available
through snapshots.

## Voice Model

Persistent resident playback uses an explicit host-admitted
`AudioRepeatedPlaybackConfig::hostContext`. A KeepAlive request's voice and
scheduled command scope belong to that context from admission; its producer lane
remains tied to the source scene. Source unload closes the lane, while host
retirement cancels the retained playback and pending starts. No callback resource
is transferred during unload. Missing host opt-in rejects the request. See the
[voice qualification and migration ledger](audio-voice-qualification.md) for the
additive configuration contract and validation status.

### Dialogue playback and interruption

`AudioDialogueLane` in HoroAudioVoiceRender uses one active line and one
explicitly queued successor. The host resolves the clip, locale and catalog
revisions, prepares its Ready voice and retains ownership through retirement.
Start decisions provide the route for normal voice publication and a start
command. The configured Voice bus can drive the existing post-fader ducking
sidechain. An interrupt requires strictly higher priority and an interruptible,
stealable active voice. A stop never transfers its reservation. Promotion
requires terminal evidence and a fresh successful physical admission. The host
retries returned commands on queue pressure and cancels abandoned work.
Actual starts, ordered phonemes and terminal observations carry the producer's
cue ID and sample clock. Semantic caption delivery stays independent. No
serialized format or existing command layout changes.

`AudioLocalizedVoiceTiming` in HoroAudioVoiceRender binds the resolved asset
and locale/content revisions to one prepared dialogue line. The host supplies
up to 32 ordered markers with existing semantic cue IDs and projects each
confirmed start or phoneme observation onto its simulation tick. The handoff
returns bounded `CaptionTimingObservation` values and optional numeric visual
cue hooks. It reports skipped markers and discards stale or duplicate evidence.
Terminal reconciliation closes the track even before playback starts. Caption
delivery remains independent of playback, mute and the existing dialogue
clarity controls. No command, asset or caption transport layout changes.

### AUD-003.8 immutable callback voice state

`HoroEngine::AudioVoiceRender` owns the host-composed `AudioVoiceRenderRuntime`
boundary over AudioPlayback and AudioMixer. Control captures source/listener
values and resolves the bus against an immutable mixer generation; the callback
retains only numeric targets, identities, prepared processing storage and owned
PCM/stream access. Neither lane discovers a scene, asset provider or backend.

Two bounded slots retain one current and at most one pending state. The ordinary
FIFO carries `AudioPublishVoiceStateCommand`; complete route/state generations
never coalesce. Existing adjacent unpublished gain commands remain coalescible,
without crossing voice controls, unload/reset or resource-lifetime barriers.
The callback returns an exact graph-generation mixer input. Control may reclaim
replaced state only after its publication decision and completed-block evidence
following the mixer's last sample access, not after command consumption.

Resident playback copies its PCM before publication. Streaming owns a sole
retirement-pinned render port and retains the service; attempted retirement while
pinned rejects without freeing its ring. Conversion keeps unconsumed PCM and
renders bounded silence on starvation. Port release, processing destruction and
worker cancellation remain on detached control after native callback stop/join.
Shared pins do not permit concurrent mutation of the canonical voice registry.
See [the adoption guide](../../guides/audio-voice-render-state-migration.md) for
host dispatcher ordering, explicit budgets and affected public consumers.

### AUD-003.3 resident playback controls

`HoroEngine::AudioPlayback` owns `AudioVoicePlayback`, the resident PCM execution
path over the canonical `AudioVoiceStateMachine` and `AudioResampler`. Control
copies admitted decoded planar PCM into owned storage, reserves DSP/history and
coefficient banks, and acquires one canonical voice handle in Ready state. It
then transfers the registry and playback owners together to the exclusive render
lane at a quiescent boundary. This introduces no concurrent registry access:
callback validation/transitions use fixed static error descriptors, while general
`Result` diagnostics, admission, release, moves and destruction stay on detached
control. The callback produces voice-state facts; control still owns runtime,
device, scene and operation reconciliation under ADR-062.

`AudioVoiceControlRequest` is an AudioApi-owned value carried by the ordinary
AudioCommands staging/SPSC/scheduled-batch path. Stop and Cancel reserve critical
capacity; controls never coalesce or bypass FIFO order. A render-core composition
validates the published epoch/context, resolves the retained playback owner, and
calls Apply at the admitted sample/buffer boundary. The existing start/stop values
remain valid and map to the corresponding typed operation. Controls do not select
a device, find an asset, or call a scene. Null and interactive backends use the
same retained render-port composition; the Null integration test executes actual
PCM and controls through the production SPSC buffer.

| Control | Preconditions and committed behavior |
|---|---|
| Start | Ready only; passes Scheduled to Playing at the admitted boundary, retaining the current cursor. Terminal voices require a new generation. |
| Pause | Playing only; fades the held last output to zero, then enters Paused. Cursor, resampler fraction, look-ahead and history remain frozen. |
| Resume | Paused only; returns Playing and fades new PCM from zero, preserving fractional position/history. |
| Stop | Ready, Playing or Paused; enters Stopping and then Stopped, discarding DSP tail. Overrides a pending discontinuity using the current held amplitude. |
| Seek | Ready, Playing or Paused; source integer frame in `[0, sourceFrames]`, or strictly below enabled loop end. After fade-out, commits the target and resets history, look-ahead, end marker and fractional phase. |
| SetLoop | Same states; disabled intervals have zero endpoints, enabled intervals satisfy `begin < end <= sourceFrames`. After fade-out, resets DSP; a cursor at/after the new end moves to begin. |
| Pitch | A fresh ClipToMix resampler is prepared off-callback with the same input/output rates, channels, quality and block bound. At the boundary SwapPitch exchanges retained banks without freeing, then performs the seek-style reset at the integer cursor. Control retires the old bank after acknowledgement/detachment. |
| Playback speed | Unity is a no-op in a controllable state. Every other value, including non-finite/negative/zero, returns `audio.operation.unsupported`: no live time-stretch provider is enabled. The [offline stretch provider](../../guides/audio-offline-time-stretch.md) operates only on complete clips. |
| Cancel | Any nonterminal voice; publishes Cancelled immediately, suppresses queued ramps and retains memory until detached control reclamation. |

Every ramp has an explicit positive output-frame length of at most 16,384 frames.
Start/resume and post-reset fade-in use gains `1/N ... 1`. Discontinuity fade-out
holds the last actual output sample with gains `(N-1)/N ... 0`; it does not consume
old PCM or advance time. Seek/loop targets commit only at the zero sample. Pitch
exchanges its prepared converter immediately but processes no new PCM until that
zero boundary. Ready/Paused resets commit immediately because they emit silence.
Other controls during a pending fade fail transactionally except Stop/Cancel.
Zero-length render calls advance neither ramps nor PCM. Malformed buffers leave
output and state untouched; inactive/paused/terminal output is positive-zero
silence. Rejected handles and controls allocate nothing and change no state.

At neutral pitch, resident playback, streamed voices and conversion use separate instances of
the same build-only rate clock. A virtual voice retains its logical remainder
across realization. A discontinuous seek resets it alongside the converter.
During a stream pitch ramp the cursor follows the actual displacement reported
by the converter. A return to neutral pitch preserves that fractional position.

The audible cursor separates a bounded integer source frame and `[0,1)` fraction
from decoder/resampler look-ahead consumption. Each emitted PCM frame advances by
the admitted input/output-rate ratio times pitch. Loop intervals are exclusive at
end, permit an intro before begin, and wrap modulo interval length, including
multiple wraps at high pitch. The resampler receives continuously wrapped PCM
without an end marker or history reset. Discontinuous seek/loop/pitch resets
discard fractional phase intentionally. Non-looping EOF clamps the audible cursor
at sourceFrames while the existing resampler drains its bounded finite tail; only
then does the canonical voice become Finished. Empty/end-seek voices finish without
PCM. Render exposes a terminal fact once; the registry retains its exact disposition
until detached control reconciles and releases it. Shutdown/cancellation already
committed in the registry is observed without generating a second terminal state.

Preparation admits copied PCM plus fixed owner/scratch bytes separately from the
resampler's history/work and coefficient reservations. Render is bounded by the
plan's channels, taps and output limit: one output frame uses at most
`taps/2 + 66` demand-driven one-frame resampler calls, with prealigned source/output
scratch. There are no allocations, frees, locks, callback waits, I/O or ordinary
logs. This conservative scalar composition has no measured aggregate deadline
qualification; hosts must budget its buffer validation, feed and ramp costs in
addition to sample products before admitting a device voice workload. It does not
implement streaming fills/underruns, mixer routing or spatialization
or an application audio service; those retain their declared owning tickets.

This is an additive execution contract. Existing registry callers keep their
control-only APIs; hosts opting into playback link AudioPlayback and keep its
borrowed canonical registry alive through detachment and terminal reconciliation.
The new AudioCommandPayload alternative requires exhaustive visitors to handle
AudioVoiceControlRequest; in-tree normalization covers it. The generated Api,
Dsp, Commands and Playback public-header consumers enforce each staged boundary.

### AUD-003.6 virtual cursor execution and realization

`StartVirtual`, `Virtualize` and `Realize` extend the existing typed voice-control
vocabulary. They use the same FIFO records and retained scheduled batches as
Start/Stop; the host dispatcher applies them at the admitted buffer/sample
boundary. They do not select voices, reserve physical capacity or override the
AUD-003.5 evaluator. Control must first admit a logical voice, release its physical
reservation when virtualizing, and acquire capacity before dispatching Realize.
Counted-instance and cooldown constraints still apply to virtual admission.

Resident virtual execution emits positive-zero silence without feeding PCM to a
resampler. One admitted output frame advances logical source time by the prepared
rate ratio times pitch. Exclusive-end loops retain intro and fractional phase,
including multiple wraps. Pause freezes this cursor; Resume retains the virtual
mode. Seek/SetLoop and supported restart operations retain their existing typed
validation; virtual discontinuities commit immediately without an audible ramp.
Nonlooping virtual EOF clamps at the source end and publishes Finished exactly
once, with no physical filter tail. Cancel/Stop retain canonical dispositions and
defer storage reclamation to detached control as before.

Realization resets physical conversion/history at the integer logical cursor,
retaining its fractional logical phase. The first physical sample's phase may
differ by strictly less than one source frame; this is the declared realization
tolerance, not a sample-exact resampler-history reconstruction. Subsequent emitted
frames advance the logical cursor using actual converter step accumulation,
excluding decoder look-ahead. Virtual time uses the current prepared target pitch;
there is no hidden silence-processing DSP ramp. No physical reservation is created
by either playback owner.

Stream virtualization requires the admitted decoder to be seekable; nonseekable
streams reject it transactionally and retain normal physical playback. Virtual
idle suspends future worker fills, without cancelling or reclaiming an already
running bounded fill. No callback performs source open, seek, decode or I/O. On
Realize, the sole retained render port publishes one position/loop request after
ending ring reads. The serialized fill worker seeks, resets the ring publication,
and acknowledges through lock-free SC atomics. The private `AudioStreamTransport`
groups ring publication/consumption and position/loop/fill-admission mailboxes as
one callback/worker handoff. Grouping
does not change atomic types, initial values, SC ordering or stop/join ownership.
Until acknowledgement and buffered PCM, the voice remains Virtual and advances
its cursor in preparation silence,
not recorded as a physical underrun. Bounded ring discard catches up elapsed
virtual frames; a larger lag requests a fresh current position rather than an
unbounded callback decode/scan. Worker loops cap each decode at the exclusive end
and seek to begin while retaining the same decoder/package lease.

Control must continue Pump and reconcile worker failure/cancellation through the
existing stream snapshot, issuing Stop when execution cannot continue. A stopped
port is observed without reading PCM and publishes canonical cancellation once.
Pending position work, virtual silence and terminal facts do not prove callback
detachment or authorize ring/decoder/lease retirement. Existing Close, stop/join,
CompleteShutdown and service Retire ordering remains mandatory.

Migration: the three controls append enum values without renumbering existing
operations; exhaustive visitors must recognize them. `AudioVoiceCursor::frame`
is now 64-bit to represent admitted stream lengths independently of 32-bit seek
and loop intent. `AudioResamplerProgress::sourceAdvance` reports emitted source
steps, not consumed look-ahead. Rebuild native Api/Dsp/Commands/Playback/VoiceRender
consumers for these public layout changes; there is no serialized media change.
The port's new positioning/suspension queries are sole-consumer operations, not
additional service ownership or multi-reader permission. Existing physical-only
ports retain their default fill behavior. Public headers remain owned by their
existing targets; the new stream execution source is private to AudioVoiceRender.

A voice represents one active playback instance with:

- clip, stream, or prepared sound-generator handle
- playback state and cursor
- gain and pitch
- loop policy
- spatial parameters
- bus destination
- priority and virtualization policy

Voice limits are explicit. When capacity is reached, the frontend applies the
configured reject, replace, or virtualize policy deterministically.

Voice priority and virtualization are core features. A low-priority distant SFX
may be virtualized or rejected before a high-priority UI or voice line. Policy
decisions are observable through metrics.

### Scoped concurrency eligibility

`AudioConcurrencyGroup` in `HoroAudioApi` owns the authored group identity,
global/emitter/owner scope, instance ceiling and sample-frame retrigger window.
Zero ceiling is unlimited; zero window disables cooldown. Group scope is shared
by every source using that group. `AudioConcurrencyPolicy` on a sound remains
its source-local admission action/ceiling; the admission layer must evaluate all
applicable constraints rather than silently override an authored group.

`MakeAudioConcurrencyKey` partitions buckets by runtime generation and, for
scoped groups, the complete generation-safe emitter or playback-owner handle.
Unused dimensions are canonicalized away. Names, addresses and scene entity
indices are not identities. The Audio control owner assigns these handles and
owns the group registry and bucket projections; no native backend participates.

`EvaluateAudioConcurrency` is a linear, read-only eligibility primitive with no
allocation for valid inputs. Typed malformed-input errors are control-thread work. The control owner supplies the complete bucket as unique voice
snapshots in strictly increasing handle order, bounded by `MaximumAudioVoiceSlots`.
Created, Ready, Scheduled, Playing and Stopping reserve an instance. Paused and
Virtual count by default and can each be excluded explicitly. Terminal voices
never count, even before slot release. Invalid states, terminal reasons, duplicate
or unsorted records, foreign runtimes and wrong buckets fail with typed errors.
The registry remains authoritative for handle liveness; callers must refresh the
projection after transitions and cannot reuse an old snapshot for a new admission.

Cooldown measures elapsed sample frames since the last **successful** admission
in the exact bucket, including after that voice finishes. Boundary equality is
eligible; checked subtraction avoids timestamp overflow. A non-reused timeline
token changes whenever the underlying sample clock resets or becomes discontinuous.
Mismatched tokens and future history fail explicitly. Paused sample time does not
advance cooldown. Runtime, emitter and owner retirement discard their buckets;
shutdown stops admission before projections are released.

The control owner serializes evaluation, voice admission and projection updates.
It records a successful reservation and its sample time before evaluating the
next request; rejection or failed reservation never moves the retrigger window.
Identical projections, sample times and request order therefore yield identical
eligibility. Instance-limit and cooldown evidence are both retained, with the
instance-limit reason taking precedence. This contract does not choose a stealing
victim, change voice state, or implement one-shot variation; those are admission
and playback policy responsibilities.

## 2D And 3D Playback

Audio sources support two spatial modes:

| Mode | Behavior |
|---|---|
| 2D | No spatial attenuation; routed directly to the selected bus. |
| 3D | Uses source/listener transforms, distance attenuation, and panning. |

Core 3D audio provides:

- distance attenuation
- panning through the preflight-resolved spatial provider and output layout
- optional per-source doppler pitch shift
- configurable min/max distance and rolloff curve

Scene extraction provides either explicit velocity or previous/current
transforms for sources and listeners. The audio runtime does not query physics
state directly from the real-time path.

Doppler is core because the required source/listener velocity data already
exists in scene extraction and the calculation is deterministic. It is controlled
by `AudioSourceComponent::enableDoppler` so projects that do not need it pay no
per-source policy cost. HRTF, Ambisonic/object and platform-specific spatializers
remain optional providers behind the 1.0 ADR-066 contract. Basic raycast occlusion,
acoustic-material contribution, zones and environment sends are the AUD-006 M5 —
1.0 environmental baseline; rooms/portals, diffraction, baked/geometric
propagation and advanced reflections are AUD-014 Post-1.0.

### Core stereo processing

`CoreStereoSpatialRenderer.h` belongs exclusively to `HoroAudioDsp`; it consumes
`HoroAudioApi`'s copied spatial snapshots without reversing the RuntimeScene
extraction dependency. Hosts prepare one processor per source/selected-listener
pair and transfer updates at an exclusive quiescent boundary. Listener weighting,
voice lifecycle, loop feeding, provider/profile resolution and bus accumulation
remain host responsibilities. The processor provides real streaming mono/stereo
PCM-to-stereo output; it does not select or register a backend/provider.

Control-side `PrepareAudioStereoSpatialTarget` computes an inspectable matrix and
pitch. Distances are metres; linear, inverse and inverse-square curves normalize
to unity at the positive minimum and zero at the greater maximum, with clamping
outside. Source cones use negative-Z forward and full apex angles, interpolating
linearly between inner unity gain and outer gain. Coincident sources center and
ignore cone/Doppler direction. Panning projects the normalized listener-to-source
vector onto listener-local +X and uses equal-power mono gains. Stereo width
positions left/right sub-sources on either side of that pan; width zero folds to
mono with half-amplitude channel contributions, width one preserves centered
stereo. Spread reduces both sub-source directions toward center. Listener weights
are applied by the owning output mix, not twice inside each source processor.

Doppler uses `(c + listenerRadialVelocity)/(c + sourceRadialVelocity)`. Scaled radial
velocities clamp to +/-90 percent of speed of sound, and authored pitch times
Doppler clamps to [0.125,8]. Discontinuous motion, changed teleport revisions or
new complete source/listener identities suppress Doppler. Teleports immediately
restore authored pitch; gains/panning retain the admitted output-sample ramp.
Changed identities reset stream history and initialize gains immediately. Ordinary
updates preserve phase/history and ramp pitch and matrix by produced samples;
starvation and zero-capacity calls do not advance smoothing.

The explicit baseline uses `AudioResamplerQuality::Linear`, including source-to-mix
rate conversion exactly once. `AudioResampler::SetLinearPitch` changes only Linear
ClipToMix plans, preserves fractional history, rejects invalid rate/pitch products
transactionally and resets to the admitted descriptor pitch on Reset. This mode
is unfiltered and makes no anti-aliasing promise. Sinc plans retain their existing
prepared-coefficient pitch contract; device converters cannot apply voice pitch.
Processing performs bounded work with prepared storage, copies no caller spans,
reports exact consumed/produced counts and retains the existing bounded EOF tail.

Migration is additive: existing spatial frames, scene/sound schemas, playback
owners and Sinc callers retain their contracts. Hosts opting into core stereo
provide explicit distance/cone/spread/width policy, reserve coefficients at Create,
retain unconsumed input/end markers, route output to their normal stereo bus and
stop applying pitch/rate conversion a second time. No persisted defaults are
silently changed. The new header is covered by the DSP public consumer target.
Reference scenes verify attenuation, listener rotation, cone transitions, rendered
spread/width, actual Doppler PCM, teleport limits, block partition invariance,
malformed-input rejection, bounded EOF and callback allocation/free counts.

### Binaural voice filtering

`HrtfBank` copies a supplied, revisioned grid of causal ear responses on
control. Measurements include arrival delays. Profile selection, personalization
and conversion to the mix rate precede preparation. No catalog is bundled.
`HrtfVoice` renders mono to stereo at this rate and uses bilinear angular
interpolation with a periodic azimuth seam. Each movement ramps from the
current filter over the admitted frame count, including mid-ramp changes.
Compact and full tiers accept up to 32 and 128 taps respectively. Neither tier
truncates filters. Coefficients, per-voice bytes and filter products have
separate budgets. Drain with one fewer silent frame than the grid tap count.
An unavailable optional provider can use the existing core stereo fallback
only if stereo panning satisfies the requested capability. A hard binaural
requirement fails admission in that case.

`SpatialObjectPlan::Preflight` binds up to 128 mono voices to a verified
provider, device epoch and capability revision. Mandatory objects rank first,
then higher priority and lower stable voice slot. Insufficient mandatory capacity
rejects the generation. Only explicitly optional stereo-panning voices can fall
back through the ordinary static bed. Projection validates the speaker bed and
moving signals each block, returning borrowed Horo PCM, listener-relative metres
and logical slot order. Device or capability changes invalidate the packet and
require a fresh preflight. The private test endpoint simulates this contract.
Platform object support remains subject to native provider qualification.

`AudioSpatialProviderRegistry` binds a trusted output epoch and prepares
first-party HRTF or explicitly compatible core stereo plus required acoustic
capabilities before publication. Generation, epoch or requirement failures
preserve the previous binding. Control issues voice and job pins, closes
admission with `Remove`, detaches voices and joins jobs before retrying
`Pending`. Revocation rejects new blocks without touching output. The host
silences rejected output. External module loading and service queries remain
outside the callback.

### First-order Ambisonic decoding

`HoroAudioDsp` accepts explicit ACN/SN3D W,Y,Z,X fields through
`AmbisonicDecoder.h`. Front, left and up map to scene −Z, −X and +Y.
Update orientation on the quiescent owner. Mono carries W. Stereo, 5.1 and
7.1 use horizontal cardioids by speaker role and silent LFE. Binaural output
requires copied ear coefficients at the processing rate, with 1–128 causal
taps per channel and ear. Drain with one fewer silent frame than the tap
count. Other orders, FuMa and N3D require explicit upstream conversion.

### Spatial scene extraction and listener policy

`HoroAudioSceneModel` owns `AudioSpatialModel.h`, sound references and their
authored validation. Scene documents can use these values independently of audio
device and stream APIs. Existing `HoroAudioApi` consumers retain access to the
same data contracts. `HoroAudioSceneExtraction` owns `AudioSceneExtraction.h`
and reads `HoroRuntimeSceneCore` through its scene view. Scene targets use the
audio value contract for authored validation. Consumers that capture spatial
frames link `HoroEngine::AudioSceneExtraction`.

Build `HoroAudioSceneExtractionTests` to verify spatial capture and its
allocation contract independently. Windows PR validation also selects
`HoroRuntimeSceneCellPayloadTests` for extraction changes to exercise
streamed scene lifecycle integration.

An `AudioListenerComponent` is typed authored RuntimeScene data; it does not
implicitly activate a camera, audio device or backend. Editor listener authoring
remains the AUD-009 authoring surface. Existing source documents and sound schemas
retain their representation; the listener addition is an additive runtime contract.

The exclusive control owner calls `AudioSceneExtractor::Capture` with a current
Scene view, an Audio-owned scene context, a strictly increasing sequence and a
finite positive update interval. RuntimeScene entities, local transforms and
parent links are read only during extraction. The returned value owns source
references/playback defaults and listener/motion data; it contains no ECS reference,
borrowed component, provider or native object. The host transfers the frame at an
explicit quiescent ownership boundary and the callback consumes it as immutable
values. No concurrent publication, automatic backend activation or AudioFrontend
ownership is implied.

Positions include all parent transforms and scale. Orientations compose normalized
proper rotations, deliberately excluding scale/reflection/shear. Velocity is metres
per second, supplied explicitly in world space or derived from successive world
positions. First samples, changed context/entity generation, changed per-object
discontinuity revisions and global discontinuities set previous equal to current
and velocity to zero. The host marks teleport, tracking loss, reparenting or authority
replacement with a changed revision (or the global flag for an affected hierarchy).
History retains unselected listeners, and disabled/destroyed objects are removed.
Scene replacement requires a fresh non-reused Audio scene-context generation.

Listener selection is explicit. `Primary` selects highest priority, breaking ties
by the lowest complete spatial identity. `PerView` makes the same choice independently
for each exact view and orders results by view; global view 0 never becomes an
implicit fallback. `WeightedAll` retains every enabled authored listener in identity
order. Selected weights are normalized; an empty set remains explicitly empty.
Authored views are 0..16 and weights must be finite and positive.

Capture is bounded to 256 sources, 16 authored listeners before selection, 4096
Scene slots, 64 ancestor nodes per object and 272 unique motion overrides. Valid
capture performs no heap allocation or I/O. Rejected stale, malformed or over-capacity
input leaves sequence and history unchanged. Shutdown permanently closes the owner.
The new headers have single target ownership and generated consumer coverage; no
public repository-wide include path is introduced.

### Occlusion Provider Interface

`AudioAcousticMaterialTable` binds optional Audio contributions to the world
material UUID and host-resolved generation. The 44-byte ACM record contains the
three signature bytes, version byte 1, the 16-byte UUID and six little-endian
uint16 absorption/transmission pairs at 125, 250, 500, 1000, 2000 and 4000 Hz.
Each pair totals at most 10,000 basis points of incident energy. The remainder
is reflected. An omitted contribution defaults to full transmission and zero
absorption. Preparation validates the entry budget, payloads and unique UUIDs
on control. The host resolves the material type and pins the table during
queries. Providers copy bands off callback without allocation and discard
invalid or stale generations. The record excludes Physics state and generations.

`AudioRaycastOcclusion` provides the single-segment baseline on a non-rendering
control owner. The acoustic ledger selects candidates by priority and budget.
The host invokes `QueryPhysics` once during its approved query phase. Coincident
endpoints are clear. On the next control update, missing or mismatched responses
expire and follow the configured hold and neutral fallback. The adapter exposes
a smoothed linear gain and the last accepted material reference for control
extraction. A new source or listener generation cannot inherit the prior hit.

Occlusion, obstruction, and diffraction are not computed by the audio runtime.
Packages may provide an occlusion service that runs during scene extraction or a
non-real-time audio update phase:

```cpp
struct AudioOcclusionQuery {
    Vec3 sourcePos;
    Vec3 listenerPos;
    AudioOcclusionHandle outHandle;
};

class IAudioOcclusionProvider {
public:
    virtual void RequestOcclusion(std::span<AudioOcclusionQuery> queries) = 0;
};
```

The interface is an internal semantic sketch. Package providers use their typed
ADR-069 acoustic capability and may not expose Physics/native types through Audio.

`AudioAcousticQuery.h` is the implemented AUD-006.1 **control-side contract**,
not an implementation of the sketch's virtual callback. The host first admits a
versioned, bounded capability declaration, binds generation-safe source handles,
and prepares one typed query per source at a permitted control-update cadence.
It dispatches queries to a selected provider only during scene extraction or a
non-real-time audio update, never from `RenderPort` or an audio callback. Provider
results carry the exact query, provider generation, source and listener identity,
feature, and a terminal value or typed failure. The fixed-capacity ledger rejects
malformed, late, duplicate, retired-source, reused-slot, and superseded-provider
results before any numeric value can be staged as an ordinary bounded audio
command. It retains the highest retired source generation; no same-generation
rebinding is allowed. The result's smoothing hint comes from the admitted query,
not from untrusted provider output. The ledger is single-control-owner state and
has no provider function pointer, callback access, Physics dependency, or native
API types.

For environmental diagnostics, `Current` copies the accepted ray, hit and age
in control updates. Neutral recovery clears the segment and reports the cause.
Expired targets cannot deepen an obstruction during skipped ticks. Recovery can
shorten an existing clear ramp. The optional `AudioZoneReport` publishes layer
order, ancestor-limited coverage and resolved send and filter targets only on
successful preparation. Compare targets with the corresponding live automation
values to inspect smoothing. Keep observations scoped to their scene and graph.

The headless qualification scene uses 25% energy transmission in every band to
select 0.5 blocked amplitude gain. It exercises missing and late queries, three
synchronized lanes, stereo continuity before the first delayed reflection,
callback allocation counters, scene unload and generation reuse.

`PrepareAudioZoneTransition` in HoroAudioCommands consumes up to 64 exact shape
and subject observations sampled together this update or the previous one.
Exterior coverage falls linearly and is capped by all ancestors. Layers blend
by increasing priority and depth, then decreasing stable ID. A single exact-frame
batch carries up to 16 dedicated send or filter ramps and restores binding
initial values on exit. The host retains the batch for atomic
`AudioParameterAutomation::ApplyBatch` dispatch. Geometry queries and scene
component authoring remain external.

`CompileEnvironmentReverb` admits a post-fader send from a dedicated source mix
ending in a unity-Q low pass to a wet-only `AlgorithmicReverbNode` return.
Bind both controls to the plan and automation engine before publication.
`EnvironmentReverb::Prepare` maps outdoor, indoor and underwater regions to
0, 0.35 and 0.65 linear sends. Listener regions additionally restore the
authored cutoff or cap it at 900 Hz underwater. A ledger-approved
`EnvironmentSend` for the same source and listener slots and generations
fills remaining send headroom. The host checks live identities, selects the
sample duration and dispatches `ApplyBatch` at the exact boundary.
`RenderAutomated` applies both lanes in the existing mixer and preserves the
delayed tail on exit.

The AUD-014.7 headless qualification scene combines a cooked one-room probe,
a two-room portal and a synthetic single-edge diffraction response. It checks
in-flight room edits, a dynamic blocker, insufficient delay budgets and missed
or late results. At 48 kHz, the 1 ms arrival fits 4096 renderer bytes, 160/192
scalar work units per frame and 49/540 tail frames for Broadband/ThreeBand.
Stereo decode and automated direct and wet buses bound adjacent sample changes
to 1/128 for a constant 1/8 source, including provider loss. The checks cover
Audio payloads and the reference scene. Platform package loading, physical
diffraction accuracy, CPU timing on target devices and listening remain external.

`AcousticReflectionRenderer` copies the validated AUD-014.3 path prefix on
control for one source and listener epoch. Mono wet-only input produces a
listener-local first-order ACN/SN3D field (W, Y, Z, X) for an identity-orientation
decoder or matching provider. Mix the direct voice separately. Fractional taps
interpolate linearly. Early and late gains are independent. Late directionality
ranges from W only to full projection. Broadband uses middle-band amplitude.
ThreeBand splits complementary pressure at 250 Hz and the lower of 4 kHz or
0.45 times the sample rate. Admission checks frames, storage, work and tail
without dropping paths. The renderer needs no caller scratch and adds no
algorithmic latency. Drain with silence for at most the longest delay rounded
up to a frame plus sixteen low crossover time constants for shaped spectra.
Reset invalidates history in constant time. The host owns epoch publication and
decoder admission.

`AudioRoomTopology` owns one scene slot on control. A strictly newer full
revision validates up to 32 rooms and 128 bidirectional portals before replacing
the current model. Openness times transmission, both in basis points, gives
direct energy. A bounded max-product pass in stable room order selects the
strongest path without summing reflections. Source and listener membership
resolve by highest priority then lowest room ID. Outside is distinct from a
disconnected pair. Resolve on control and send only copied facts to providers.
Recheck `IsCurrent` on return and retire the scene on unload.

`BakeAudioAcoustics` emits a versioned little-endian HACB artifact for up to
256 axis-aligned regions. Each region references one room and six optional
surface materials. The center probe stores integer microsecond first-reflection
delays and six bands of reflected energy per face. Control validates live
material generations and hashes persistent IDs, millimetre bounds, resolved
coefficients, solver settings and provider and platform versions. Canonical
ordering and per-region SHA-256 keys support byte-identical incremental builds
independent of input order and runtime generations. Validation and probe reads
require a trusted digest and matching provider, version and platform. The host
owns geometry extraction and cache persistence.

`AudioAcousticGeometry` reconciles a complete set of host-resolved dependencies
against a room revision and provider generation. Increment the geometry revision
even across unload. Include affected neighbours in changed bake identities.
Unchanged regions retain their leases and pending tickets. Invalid edits close
admission and removal releases resources. Each installation checks the exact
artifact and region. The host pairs the prepared resource with its verified
bytes. Dynamic blockers and pending bakes allow only fresh direct occlusion.
Project each joined response before `AdvanceAudioAcousticPaths` to cancel stale
values and arrivals. Recheck `IsCurrent` before staging, discard prior paths on
invalidation, retire on unload and retain dispatch pins until work has joined.

`AudioAcousticQueryLedger::Advance` adds an opt-in batch policy. Choose the
scalar contract or batch updates for a ledger's lifetime. Each control update
settles results from the preceding update and releases expired requests before
dispatch. Candidates compete by priority, oldest issue time and source slot.
The stricter provider or profile cadence applies. The control report identifies
budget drops, missed deadlines, value ages and one-shot neutral ramps. The host
owns provider selection, physics-backed queries and staging of ramps through
ordinary audio commands.

The 1.0 baseline ships a null/reference provider plus a qualified basic physics-
backed raycast provider. It may raycast outside the real-time callback, then feed
the result back at most one game frame later as ramped gain, filter, or send
parameters. Rooms, portals and diffraction are not part of this provider baseline.
Missing a deadline is a provider bug: the runtime applies the last known valid result
ramped toward a documented safe fallback and emits a staleness metric. The audio
callback never performs raycasts or scene queries.

Observable occlusion/zone metrics:

```text
audio.occlusion.stale_value_age_ms     // age of the last applied occlusion result
audio.occlusion.deadline_miss_count    // deadline misses since startup
audio.occlusion.active_query_count     // queries pending off-thread
```

## Parameter Automation, Fades, And Snapshots

Audio parameter changes may be immediate, timestamped, or ramped. Gain, pitch,
filter cutoff, send level, and bus gain changes should use buffer-boundary-safe
or sample-safe ramps to avoid clicks and pops.

```text
SetBusGain(Music, -6 dB, fade = 250 ms)
SetVoicePitch(voice, 0.8, fade = 100 ms)
SetLowPassCutoff(SFX, 1200 Hz, fade = 500 ms)
```

### AUD-004.8 bounded parameter automation

`HoroEngine::AudioCommands` owns the additive `AudioParameterAutomation.h`
contract. Control prepares up to 64 immutable parameter bindings and seals the
engine before transferring exclusive ownership to the callback. Addresses retain
stable parameter, bus/route/effect identities, the exact runtime, voice handle
where applicable, and a non-reused binding generation. The host validates actual
voice/graph liveness and retains physical bindings through callback detachment;
structural normalization does not establish liveness. No callback registry,
string lookup, dynamic allocation, lock, or application callback is introduced.

Producers submit `AudioAutomateParameterCommand` and
`AudioCancelAutomationCommand` through the existing staging/SPSC FIFO and retained
scheduled-batch path. Automation commands are never coalesced. After normal
consumption, the host dispatches `Apply`; it must retain or explicitly reconcile
rejected work rather than silently dropping it. `ApplyBatch` provides bounded
all-or-nothing admission for automation-only batches at their exact dispatched
boundary. It rejects mixed host-owned payloads without mutation: aggregate mixed
batch admission remains the host's responsibility. Batch transactions use one
fixed engine-sized stack copy, not heap storage. Ordinary queue and engine
capacity rejection preserve request IDs and all previously accepted state.

Sample targets use the shipping sample-clock mapping, exact epoch, clock and
discontinuity generations. Late work is rejected. The host advances the engine
at each rendered sample and copies the corresponding value into its prepared
voice, bus, send or DSP binding; sampling once per block is insufficient for the
continuity contract. Block partition does not change interpolation. Pause rejects
advancement without consuming queued work. Discontinuity, graph/voice replacement
or reset requires closing/detaching the old engine and preparing new bindings;
old addresses never rebind by stable-ID coincidence.

Each parameter supplies finite model-unit range, initial value, minimum smoothing
frames and a positive maximum per-sample delta. Linear and monotone cubic
smoothstep curves have exact endpoints. Durations conservatively bound the entire
admitted range divided by the delta (smoothstep multiplies by 1.5 for its maximum
derivative), including unknown future overlap anchors. Too-short explicit ramps
are rejected. Immediate intent starts at the earliest admitted boundary and uses
mandatory linear smoothing with the same range-derived duration; it never means
an uncontrolled value jump. Floating-point quantization remains bounded by the
model range's binary32 rounding error; the numeric delta is not a universal
perceptual audibility threshold. Model owners choose limits appropriate to gain,
pitch, cutoff or other units.

Up to 128 queued requests execute by start frame, then increasing admitted request
ID for equal frames. IDs strictly increase within one engine, including cancelled
requests. A new overlap replaces the older trajectory from its evaluated value at
the exact start sample, preserving continuity and reaching the latest target.
Cancellation removes one pending request or holds the active request at the last
advanced sample; later requests remain queued. Cancellation of a completed or
replaced request is explicitly `NotFound`. Matching unload/reset barriers close
admission and discard automation; control still owns transport draining, callback
detachment and resource reclamation. Existing last-value voice snapshots retain
their contract; hosts opt into this new explicit automation path.

The core supports simple audio snapshots as named mixer-state presets:

```text
pause_menu
underwater
combat
dialogue_focus
```

Snapshots apply bounded parameter ramps to buses and sends. Example:

```text
Dialogue starts
  -> Music -6 dB over 250 ms
  -> SFX   -3 dB over 250 ms
  -> Voice unchanged
```

### AUD-004.9 bounded mixer snapshots

`HoroEngine::AudioMixer` owns `MixerSnapshot.h`. A version-one named snapshot
contains a stable mixer asset reference and at most eight stable bus, send or DSP
parameter references with finite model-unit targets. Names are presentation only.
The fixed little-endian `MSNP` version-one codec persists only these values;
runtime generations, clock timestamps, precedence and editor solo/debug state are
excluded. Decode admits exact framing and bounded counts before reading records,
rejects unsupported versions, duplicates and trailing fields, and publishes no
partial asset. The codec is an additive snapshot format, not a MixerAsset schema
change. Hosts own catalog resolution and storage.

Control resolves every reference against its prepared live automation binding
set, pinning exact runtime and graph generations. `PreparedMixerSnapshot` retains
one ordinary `ScheduledAudioCommandBatch` plus transition ID and priority metadata.
The host uses `MakeScheduledAudioBatchCommand` and existing staging/SPSC transport,
retains the whole sidecar through callback acknowledgement, and resolves that exact
storage on dispatch. Applying its batch directly bypasses snapshot precedence and
is not a snapshot dispatch. At the exact target sample, the callback first advances
its sealed automation engine, then dispatches to `MixerSnapshotTransitions::Apply`.
Late, stale, closed or capacity-rejected work remains the host's reconciliation
responsibility; neither preparation nor queue publication proves application.

One callback owns the transition controller and borrowed automation engine. Higher
priority wins while any owned trajectory remains pending/active; equal-priority
later IDs replace. This is whole-preset precedence, not per-bus stacking or automatic
restoration. Replacement atomically cancels the old group's remaining requests and
admits every new target via `ApplyBatch`; the eight-target ceiling reserves room
for eight cancellations within the existing sixteen-command batch limit. All
ranges, continuity limits, request ordering and capacity are rechecked transactionally.
Failure preserves previous trajectories and both identity sequences. Completed
groups release precedence. Explicit cancellation holds current values; unrelated
future requests remain queued. Cancelled/completed IDs cannot be replayed. Matching
unload/reset closes the borrowed engine through its existing normal FIFO path.

Control binds exact descriptors through `MixerRenderPlan::BindAutomation` before
publication. This freezes projections into callback-exclusive bus/send gain and
DSP value/target cells, separate from immutable compiled descriptors. Binding
storage and worst-case per-sample engine/DAG dispatch are charged to the compile
profile; failed admission leaves the plan unchanged. Published plans cannot be
rebound, and stale graph generations never acquire replacement cells.

`MixerGraphRuntime::RenderAutomated` validates the complete clock, scene and sealed
binding table before advancement, resolves opaque engine-owned value selectors
once per block, then projects every target before rendering each sample. The
optional retained sidecar admits atomically at its interior start sample; rejection
reports separately and the previous trajectories continue rendering. Aligned
sample-zero scratch taps preserve DSP alignment while voice reads use the actual
source offset. The existing DSP process contract accepts any positive frame count
up to its prepared maximum; strategies retain state across one-frame calls, with
normal bypass, fault and retirement handling. This path makes no speed claim.
Static `Render` preserves ordinary block processing. Actual compiled-graph tests
cover bus, send and real core gain output, block partition invariance, stale bindings,
failed admission, immutable metadata and zero callback allocation/deallocation.
Dedicated editor authoring UI remains AUD-009's responsibility.

Advanced adaptive music and procedural modulation remain package or extension
features. Adaptive-music product delivery is AUD-015 Post-1.0; the 1.0 core
snapshot and music transport systems provide predictable ducking, mix-state
transitions and sample-clock scheduling without owning gameplay state policy.

Adaptive music systems are higher-level orchestrators over this command and
snapshot model. They may run state machines, vertical remixing, stem crossfades,
or transition rules in gameplay/package code, then submit scheduled audio
commands through the normal command queue. They do not require a separate
real-time path.

## Music Transport And Cross-System Ownership

`MapAudioMusicBoundaries` in HoroAudioCommands converts a sorted score window for
the transition scheduler. Bars, beats and ticks are zero-based. The score starts at
a fixed sample anchor with 960 ticks per quarter note. Each tempo point gives
positive 24-bit microseconds per quarter and a meter with 1–255 beats and a
power-of-two denominator through 128. Tempo steps start on a beat and meter changes
start on a bar. A marker may occupy any tick inside its beat. Conversion carries
fractional samples across steps and rounds each absolute boundary down once.
The current render frame does not move the anchor. Pause rejects scheduling and a
discontinuity requires a new timeline and anchor. The mapper admits up to 256
tempo points and 1024 requested boundaries without changing existing command or
serialized formats.

`AdaptiveMusicDefinition` is owned orchestration data with a stable asset
identity and revision, entry state, up to 64 states and 64 segments, 16 aligned
clip stems per segment, 32 parameters and 256 rules. `SelectAdaptiveMusicRule`
is a pure control-side lookup for a supplied source and destination. Missing
values use defaults. All inclusive bands must match. Highest priority wins,
then lowest stable rule ID. Selection returns a detached musical target,
destination segment, fallback, lead and rule ID. Gameplay or the package
retains state, values and submission. Audio owns media admission and sample
scheduling.

For AUD-015.7, the full headless editor build exposes
`HoroEngine::EditorAudioAuthoring`. Its `AdaptiveMusicDocument` replaces
existing states, segments with synchronized stems, parameters and transition
rules by stable ID. A candidate must validate as a complete definition before
publication. The editor retains up to 64 semantic changes within a 1 MiB
history budget. Undo and redo issue new revisions, so a previous preview cannot
be mistaken for current evidence. Simulation runs `SelectAdaptiveMusicRule`
and a disposable `AudioMusicTransitionScheduler` against the supplied clock
and authored boundary window. It reports the active rule and frame without
submitting transport commands or mutating the score. The host owns persistence,
visualization and actual playback.

`BuildAdaptiveMusicRemix` prepares one complete control-side gain snapshot.
Each stem requires a separate voice or bus gain before summation. A summed
`AudioMusicStemGroup` cannot expose individual gains. The host retains all
physical lanes through mute and release. Defaults and inclusive condition
bands gate authored gains, optionally scaled by a normalized intensity axis.
The positive target budget rejects the complete snapshot on overflow. A
matching timeline and state window must contain all ramps through their
endpoints. Reconcile retained batches on transition cancellation or replacement.
Stable stem order assigns contiguous IDs to every linear or smoothstep ramp,
including mutes. Dispatch via normal retained scheduled commands and
`AudioParameterAutomation::ApplyBatch` at the exact sample.

For AUD-015.5, a game or package orchestrator can use `AdaptiveMusicSequence` over an immutable
definition revision. A single outgoing edge advances a playlist, branches choose among compatible
destinations, and a state without outgoing rules is terminal. Every authored state must be reachable
from entry. Each state pair first resolves its matching priority rule. The host supplies compatible
targets and a monotonic tick for per-rule cooldowns. Blocked requests leave the cursor unchanged.
Branches use positive integer weights in stable rule ID order and bounded rejection sampling over
seeded MT19937 words. Forced steps consume no random draw. Advance a copy and keep it only upon
transport admission. Gameplay owns that choice and Audio retains clock, media and scheduling authority.

`CaptureAdaptiveMusic` snapshots committed musical state at a safe point.
Only stable definition and content revisions, state, segment, relative decoded
frame, loop ordinal, optional marker, explicit policy and sorted effective
parameter values persist. `RestoreAdaptiveMusic` prepares a position for a
fresh timeline. Revision changes require an exact source and destination
mapping. Changed content must resolve the same stable marker or allow an
explicit segment restart. Unknown, duplicate and out-of-range values fail.
The host resolves current media, applies ordinary stem Seek when required,
waits for worker readiness, then applies Start. Live handles, queued requests,
random generator state and rule cooldowns stay outside this checkpoint.

AUD-008.9 defines `AudioSaveState` version 1 as the semantic payload of an optional save participant.
At the save barrier, validate the named fields and archive only counted entries. Up to 32 persistent
emitter/sound pairs restart their authored loops. Up to 16 active presets retain stable mixer and
preset identities, revisions, application order and priority. Optional dialogue identifies a cue for
narrative reevaluation in the current locale. Absent cues and transient playback are skipped. Current
user volume, accessibility, locale and device settings remain external. No live handles or callback
state enter the payload.

`AudioRestoreSession` rejects unsupported versions and delegates music migration and position fallback
to `RestoreAdaptiveMusic`. The host pins newly resolved assets, applies presets through the ordinary
mixer path, positions the new music generation and supplies exact acknowledgements for the current
output. `SubmitAmbience` checks the ready voice and active device, then issues one ordinary
`AudioFrontend::Transport` start per emitter. The host drains its normal receipts and reconciles failures.
A new load uses a fresh session.

Hosts link `HoroEngine::AudioSaveIntegration` and register the descriptor and adapter returned by
`BindAudioSaveCapture`. The control thread samples its own epoch, scene incarnation and revision
at the world barrier. A mismatch fails capture before publication. One copied record of at most
4096 bytes stores version 1, music and dialogue presence flags, their optional fields, then the
counted ambience and mixer entries in application order using the Runtime canonical codec.
Authored streams restart through the ambience or music policy. Playlist cursors, uncommitted
transitions, fades and other transient voices reset. Device buffers and unused slots are excluded.

Keep the result of `DecodeAudioSaveRecord` as logical state even when output is deferred.
After entities and content are ready, call `PrepareAudioPlayback` against a pinned content
generation. Strict policy rejects unavailable content. Skip policy omits unavailable entries
from this playback attempt and reports their count. Neither policy changes the decoded state.
Pass the resulting playback state to a fresh `AudioRestoreSession`. Exact music positioning
remains required unless the saved policy allows a segment restart.

`AudioMusicStemGroup` uses one timeline and up to 16 distinct seekable stereo
streams at its sample rate. Equal-length half-open loop regions may start at
different trim offsets. All physical stems consume the common readable prefix
with zero frames of relative drift. Starvation holds the shared cursor and
silences the suffix. Muted stems still advance. Virtual stems suspend future
fills and realize at the current loop phase. Missing stems reject preparation.
A stopped stem cancels the group. The host splits blocks at control boundaries,
pumps workers and retires streams after detached destruction.

`AudioMusicPlaylist` in HoroAudioPlayback renders an ordered list of up to 64
prepared stereo package streams at the timeline rate. The host resolves encoder
delay, padding and authored trims to half-open decoded frame intervals and admits
a distinct seekable stream for each section. Loop passes are runtime policy.
They use worker-side loop positioning without modifying cooked loop metadata.
The default joins sections exactly. An explicit outgoing overlap consumes the
incoming prefix once, with linear gain advancing from 1/N to 1 across N frames.
Three-way overlaps are rejected. The cursor counts frames across passes within
one section. Seek repositions both sides of an overlap and preserves pause.
Insufficient prefetch leaves the unread suffix silent and holds both cursors.
The host pumps workers, stops failed streams, detaches playback before releasing
the playlist, then retires the streams. Timeline validation is shared with the
music clock. Existing command, timeline and serialized layouts are unchanged.

`AudioMusicTransitionScheduler` in HoroAudioCommands adds one control-owned pending
transition per transport timeline. Existing command and persisted formats are unchanged.
The Audio owner supplies a nondecreasing window of at most 1024 mapped sample points
for the exact definition, output epoch and clock revision. Beat, bar and marker points
may coincide. The first matching segment at or after the requested frame must allow
the requested prefetch lead from the current sample. Only explicit next-boundary
fallback may skip a late or underprepared point. The result distinguishes each miss.
Cancel or hand off the pending batch before admitting another sequence. Handoff
rechecks the clock and transfers ordinary scheduled-batch storage, publication retry
and acknowledgement to the host. A discontinuity requires a new lane. Transport
mapping, media preparation and gameplay decisions remain with their existing owners.

[ADR-068](../../adr/068-music-transport-and-cross-system-ownership.md) is the
single normative owner of the sample-clock music transport and its Gameplay,
Cinematic, Animation, Localization, Accessibility, and Save boundaries. Audio
owns generation-scoped sample time, transport cursors, tempo/marker-to-sample
conversion, exact command batches, prepared media, and playback observations.
It does not own gameplay/adaptive-music decisions, narrative progression,
sequence or animation clocks, locale selection, caption presentation, or the
save archive.

Cross-system clients submit bounded generation-tagged intent with stable request
and semantic occurrence/cue IDs, source-clock evidence, timing target, and late/
discontinuity policy. Audio control validates and maps the intent to the current
sample epoch; only the callback applies the prepared batch at its sample boundary.
Render sampling never emits authoritative sounds, and callback observations reach
domain owners only through control-owned bounded queues at their allowed boundary.

Localization resolves voice/media assets before Audio. Dialogue/gameplay fans
semantic caption cues independently to Accessibility/UI, so mute, virtualization,
missing media/device, or Audio failure cannot suppress subtitles. Save participants
persist only semantic music/narrative state and optional stable section/musical
position; voice handles, device sample epochs, queues, decoder/DSP state, buffers,
and native handles are never serialized.

## Audio Zones

`AudioZoneComponent` is not required for the initial M1/M2 prototype foundation.
It is part of the AUD-006 M5 — 1.0 environmental
baseline and owns area-based environment sends such as reverb routing, low-pass
regions, or bus overrides. A product checkpoint that has not yet delivered zones
must not expose a create action or claim AUD-006 qualification; reverb sends remain
controllable by ordinary source/bus parameters meanwhile.

Audio zones should integrate through the same non-real-time query/update model
as occlusion. Scene extraction determines source/listener relation to zones,
then applies ramped send, filter, or routing changes through normal audio
commands. Zone intersection tests must not run inside the audio callback. Like
occlusion, zone-driven parameter changes should be applied at most one game
frame after the query, unless the provider documents a longer latency policy.

## Scene Integration

Audio source and listener components contain backend-neutral state. During
runtime update, the scene extracts an audio snapshot or commands:

- source transform and velocity
- listener transform
- playback requests
- parameter changes
- stopped or destroyed sources

Authoring documents never store live voice handles.

Editor create menus may expose:

```text
Create > Audio > Audio Source
Create > Audio > Ambient Sound
Create > Audio > Music Player
Create > Audio > Audio Listener
Create > Audio > Reverb Zone   (shown only when audio zones are enabled)
Create > Audio > Audio Bus / Mixer Asset
```

`Audio Listener` is normally created through the camera inspector rather than as
a free-floating object, but the component remains a first-class runtime type.

`Ambient Sound` and `Music Player` are presets over `AudioSourceComponent`, bus
selection, and streaming/loop policy. They are not separate playback systems.

`Reverb Zone` appears only when `AudioZoneComponent` is implemented or when an
audio-zones package/feature is enabled. It must not be shown as an available
create action before the feature can create valid runtime data.

## Real-Time Command Queue

AUD-008.8 headless checks tagged `[transport-integration]` compare independent music and animation
targets in the same FIFO. At 48 kHz, five producer observations from 0 to 249 ms place both events
on sample 108000 with zero sample drift and stable publication order before unload. A simulated device
reset rejects pending work from the previous clock generation before a replacement scene accepts new
intent. A paused loop seek locates the first outro PCM sample at the mapped marker inside a render block.
Priority interruption retires the outgoing localized markers at the next 16-frame block boundary and
leaves the incoming track untouched. The checks cover queue targets, rendered blocks and control
observations. They do not measure device latency or exercise a cinematic host.

Before Start, `BindCinematic` pins one resolved resident cue, dialogue or stem
and its expected device and producer clocks. `ScheduleCinematic` accepts
increasing occurrence IDs within the supplied correlation horizon and orders
equal block-boundary targets through existing staging. Seek and Scrub advance
the producer generation and cancel obsolete queued or deferred records even
under admission pressure. Retry an unadmitted hold, then drain its applied
receipt and an applied Preroll before Play. Position and loop offsets use
source time. The bound lane rejects raw Transport, streaming and live
intra-block targets. `PrepareCinematicEvent` returns a value-owned offline
handoff with separate output and media frame rates. Offline rendering, media
resolution and host orchestration remain with their current owners.

For AUD-008.7, the host drains committed, eligible animation or gameplay occurrences after evaluation.
`AudioPlaybackEventBridge` binds one original player or gameplay producer incarnation to one scene,
mapping revision and clock expectation. It maps producer timestamps to sample frames and stages owned
start/stop batches on the control side. No evaluator or callback dispatches playback. Serial gaps create
no extra events. An identical replay of the last accepted serial is a duplicate, a changed replay conflicts,
and older serials are stale. Up to 16 concurrent duration windows pair transition ends with the original
begin serial, clip generation and exact voice. Late events require explicit next-buffer fallback or fail.
The host retries rejected submissions before advancing, retains admitted storage until acknowledgement,
and reconciles scheduled work at scene unload. A full critical queue closes admission while unload retries.

[ADR-120](../../adr/120-cinematic-event-dispatch-and-audio-coupling-boundary.md)
specializes the cinematic producer seam without changing Audio ownership. EventTrack
gameplay occurrences use the application-owned `CinematicEventDispatcher`; an
AudioTrack instead submits a bounded generation-tagged schedule/cancel/seek/preroll
bundle through the Audio/Cinematic adapter into `AudioFrontend`. Sequencer supplies
stable occurrence identity, source `SequenceTime` and intent. Audio alone validates
prepared media, correlates source time to sample time, admits the schedule, publishes
callback commands, owns voice/transport lifetime and reports actual observations.

The seam consumes AUD-001.1/ADR-062 for runtime/callback phases,
AUD-002.1/ADR-064 for cooked media and readiness, and AUD-008.1/ADR-068 for transport,
sequence-to-sample mapping, seek/preroll, late policy and acknowledgement. CIN does
not create alternate Audio rules. Required unavailable media fails cinematic
activation with a typed result. Optional silence/skip must be authored; unloaded media
uses bounded asynchronous preparation. No missing-media path performs synchronous I/O
on sequence evaluation or the callback, substitutes a filename/clip, or reports an
implicit successful silent voice.

Audio commands may originate from gameplay systems, animation events, timeline
playback, editor preview, asset hot reload, streaming services, scene unload, or
device lifecycle services. These producers do not write directly into the audio
callback's real-time command buffer.

Command flow:

```text
Gameplay / editor / asset / lifecycle producers
      |
      v
MPSC AudioCommandQueue
      |
      v
AudioFrontend drains, validates, normalizes, and coalesces commands
      |
      v
SPSC real-time command buffer
      |
      v
Audio callback consumes bounded prevalidated commands
```

Accepted command kinds include:

```text
CreateVoice
StartVoice
StopVoice
SetVoiceParameters
SwapMixerGraph
ReleaseResource
ScheduledCommandBatch
```

Queue-full behavior is explicit. Critical stop/release commands have reserved
capacity or a separate safe path. The frontend may merge redundant parameter
changes before they enter the real-time buffer, but it must not reorder commands
across documented lifecycle boundaries such as scene unload or device reset.

The additive `HoroEngine::AudioCommands` contract owns `Audio/AudioCommands.h`
and depends on AudioMemory for generation-scoped prepared storage identities.
Its typed value surface represents next-buffer-boundary create/start/stop,
parameter, graph-publication, logical-release, scene-unload and reset intents,
plus retained scheduled-batch references. `Audio/AudioClock.h` maps a bounded
producer-clock correlation to one exact sample frame using checked integer
arithmetic. Runtime, sample-clock, producer-clock and discontinuity generations
must all match; paused, stale, out-of-window and overflow mappings are explicit
rejections. The mapping never reads wall time or derives callback cadence from a
presentation or simulation frame.

`Audio/ScheduledAudioCommandBatch.h` prepares at most sixteen normalized commands
with one complete scope and one target. A next-buffer target carries no sample
identity; an exact-sample target carries nonzero clock and discontinuity
generations. Control retains the complete fixed batch in admitted CommandStorage
and publishes one `AudioScheduledBatchCommand` reference through the existing
FIFO. The callback therefore observes the batch as one indivisible record and
applies its children in declared array order at the named boundary. Nested batches,
scene unload, runtime reset, mixed scopes, ambiguous targets and incomplete
storage fail before publication. Build references with
`MakeScheduledAudioBatchCommand`. A mixed batch reserves critical capacity but
requires open admission for ordinary children. On unload or reset retry every
child must be critical. Use `ContainsCriticalCommand()` for classification.
Retain the original children unchanged through acknowledgement.
These contracts do not execute voices or commit lifecycle state. Implementations
must consume them rather than inventing string opcodes or callback-side asset/ECS
lookups.

All scene-bound intents carry exact runtime/epoch/context identities. Global
audio uses an explicitly host-owned context; a reset instead has an entirely
empty scene handle and targets the current runtime epoch. Only control stages
lifecycle barriers. Structurally valid handles are not proof of actual liveness:
control validates registry generations, closed admission, prepared resources and
leases before publication. Copying an intent retains values, not resource lifetime.
The control owner retains referenced graph/clip/voice storage through consumption
and the appropriate acknowledgement; release intents never free it on the callback.

Normalization rejects malformed identities and nonfinite parameter values without
partially changing its output. It canonicalizes signed zero and subnormal parameters
to positive zero but preserves finite model units without a hidden gain/range clamp.
Only adjacent unpublished parameter snapshots with the same complete scope, voice
and parameter may coalesce. These snapshots are last-value-wins state, not individually
completed playback operations. No start/stop/release or barrier is coalescible, and
the critical reservation class never grants priority reordering. Queue implementations
must preserve accepted FIFO order and keep required work caller-owned after explicit
rejection/retry; classification alone does not provide a saturation guarantee.

`Audio/AudioCommandBuffer.h`, owned by the same AudioCommands target, implements
the final SPSC publication boundary. Its one-slot CommandStorage pool reserves and
initializes the complete fixed record array off-callback. Capacity is a power of two
from 2 to 65,536 and includes a positive critical reserve smaller than the total.
Ordinary publication stops at total-minus-reserve occupancy; critical publication
may use the full ring. This is one FIFO, not a separate priority lane. Full critical
publication returns `CriticalRetry` without accepting or forgetting the record.
Control retains that record and does not bypass it with later work. Sequence values
are nonzero, strictly increasing and never wrap; failed publication consumes no
sequence. The buffer is bound to one runtime epoch and cannot activate a new one.

Exactly one control producer owns its write cursor and last sequence; exactly one
callback consumer owns the read cursor. Publishing the record precedes release of
the write cursor, paired with the consumer's acquire. Copying the record precedes
release of the read cursor, paired with the producer's acquire before slot reuse.
The uint32 cursors intentionally wrap: outstanding distance never exceeds 65,536,
and power-of-two capacity divides the cursor range, preserving mask indexing across
rollover. Only always-lock-free cursor/bool atomics are supported. Immutable dimensions
and record spans are published before either participant starts. No callback method
allocates, frees, locks, normalizes, visits external state, or invokes caller code.

Control closes publication after its final accepted record. The consumer can then
drain all accepted records in order; closed-and-empty is observable but does not prove
backend detachment, completed command execution, or external-resource quiescence.
The host must join producers and detach/join the callback before moving or destroying
the owner. Ring-slot reuse does not authorize releasing a graph/clip/voice referenced
by the copied record. Registry admission and lifecycle acknowledgement stay under
the control runtime, not this transport primitive.

This introduces no existing-caller migration or compatibility layer. Hosts opt into
AudioCommands explicitly; public-header consumer tests check both narrow headers.
SPSC tests cover reserved critical FIFO barriers, exact sequence/epoch rejection,
all preparation allocation failures, moves, close/drain, zero general heap allocation
and free on hot methods, and 50,000 ordered two-thread records with repeated slot reuse.
`Audio/AudioCommandStaging.h` completes the bounded MPSC-to-SPSC path for these
buffer-boundary intents. Its separately identified CommandStorage pool and fixed
scene-gate array are allocated before publication. The ingress budget includes
record/pool metadata and scene gates; the callback reservation is independently
bounded. Fixed owner/mutex overhead is excluded. One mutex protects ingress FIFO,
scene admission, accepted sequence and close/reset facts. Producer and control
entry points only try-lock: `Busy` accepts nothing and leaves work caller-owned.
They do not wait for the lock, and the callback never touches it. This is not a
lock-free or starvation-free producer claim; the host owns bounded retry scheduling
and required-work reconciliation outside the callback.

Under that mutex, submissions receive non-wrapping uint64 sequences and reserve
ordinary or critical capacity. Only adjacent unpublished parameter snapshots may
replace an earlier snapshot; the result exposes both accepted and replaced
sequences. The control pump publishes at most its explicit record budget and
stops on the first blocked SPSC publication. It retains that record and its
successors rather than letting a later critical command leap over an earlier
accepted operation. Saturation is pressure, not implicit acceptance or disposal.
The producer/control caller retains `Busy`, `OrdinaryFull` and `CriticalRetry`
inputs for retry or explicit lifecycle reconciliation. After the host stages all
required critical work, `Close` rejects new ingress and the pump closes SPSC only
after every accepted ingress record is published.

Control explicitly registers each admitted scene or host-owned context slot and
generation. A queued or not-yet-acknowledged context cannot be replaced. Producers
cannot submit reset/unload payloads through ordinary ingress. `StageSceneUnload`
closes ordinary scene admission before attempting the reserved barrier; a full
critical queue leaves that admission closed, with the barrier still a required
control retry. Stop/release may finish entering before the barrier is queued,
but no further old-context work enters after it. Exact epoch/context/sequence
acknowledgement and control's independent execution/resource-lifetime proof are
required before that slot admits a strictly newer generation. Checking that the
barrier was published prevents premature acknowledgement, but is not itself proof
that the callback executed it.

`StageReset` similarly closes ordinary epoch admission during a critical retry.
Once the final reset barrier is queued, all ingress closes, so old work cannot
cross it into a new epoch. Existing accepted work drains before that barrier.
The host reconciles any unaccepted work and constructs a new epoch owner only
after quiescence; this transport neither changes device state nor commits reset.
All producers must be joined and the callback detached/joined before moving or
destroying staging. Destruction additionally requires accepted work to have been
drained or explicitly reconciled by the control runtime.

End-to-end tests saturate both queues with stop/release/unload/reset work, check
late producer rejection and acknowledged generation reuse, verify adjacent-only
coalescing and retained output backpressure, inject every preparation allocation
failure, and move/close/drain owners. Four concurrent producers, one control pump
and one callback consumer transfer 12,000 records in accepted sequence order.
Allocation/free probes cover admission, pump and callback operations. These tests
exercise the staging contract; actual voice/clip/graph liveness, execution outcomes,
device lifecycle and clock-mapped scheduling remain with their owning subsystems.

Scheduled commands carry an audio timeline timestamp or buffer-boundary target.
Commands in the same `ScheduledCommandBatch` with the same timestamp are applied
atomically at the same buffer boundary. Timeline systems and animation-event
systems use this to start multiple voices in sync without adding a separate
real-time API.

The concrete AUD-001.7 contract resolves producer timestamps on control through
an immutable `AudioClockCorrelationSnapshot`. Correlations have an inclusive
validity interval and exact runtime, sample-clock, producer-clock and discontinuity
generations. Conversion truncates sub-frame fractions toward the correlation
anchor; it never rounds work into a later boundary. A paused correlation cannot
schedule even its anchor timestamp. Resume, reset, seek or replacement must publish
a new generation/revision before scheduling resumes.

For footsteps, [ADR-091](../../adr/091-footstep-and-locomotion-event-ownership.md)
requires an application-owned post-commit adapter to join the Animation occurrence
with the exact Character surface snapshot first. Audio receives an immutable,
deduplicated cue intent with committed tick/correlation identity; it does not query
Character/Physics, infer cadence or change simulation when admission fails.

For destruction, [ADR-147](../../adr/147-destruction-event-and-cosmetic-consumer-ownership.md)
requires an application-owned dispatcher to map a committed DFR fact through a captured
cooked binding generation before Audio admission. Audio receives bounded cue/media
intent with the destruction occurrence plus destination-layer identity. It alone owns
media readiness, source-to-sample scheduling, voice/mixer/device state and callback
observations. Missing media, virtualization, queue pressure or device loss cannot alter
the committed destruction revision, and the Audio callback never invokes DFR/gameplay.

The audio thread publishes bounded completion and device events through a
lock-free or wait-free queue consumed by the owning main-thread service.

## Streaming

[AUD-002](https://github.com/HoroCore/horo-engine/issues/536) delivers the
qualified resident/streaming baseline by M4 — Beta. Streaming is part of 1.0, not
an optional Post-1.0 extension.

Streaming uses worker or I/O jobs to fill preallocated ring buffers. The audio
callback consumes available frames without waiting.

`Horo/Audio/AudioStreamDecoder.h` is the worker-side runtime decode session
contract, distinct from source import decoding. A host first validates the cooked
media generation and prepares an exact codec, ADR-063 format, frame count, block
limit, and scratch budget. It then supplies a provider whose context is owned by
the accepted session. One worker serializes bounded `Decode` and `Seek` calls into
caller-owned interleaved output and scratch spans; control may request cooperative
cancellation concurrently. Provider failure or inconsistent progress discards the
candidate block and closes admission. The host joins worker work before releasing
the provider, and only the Audio control owner publishes prepared blocks or ring
generations at the ADR-062 boundary. This contract neither performs file I/O nor
invokes a codec from the callback. `AudioStreamingService` owns bounded stream
slots and preallocated decode/ring storage. The host supplies a package-generation
opener keyed by a published `AssetId`; worker jobs open that generation, validate
its exact decoder facts, and serially fill each ring. Control `Pump` schedules
bounded jobs by declared priority until the lookahead is met. A single-consumer
callback port reads only published frames and writes ADR-063 planar output,
filling missing frames with positive-zero silence. The host detaches a callback
port before retiring its stream generation; retirement cancels and joins worker
work before releasing the decoder, package lease, and ring. Source providers
honor worker cancellation and bounded I/O. Package selection and publication
remain in Assets without authoring-file fallback.

`AudioStreamingService::Admit` borrows `const AudioStreamRequest&` only for its
synchronous control-lane call. It validates the original request before copying
its decoder facts into independently owned stream state inside the allocation
boundary. The copied channel-role vector is bounded by `MaximumAudioChannels`
(64); ring, decode and scratch allocations retain their existing declared limits.
Slot storage and the byte reservation publish only after every owned allocation
has completed. Allocation failure reports `StreamCapacityExceeded`, leaves the
caller request intact, and consumes neither a stream generation nor reserved
bytes. Provider opening and worker scheduling still begin only through `Pump`.

On checked MSVC STL, implicit `noexcept` vector moves allocate iterator proxies.
Admission therefore performs a fallible request copy rather than moving the public
layout before or inside its error boundary. `AudioChannelLayout`, processing
formats and request records retain their existing aggregate definitions and move
traits; callback code and provider ownership are unchanged. The private Foundation
cancellation state's initially empty wake-registration vector uses its fallible
size constructor so its checked-library bookkeeping can also unwind through the
owning admission boundary. Its empty contents, wake/cancellation behavior, public
API, state layout and allocation ownership remain unchanged.

Migration: ordinary lvalue/rvalue admission calls remain source-compatible, but
admission no longer consumes an rvalue request. An exact pointer-to-member type
must change its argument from `AudioStreamRequest` to `const AudioStreamRequest&`;
dependent binaries must be rebuilt. No current exact member-pointer binding or
production admission caller is present. Fault regressions cover every measured
preparation allocation, caller preservation, immediate retry with the original
slot/generation, exact-capacity byte reservation recovery and no provider opening.

`MakeCookedAudioStreamSource` in the existing AudioCook contribution target supplies
the concrete adapter for a host-pinned `FilesystemAssetProvider` or verified
`AssetArchiveProvider`. Opening occurs inside the fill job and validates the AST
envelope's identity, type, target and integrity followed by the existing Audio
cooked inspector. The initial cooked codec is seekable little-endian PCM; the
worker converts bounded blocks without invoking the source importer. Other cooked
codecs remain explicit unsupported combinations. The provider must enforce its
declared per-artifact ceiling before allocating. Stream admission reserves three
times that ceiling for load, envelope and inspection peak memory in addition to
ring/decode/scratch storage. This adapter retains the complete bounded cooked
payload, not a file-range streaming cache. The archive/provider generation itself
is host-owned and budgeted separately. Hosts link AudioCook explicitly for this
adapter; AudioApi does not gain a dependency on cook/import code.

One release/acquire cursor publication contains both the produced frame count and
its terminal marker. The callback cannot observe final data without the matching
EOF fact. Control retains original worker errors until retirement and projects
coalesced underrun deltas at a caller-supplied sample-frame interval. Shutdown
closes admission before cancellation; a join timeout retains storage and permits
only retirement/shutdown retry. External decoder code is pinned by the source's
owner lease through decoder destruction. Fixed owner/slot metadata and allocator
overhead are outside payload byte reservations; no wall-time deadline qualification
is implied by the deterministic storage and frame limits.

The existing Foundation job boundary contains source-opener exceptions, including
non-standard exceptions. A worker-owned return marker is read only after terminal
job synchronization: an opener that did not return produces `audio.stream.read_failed`
on control with the original scheduler error retained as its typed cause. An opener
that returned a typed failure retains that failure unchanged. Cause construction
and diagnostics stay on control; callbacks still only render available frames or
positive-zero silence.

Decoder publication and cancellation use a separate cross-atomic SC handshake;
the ring retains its release/acquire guarantees within SC operations. Let P be the worker's SC
`publishedDecoder` store, A its subsequent SC parent-token load, C control's SC
cancellation request, and L control's subsequent SC decoder-pointer load. The
Foundation token walks the job's immutable parent chain using SC loads. If A
missed C and L missed P, the SC total order would require P < A < C < L < P,
which is impossible. An already-cancelled child token also takes the worker's
Cancel branch. Consequently either control calls the published decoder's Cancel,
or the worker calls Cancel before entering Decode. A provider already blocked in
Decode observes the decoder's private cancellation flag; it need not poll the
parent token. These pointer operations happen only on control/worker lanes and
remain lock-free. The pointer and decoder are retained until worker join, and
callback ports must already be detached before reclamation. This proof relies on
Foundation's SC cancellation contract; changing it requires reviewing this
handshake, not just stress-testing one architecture.

Streaming memory ownership and ordering audit:

| State | Writer / reader | Required ordering and lifetime |
|---|---|---|
| Ring samples and combined producer/EOF cursor | Serialized fill worker / sole callback | Worker copies samples before its release publication; callback acquire-loads that exact cursor before reading. Partial reads advance only by available frames, so EOF never hides pending final samples. |
| Consumer cursor and ring reuse | Sole callback / serialized fill worker | Callback finishes sample reads before release-storing consumption; worker acquire-loads consumption before overwriting reclaimed frames. Control occupancy is a bounded observational snapshot, not an allocation/reclamation authority. |
| Stop and diagnostic counters | Control or sole callback / control and callback | SC stop publication retains release/acquire visibility. Counters have one callback writer and SC observational reads and writes; counter updates publish no ring storage or rich errors. |
| Decoder pointer and cancellation | Worker and control | The SC handshake above applies; cooked PCM polls the session's SC private cancellation flag only on the worker, not the callback. |
| Errors, decoder destruction and source lease | Control after terminal JobSystem synchronization | Rich errors never cross the callback; a missing/nonterminal completion snapshot retains storage. Retire requires host callback detachment and a bounded worker join before decoder release. Shutdown closes admission before stopping all streams and retains failed-join streams for retry. |

Worker, control and callback streaming operations use explicit sequential
consistency as a conservative policy. The worker's combined producer/EOF SC
store retains release publication to the callback's SC load; its SC
consumer-cursor load retains acquisition from the callback's SC store before
ring reuse. The worker's own producer read
and its stop checks are also SC. Control lookahead selection, stop publication,
occupancy/diagnostic snapshots and underrun-report reads are SC observations,
not coherent multi-atomic snapshots or reclamation authority. Their prior
release/acquire guarantees are strengthened, not replaced by a new protocol.
All atomics remain subject to the lock-free static assertions. The ten callback
operations in Render/RecordUnderrun now use SC while retaining the same bounded
access count. Decoder publication/cancellation, single-consumer ownership, the
exact terminal cursor and bounded join retain their existing contracts. This
policy does not establish a previously missing happens-before edge or claim
unchanged timing; SC stores may add barriers on every participating lane.
Device deadline qualification still requires measurements under the host's
admitted workload and contention; functional stress tests do not prove latency.

The public source factory remains ownership-taking by value, then moves that
source through private construction without extra shared-lease copies. Const
service access returns only const stream state; issuing the sole render port and
advancing report cursors require mutable control access. `AudioStreamDecoderProvider`
and `AudioStreamPackageSource` use Foundation's `BorrowedCallbackContext`, with
exact private-type resolution in every operation before dereference or I/O.
An empty context is rejected at admission; a mismatched type returns a typed
operation error, and release must not destroy foreign state. This context adds
no allocation, virtual dispatch or lifetime ownership. Decoder release
responsibility still transfers only on successful admission, once after worker
completion; the source's object and code lease remain pinned through that release.
These in-process callbacks are not a native extension ABI. Provider construction
and type resolution must remain within the same compiled provider identity.
See [the callback-context migration](../../guides/audio-streaming-provider-migration.md)
for changed signatures, affected callers and rejection/ownership coverage.

The service's allocation constructor is publicly declared only to permit
`std::make_unique`, but takes a private, non-aggregate `ConstructionKey` whose
default constructor is accessible only to the service. `Create` validates source
and limits before originating that key. The service remains final; neither
ordinary construction nor an empty-brace key can bypass admission. Public-header
consumer assertions compile this boundary independently of test-private headers.
This follows the existing RuntimeHost/McpController factory authority pattern,
without making invalid source/limits publicly constructible. Existing host callers
continue using `Create` with ownership-taking source transfer; no caller migration
or competing unchecked construction API is introduced. Allocation failures remain
translated by Create, with partially constructed lease/slot members unwound by RAII.

Underrun behavior:

- output silence for missing frames
- increment an underrun metric
- emit one rate-limited diagnostic outside the real-time callback
- continue or stop the stream according to policy

Streaming buffers have per-stream and global memory budgets.

Music and long ambience default to streaming. Short SFX and UI sounds default to
decoded resident clips. Per-platform cook settings may override compression,
sample rate, channel layout, and streaming thresholds.

## Editor Tooling

`MixerAssetDocument` in `HoroEngine::EditorMixerDocument` is the editor owner of
validated mixer authoring state, typed bus/route/effect transactions and bounded
semantic undo/redo history. The editor and runtime share `MixerAssetSchema`
validation and migration through `HoroAudioAuthoringModel`. Source snapshots are immutable owned
captures correlated to host-issued document identity and monotonic revision.
Dirty state follows semantic saved-state identity, while reload fences old
captures and clears history. Source I/O, workspace routing and derived Audio
compilation/publication remain explicit host/application operations. The document
creates no device/backend and retains no preview, scene or callback state. See
[Mixer document commands](../../guides/mixer-document-commands.md) for the additive
consumer contract, lifecycle and migration path.

For AUD-009.6, `SpatialEnvironmentDebug` copies up to four selected source and listener
pairs into a control-thread snapshot. The host supplies successful spatial extractions
from one frame and optionally a settled scene-local raycast owner and resolved zone
reports for both subjects. The capture checks the graph, scene, slot, generation,
control tick and spatial sequence. Mismatches retain the last publication. Empty pages
clear the view. A positive control-tick interval bounds inspection attempts, including
rejected pairs. Recreate the capture on scene or mixer replacement. The host owns the
handoff and scene-local raycast mapping. Refresh performs no DSP reads or world queries.

[AUD-009](https://github.com/HoroCore/horo-engine/issues/615) delivers these
workflows for M5 — 1.0. Middleware/procedural/capture-specific authoring surfaces
follow their Post-1.0 capability boundaries and are not implied by the core tools.

HoroEditor provides audio authoring tools:

- audio source inspector and preview playback
- listener selection and validation
- mixer/bus panel with runtime gain, mute, pause, routing controls and
  editor-only solo/meters/preview overrides
- stream/cook settings preview
- active voice and bus meter view
- asset import diagnostics for sample rate, channels, loops, and loudness
- scene validation for missing listeners, missing clips, invalid buses, and
  unsupported spatial settings
- Project Settings > Audio > Focus Behavior and per-platform profile UI

For AUD-009.2 the full headless `HoroEngine::EditorAudioAuthoring` target
provides `AudioClipDocument` for resident clip annotations. An edit describes
one ordered marker or loop row before and after the change. The document
validates each candidate against the runtime asset schema and retains up to
64 changes within a 1 MiB semantic history budget. It keeps analysis and media
facts unchanged. A marker seek or half-open loop becomes a normal voice control
request for the captured revision. The host submits it through the preview
transport, which owns live voice and phase validation. Frame positions outside
the 32-bit control range remain inspectable but cannot be submitted.
`ClipWaveform` borrows the finest imported envelope covering the visible range
within the supplied point budget, without decoding the source again.

Editor preview uses the same audio frontend contracts as runtime playback. It
does not bypass real-time thread rules.

The Editor and headless preview tests share the internal
`HoroEditorAudioPreviewInternal` library under
`apps/HoroEditor/composition/audio_preview/`. The Editor executable supplies
the SDL3 output factory. Headless tests supply their own output through the same
preview host contract.

`AudioFrontend` in `HoroEngine::AudioFrontend` composes one prepared playback lane
through existing voice execution, mixer and command staging with one explicitly
selected output adapter. Its non-installed host composition interface consumes
detached resources; features see only the backend-neutral control/transport API.
`AudioEditorDocument` in `HoroEngine::EditorAudioPreview` owns Asset document identity, authoring/
preview revision fences, interaction focus and an isolated frontend. It cannot
persist preview state or access native output. Close retains ownership through
matching Quiesced/Stopped/device-close and stream-worker retirement; silence or
queue consumption never authorizes destruction. The host pumps tab/project
teardown to Closed before releasing its dependencies. This additive foundation
does not replace concrete source/history owners or imply multi-voice runtime
composition, device recovery, middleware authoring or the later audio inspector
surfaces. See [Audio editor preview](../../guides/audio-editor-preview.md).

## Future output adapters (AUD-007.12)

[ADR-067](../../adr/067-platform-audio-backend-strategy.md) keeps Android, Web
and XR-specific outputs outside the 1.0 desktop matrix. These are design paths.
Each needs an approved backend identity, a private build target, deployment
rules and its own qualification evidence before selection can offer it.

Every adapter consumes the common planar mix. Control negotiates the actual
rate, layout and maximum callback size before activation and reserves all
conversion, buffering and resampling storage. A callback processes bounded
blocks, zeroes missing output and reports counters through the existing
real-time path. It must never wait, allocate, log, invoke host lifecycle
code or open a device. On route loss, control quiesces callbacks before
releasing storage, renegotiates and advances the stream epoch. Reject late
commands and timestamps from the retired epoch.

### Android

Package Oboe privately per supported ABI and pin the minimum Android API
level. Probe AAudio and the negotiated sharing mode, burst size and sample
rate on the device. A low-latency request alone provides no latency evidence.
Forward audio focus, background suspension and disconnect notifications to
control. Apply the host pause policy on focus loss and recheck the route
before resuming. Qualify wired and wireless route changes, denied exclusive
access and resume with a different burst size.

### Web

Package the Web Audio (WebAudio) AudioWorklet module and its WebAssembly
dependencies with the application. Check secure context, module loading
policy and user activation before starting the AudioContext. Where a shared
ring is required, verify cross-origin isolation and SharedArrayBuffer support
before activation. Report an unavailable path if those prerequisites fail.
The processor uses the actual render quantum and channel count within
prepared bounds. A suspended context pauses sample-clock mapping. Resume
only after a fresh correlation. Test blocked autoplay, context interruption
and output without enumeration permission. Request microphone permission
only for an explicit capture operation.

### XR audio endpoints

Keep runtime libraries and endpoint handles inside the platform adapter.
The host supplies an opaque route and time correlation. Probe hardware
spatial output independently of headset presence. Choose one spatialization
owner per route to avoid applying headset processing twice. If the endpoint
lacks object support, use a negotiated stereo mix only when policy allows it.
On endpoint replacement, invalidate the old correlation and repeat channel
and latency negotiation. Qualify route loss, stale timing and unavailable
spatial output using synthetic endpoint changes before device testing.
Ship runtime-specific libraries only for approved target packages.

For all three paths, an available output may still have unavailable physical
enumeration, unknown hardware latency or unsupported spatial output. Query
each feature independently. A headless run can verify these decisions and
bounded silence. Hardware timing and route behavior require target evidence.

## Device Lifecycle

[AUD-007](https://github.com/HoroCore/horo-engine/issues/594) delivers the
qualified desktop backend/device baseline for M5 — 1.0.
[ADR-067](../../adr/067-platform-audio-backend-strategy.md) is the single
normative owner of output-backend roles, the supported 1.0 platform matrix,
compile-time composition, startup selection, common parity, and qualification.
WASAPI on Windows 11 x86_64, Core Audio on macOS 14+ arm64/x86_64, and PipeWire on
Linux x86_64 (Ubuntu 24.04 LTS reference) are equal-peer native production
backends. SDL3Audio is an explicit portability/reference peer and NullAudio is the
headless/test peer. SDL3Audio is not the base or silent fallback for a native
backend merely because the host also uses SDL3 for windowing.

`PlanAudioOutputs` checks negotiated endpoints, individual epochs, independent
runtime and host endpoint IDs, explicit pair support, total float-block bytes
and signal throughput. Only an explicit fallback request can disable preview
when a pair is unsupported. Native aggregate requires a confirmed single
aggregate and backend evidence. Software mirroring is unsupported.
`EstimateAudioOutputDriftPpm` compares rate-normalized cursor deltas over
matched producer anchors. Stale, paused and unrelated windows yield no
estimate. This control policy opens no device and performs no clock correction.

The implemented SDL3 reference adapter is a separate optional `HoroAudioSdl3`
target. SDL headers and linkage remain private. Construction is inert; explicit
control operations initialize/probe SDL, publish an owned catalog with a stable
default-role identity, open one logical device, and install preallocated
planar-to-interleaved conversion only during `Start`. The SDL audio thread invokes
the retained Horo render port and publishes bounded callback facts. Quiescence and
stream destruction prove callback detachment before `Close`. The adapter reports
native hotplug as unsupported until the explicit switching/recovery transaction owns
loss, default-role migration, and retained delivery end to end.

`HORO_BUILD_AUDIO_PIPEWIRE` builds the Linux-only `HoroAudioPipeWire`
peer against PipeWire 1.0 or later. The host explicitly owns shared library
initialization and the backend lifecycle. Native node and default metadata
become bounded, generation-scoped discovery facts. An open stream negotiates
with silence, then pauses before reporting the observed sample rate and
channel order. `Start` installs the retained Horo callback only for that
epoch. Missing endpoint class or hardware period stays unknown. The private
PipeWire loop publishes loss and completes detachment through a retained
retirement worker before a replacement can open.

A native period may consume only a prefix of the prepared planar block.
A frame or channel-span mismatch silences the bounded destination and
invalidates the unconsumed suffix. Later periods observe the
latched fault before interleaving samples again. Control can still obtain
the final quiescence acknowledgement and retire the epoch.

Detached PipeWire capture discovery refreshes the metadata subscription on
control. A removed default publisher withdraws both role bindings while live
device identities remain valid. A replacement publisher must supply its own
defaults. The private daemon test restarts only the session manager before
testing server loss, and checks that default changes do not fabricate device
removal or alias an explicit recording selection.

`HORO_ENABLE_PIPEWIRE_DAEMON_TESTS` runs the native lifecycle against a
private PipeWire daemon, WirePlumber and a virtual sink. The test retires and
restarts the daemon, checks old callback detachment and verifies a new
negotiated format. Physical endpoint, latency and operating-system real-time
scheduling qualification remain separate.

`AudioProjectSettings` stores requested backend, default role, native rate,
exclusive mode, mixer asset, focus and mono-to-stereo provider requirements.
`ResolveAudioProjectQuality` applies a selected quality profile before probing.
The profile refines rate, callback range, latency preference and mixer and
spatial budgets. The optional explicit device handle is session-only.
`PreflightAudioProject` checks immutable probe and discovery facts, negotiated
format, endpoint evidence and callback epoch on control. It validates focus,
tries detached spatial registration and compiles the identified mixer. Only
success returns an unpublished graph. Host responsibilities include persistence,
profile selection, freshness checks, registry activation and callback readiness.

The application composition root links and registers only admitted backend
targets, then resolves one stable backend ID before device construction. Backend
identity remains fixed for the AudioRuntime lifetime; selecting another peer
requires host-owned runtime replacement. A startup fallback list must be explicit
and fully preflighted, and interactive products never fall back to NullAudio.

ADR-062 owns the parent runtime state machine and callback-epoch handshake. The
states below are subordinate backend/device facts committed only by the audio
control runtime; the callback and backend cannot select product fallback or write
runtime state.

Device states:

```text
Closed -> Opening -> Ready
Ready -> Reconfiguring -> Ready
Ready | Reconfiguring -> Lost -> Opening | Closed
Ready | Reconfiguring | Lost -> Quiescing -> Closed
```

Device loss does not invalidate frontend asset identity. The runtime may
recreate device-owned resources and resume voices according to explicit policy.

Sample-rate, channel-layout, and buffer-size changes are committed at a safe
boundary.

The implemented `AudioApi` discovery slice exposes `AudioDeviceSnapshot` and
`ResolveAudioDevice`. A complete bounded snapshot owns its endpoint labels and
independent console, multimedia and communications defaults. IDs retain the
existing runtime/slot/generation contract; the adapter privately maps native
identities and must preserve IDs across unchanged enumerations. Snapshot revisions
increase on endpoint/default changes, and resolution returns the exact revision
for control to revalidate before an asynchronous open commits. Explicit stale or
missing selections never fall back to a default or the first enumerated endpoint.
Null endpoints are explicitly headless and make no physical-hardware claim.

This is an additive public contract with no existing callers to migrate. The
generated `AudioApi` public-header consumer and headless discovery tests cover the
new boundary. `AudioDeviceFormatRequest` preserves the preferred complete
rate/layout tuple, at most eight explicit alternatives and a bounded callback
period interval. `AudioNegotiatedDeviceFormat` reports effective planar and native
signal/PCM values separately. Admission rejects stale discovery/device identity,
unlisted tuple combinations, undeclared preference deviations, unapproved native
rate conversion and incomplete or semantically incorrect channel permutations.
Accepted structural data still requires prepared adapter resources, fresh format
revision, optional-mode admission and the matching callback-ready handshake.

`AudioBackendProbe` separately reports build presence, host support, current API/
service availability and typed optional-feature evidence. Unknown, Unsupported,
Unavailable and Available remain distinct; neither linking a backend nor a valid
probe activates audio. Null reports native/physical features Unsupported rather
than claiming hardware support. No available feature is published from an
unavailable or unprobed backend.

`AudioDeviceEpoch` carries runtime/device identity, format revision and callback
epoch together. Timing reports and callback facts reject stale tuples and foreign
monotonic clock domains. `AudioDurationObservation` preserves Unknown,
Unsupported, Unavailable, Estimated, Reported and Measured separately; missing
knowledge carries no numeric zero. Numeric evidence includes a source and named
monotonic timestamp, while measured means additionally require a positive sample
count/window. A report cannot contain observations from after its capture time.
Physical hardware/end-to-end measurements require loopback provenance; callback
measurements use callback or deterministic clocks. Null reports physical latency
Unsupported. Latency components are not implicitly additive.

The frontend publishes the requested buffering profile, sample rate and period
bounds alongside admitted Open facts for the exact device epoch and clock
domain. Balanced and Interactive describe stable and low-latency preferences.
The backend still negotiates within the explicit bounds. A replacement output
publishes its own callback size, native period when known, and latency
observations. Closing or losing output clears the admitted facts from the
current snapshot. The prepared mixer DSP delay, converter input look-ahead and
current decoder queue depth use separate frame-rate pairs. These fields retain
their own meanings and provenance. End-to-end latency stays unavailable without
separate backend or measurement evidence. PipeWire provides a submission-to-playback
estimate after the exact output epoch begins rendering. Its timing API accounts for
stream-queued frames, converter buffering and graph delay in their respective domains.
The snapshot preserves Estimated and BackendApi provenance. This excludes earlier
engine processing and decoder buffering and carries no physical measurement claim.
Each control pump may refresh the estimate using newer backend evidence from
the same committed epoch and clock. Missing or stale readings preserve the last
valid timestamp. Temporarily unavailable timing can recover. Reported, measured
and hardware facts stay independent.
Closing the output withdraws the observation. Audio frontend snapshot consumers
rebuild for the appended fields. No persisted format or backend ownership changes.

Loss and interruption facts carry the opened device, format revision and
callback epoch together. Audio frontend applies them only to that exact output.
A closing frontend can quiesce an attached output during priming and retain its
render resources until native detachment. A native catalog refresh can report a
new role default while the selected output renders. Control owns the separate
decision to retire that output, admit a fresh epoch, and apply voice and clock
policy.

`AudioCallbackEvent` is a trivially copyable bounded record with epoch, sample
cursor, monotonic timestamp and a typed Ready, Quiesced, Underrun or Fault payload.
Ready/Quiesced/first-Fault delivery must be retained under saturation; underrun
telemetry is separately classified. Fact validation does not commit runtime state
or prove native callback detachment. The transport must implement that retention
obligation before using the event contract in a real callback.

Enumeration execution, callback buffer execution/transport and asynchronous device
operations remain subsequent device-contract work. These value validators do not
prove availability, activation, actual sample conversion or hardware qualification,
and do not replace host-owned preflight or lifecycle commits. The additive headers
are owned by AudioApi and covered by standalone consumers and headless tests;
there are no existing callers to migrate.

## Input Capture And Speech Boundary

[AUD-012](https://github.com/HoroCore/horo-engine/issues/644) delivery is
Post-1.0 and is not required for 1.0 qualification. ADR-070 defines its boundary at
M0 so later integrations cannot move permissions, privacy, NET packets, speech, or
editor-agent intent into Audio.

[ADR-070](../../adr/070-capture-and-voice-io-ownership.md) is the single normative
owner of Audio, Platform, Security, NET, Speech and Editor capture boundaries.
Platform/private backends own native input and permission adapters; Security/host
policy owns purpose, consent, retention and privacy; Audio owns device-neutral
capture sessions, timestamped PCM, bounded buffers, monitoring and recording
candidates; NET owns packet/session/encryption/jitter/moderation policy. Speech and
Editor own transcripts and explicit agent submission.

Audio owns input-device discovery, permission-aware capture lifecycle,
timestamped PCM format, bounded capture buffers, monitoring, and recording
publication. Capture and output may share a platform device service, but they
have separate stream generations, queues, permission states, and failure paths.

Capture discovery uses `AudioCaptureDeviceSnapshot` and generation-scoped
`AudioCaptureDeviceId` values. Recording roles resolve within the capture
catalog and never fall back to playback or another role. Adapters may omit
unavailable format evidence. Discovery reports platform permission as a
separate fact. SDL3 and PipeWire attach endpoint additions, removals and metadata
changes, changed role bindings, and observed permission transitions to the same
discovery revision. An endpoint metadata change preserves its identity.
Withdrawal has an empty current binding. A default change does not retire the
old endpoint while it remains in the catalog. Opening a capture stream still
requires the host's permission and consent decision.

SDL3 binds a single system default as Multimedia on drivers that provide one route.
On Windows with WASAPI or DirectSound it reads the Console, Multimedia and
Communications capture roles independently through MMDevice. SDL's single Windows default alias follows
Console, so it does not supply evidence for the other Windows roles.
A role resolves to an enumerated input only when
the complete native name and supported preferred PCM uniquely match. If that
evidence is missing, ambiguous or changes during discovery, the role stays
unresolved and callers can still choose an explicit input. An endpoint with
the same native name and no format prevents a default binding because it
cannot be ruled out. A resolved name
can be used to present a device, while capture opens the pinned physical ID.

Capture producers write into preallocated or policy-bounded buffers and never
block the real-time callback. Consumers receive owner-backed timestamped spans
or bounded stream reads without retaining native device handles. The control
owner explicitly ends or replaces the capture generation on device change,
permission revocation, focus loss or shutdown.

The internal capture buffer reserves one callback-to-consumer queue for an exact
device, capture generation, clock domain and semantic PCM layout. It drops the
newest whole block on overflow. The producer still advances source chronology
and records cumulative dropped frames. Accepted blocks and the last discarded
block also carry cumulative frames missing from the producer's timeline after
its first observation. Consumers can distinguish a source discontinuity from
queue backpressure, including when a gap precedes the last discarded block.
`ObserveOverflow` reads the last discarded block before sampling the cumulative
drop count. The consumer sees a total that includes the reported block and
may include newer losses. Timing can be unavailable during publication. Neither
participant waits or retries.

A short destination leaves the block queued. Cancellation closes admission
while the host retains storage until both participants detach. The reader
scrubs consumed samples before releasing their slot. If it observes cancellation
after copying, it also scrubs the copied samples before returning. After
detachment, the buffer scrubs all remaining PCM before releasing storage.

SDL3 can attach the buffer to an explicitly selected recording endpoint. It
requires a matching purpose and background policy in the host grant and
current platform permission before open. The capture owner checks native
permission again immediately before resuming callbacks and before publishing
the opened generation. Failed admission closes the device and discards
any provisional PCM. The host reconciles current focus and
consent on Audio control independently of consumer reads. Revocation detaches
the recording callback and retires the current generation.
The host can observe activity without consuming PCM or querying the OS.
The observation carries the capture generation and purpose, distinguishes
an open stream awaiting its first samples from an active callback, and
reports a fault until the control owner detaches the stream. Presentation
reconciles permission and device health independently of this observation.
The recording postmix callback copies the selected mono or stereo float PCM
without a bound SDL stream queue. SDL supplies no hardware timestamp here.
The callback estimates the start on the SDL monotonic clock from the first
buffer arrival, then timestamps later blocks by source sample position.
Speech capture requires an initial buffer that fits on the host clock and
checks each later block's projected end against its callback
arrival on that clock. A difference above 250 ms faults the capture generation
before the block is queued. This bounds the host-clock uncertainty when SDL
resumes after a stall or supplies samples faster than the projected timeline.
Audio control checks permission and endpoint health before delivering blocks
and requires a current purpose-scoped host grant on each read. It rechecks
native permission and callback health before returning PCM or overflow metadata.
Withdrawal or a callback fault scrubs samples copied by that read and retires
the generation.
Audio control detaches the callback on cancellation. A virtual system default is
available for discovery but capture requires an explicit endpoint to prevent
silent hardware changes.

The Core Audio adapter can request microphone permission after an explicit
host action on the main thread. It checks the running application's usage
description and signed audio-input entitlement before requesting access or
opening a recording device. The asynchronous system decision is observed
through recording discovery. It remains separate from the host's purpose grant.
The macOS editor exposes the request and current status in its Audio settings.
The control does not initialize the audio device backend and does not start
recording. It refreshes the permission display while the settings page is open.
The same page offers an explicitly selected five-second connection test.
The input owner processes start and stop before GUI drawing and requires the
Settings modal to have foreground focus. Leaving the audio page cancels the
test. The live indicator reflects actual callback activity. Test PCM stays in
the bounded capture buffer and is scrubbed on teardown without creating assets
or writing recording data to disk.
The macOS Audio Settings page also offers local monitoring through the optional
`IEditorMicrophoneMonitor` port in `EditorGuiContext`. The host owns device
discovery and capture. A user selects both endpoints and confirms headphone use
before starting. Leaving the page or losing foreground focus or permission
withdraws capture, and output retirement continues on the control lane.
A monitor read in a foreign clock domain leaves the queued samples available
to the admitted consumer. Incomplete device generations, format revisions or
callback epochs also leave queued PCM untouched. The host checks live endpoint
identity. Echo references require finite samples throughout the declared block
and preserve finite program headroom.
The Editor host and headless SDL3 tests share
`HoroEditorMicrophoneMonitorInternal` from `apps/HoroEditor/composition/audio_preview/`.
A live source revocation stops the ring reader and discards PCM already staged in
the voice converter. The callback checks revocation again before publishing its
mix input. The detached voice owner scrubs its render scratch before release.
The macOS SDL3 editor bundle carries microphone and speech usage descriptions.
Xcode uses the editor capture entitlements file when signing. The Ninja release
job stages the complete `HoroEditor.app` through the Editor install component
in a destination without an existing editor bundle and applies the same
entitlements to the newly installed bundle. It verifies the bundle
signature and the embedded audio-input entitlement before creating the archive.
The job uses an ad-hoc signature. Developer ID distribution and notarization
require their own signing identity and release workflow.

Audio does not own speech recognition, language inference, model providers,
agent intent, or network voice transport. A provider-neutral speech service may
consume an admitted capture stream and publish partial/final transcript results.
The Editor AI system decides whether a transcript enters an agent request. A
transcript is not an input-action edge and never constitutes approval for an
editor mutation.

Raw microphone data is privacy-sensitive. It is excluded from ordinary logs,
conversation history, diagnostic bundles, and telemetry by default. Recording
or retaining it requires a separate explicit user action and storage policy.

Recorded candidates enter AST staging and atomic publication. A native capacity
error during private staging remains visible after the initial free-space check
and the incomplete take is withdrawn. The capture callback
never writes project files. Network voice consumes capture through a bounded PCM
adapter and returns validated remote PCM as an ordinary Audio source. Audio never
sees sockets, packets, credentials or peer authority, and a slow NET/Speech/
recording consumer cannot block capture or output.

## Threading Rules

The real-time callback cannot:

- allocate or free general heap memory
- acquire contended mutexes
- access files or network
- call ordinary logging
- query GUI, ECS, or configuration services
- wait for jobs
- execute user-provided unbounded callbacks

It also cannot open, reconfigure, recover, or close the device; commit runtime,
scene-context, focus, suspend, reset, fatal, or shutdown transitions; invoke a
producer; or reclaim callback-visible memory. It may adopt/quiesce a published
epoch at a buffer boundary, render preallocated silence, update allocation-free
counters, and emit bounded acknowledgements/fault/device records. The control
owner consumes those records and commits every lifecycle transition.

It consumes prevalidated state and writes only to real-time-owned memory and
bounded event queues.

When a middleware backend replaces the native device and mixer, Horo's
threading rules apply to `IAudioMiddlewareBackend::Submit()` and any Horo-side
processing. The middleware's own real-time thread is governed by its own
contract, which the integration must document and must not violate Horo's
ownership or observability invariants.

### Bounded Memory Ownership

`HoroEngine::AudioMemory` owns `Horo/Audio/AudioMemory.h` and depends only on
`AudioApi`. Its scratch arena and fixed block pools are preparation-time owners,
not a device, mixer, voice allocator policy, graph executor or queue protocol.
Hosts link this target explicitly; existing `AudioApi` consumers do not gain an
implicit memory implementation dependency. This is an additive public contract;
there are no existing callers to migrate or compatibility implementations to keep.

Pools reserve aligned payload and all slot metadata before publication, within an
explicit byte budget. Typed purposes separate voice, graph, command and event
storage reservations; each has a unique host-assigned pool identity within its
runtime generation. They expose raw bytes, not implicit object constructors or
destructors. General diagnostics and allocation failure reporting occur during
preparation, never during callback admission. Exhaustion returns a fixed-size
status with no heap fallback. Acquiring a block zeroes its aligned stride and is
bounded by the admitted block size; it is not a constant-time claim independent
of that size. Hosts must budget this clearing work for their callback envelope.

Runtime, pool, one-based slot and non-wrapping generation identify a block.
Retiring it stops new handle resolution but preserves existing borrows. Only the
control owner may reclaim retired storage after proving completion through its
last-use epoch and ending object lifetimes. Reclamation scans at most the explicit
visit budget in round-robin order; it neither destroys heap storage nor acts as a
barrier. Generation exhaustion permanently removes a slot from reuse. A completion
watermark is monotonic and cannot authorize a stale retirement. Exhausting the
epoch space requires a new runtime generation, not wraparound.

All operations require exclusive ownership. Runtime integration must establish a
quiescent handoff before control accesses callback-owned pools and hand ownership
back before callback processing resumes. These primitives add no atomics, locks,
ambient registration or implicit cross-thread access. Failure to prove quiescence
retains the owner and its storage under ADR-062; a failed shutdown never justifies
freeing callback-visible memory. Destruction and move assignment remain off-callback.

Scratch borrows are valid only within one strictly increasing runtime-owned epoch.
Reset requires all old borrows and child work to have ended; allocation zeroes the
requested rounded stride and cannot grow the reservation. Both primitives expose
reserved/occupied/peak bytes and saturating failed-allocation counts. Pool reservation
includes slot metadata; occupied and peak counts include payload padding and retired
blocks until reclamation. Scratch reservation is payload storage. Fixed owner-object
overhead is excluded, and reserved storage is eagerly allocated rather than a
separate virtual-memory reservation. No metric reset erases lifetime pressure evidence.

Dedicated headless tests instrument ordinary and aligned C++ allocations, validate
exhaustion, failed preparation rollback, wrong identities, stale epochs/handles,
bounded deferred reuse, zeroing, moves and alignment. Actual voice/graph and command/
event queue composition must consume these owners without introducing callback
allocation; those subsystem behaviors are not implemented by raw storage pools.

## Null Backend

The [AUD-001.10](https://github.com/HoroCore/horo-engine/issues/534) Null
backend is an M1 — Engine Prototype delivery and remains a required 1.0 test/
headless peer. It validates resources, commands, handles, clock generations and
lifecycle without opening a device, and advances the deterministic sample clock
under the same frontend/render contract. It does not claim hardware latency,
hotplug, device quality or interactive fallback.

`HoroAudioNull` is a build-tree-only concrete peer of the internal Audio backend
contract. Host composition constructs it explicitly; creating the descriptor does
not register a service, select a backend, inspect ambient state or perform hardware
probing. Tests drive admitted control operations with `AdvanceControl` and exact
negotiated callback blocks with `AdvanceCallback`. The latter uses preallocated,
64-byte-aligned planar storage and integer remainder accounting, so identical step
sequences produce identical lifecycle events, render phases and sample-clock
correlations without wall-clock input.

The Null peer retains the same render port used by interactive backends. Command
scheduling, voice progression and mixer validation therefore remain owned by the
backend-neutral render core rather than being reimplemented as Null-only policy.
Synthetic device-loss and interruption facts are explicit, bounded test inputs;
they never imply hardware discovery, automatic recovery or fallback selection.

## Middleware And Extension Boundary

[ADR-069](../../adr/069-audio-extension-capability-and-abi.md) is the single
normative owner of Audio extension capability IDs, the generic ExtensionHost
handoff, the separate Audio real-time ABI, registration, trust, ownership, and
unload. EXT/PKG remains authoritative for verified package identity, dependencies,
trust, module bootstrap, enablement, and lifecycle. Audio consumes one exact leased
activation candidate and never scans or loads packages itself.

Callback-executed third-party DSP/spatial code must implement its versioned family-
specific Audio RT C ABI with exact ADR-063 block/layout semantics, fixed memory and
work limits, separate prepare/process/destroy entry points, bounded fault reporting,
and graph-generation owner leases. A generic extension callback, `void*`, runtime
system, or application capability cannot be reinterpreted as Audio RT code. Such
code is trusted in-process native code, not sandboxed; restart is the default for
disable/update unless every graph, callback, job, tail, queue, state, and module
lease is proven drained.

[ADR-072](../../adr/072-audio-middleware-integration-model.md) is the single
normative owner of event-bridge versus backend-replacement semantics, normalized
frontend frames, stable event/parameter bindings, final device/mixer ownership,
native coexistence, global budgets, transactional banks, profiling and release
gates. Middleware contributes one closed `audio.middleware.event_bridge` or
`audio.middleware.backend` capability through ADR-069; it does not introduce a
generic third integration shape. The contract is fixed at M0, while middleware
adapter/bank/tooling implementation and product delivery remain AUD-016 Post-1.0.

Core provides:

- AudioSource / AudioListener
- AudioClip asset identity
- 2D and basic 3D playback
- mixer buses and categories
- basic DSP effects
- distance attenuation
- optional per-source doppler
- voice priority and concurrency policy
- streaming for music and ambience
- audio profiler metrics
- audio import and cook integration
- decoder plugin registry for import/cook
- DSP node and spatializer extension slots

The lists below describe ownership and supported extension seams, not the 1.0
delivery checklist. The roadmap table above is authoritative for product scope.
In particular, adaptive music systems, capture, procedural graphs, advanced
propagation and middleware implementations remain Post-1.0 even though their
contracts are documented now.

Packages or extensions may provide:

- Wwise integration
- FMOD integration
- adaptive music systems
- procedural audio graphs
- advanced spatial audio
- occlusion, diffraction, and propagation
- convolution reverb
- dialogue and lip-sync systems
- text-to-speech or speech recognition

Middleware integration has two supported shapes:

```text
Backend replacement:
  Horo AudioFrontendFrame -> middleware adapter -> vendor mixer/device
  optional Horo submix ------^ (only with admitted HoroSubmixInput)

Event middleware:
  Horo AudioFrontend -> event proxy -> vendor event engine -> bounded stems
                                                        -> Horo mixer/device
```

The application selects one exact adapter/model before runtime construction and
that identity is fixed until ordered teardown. Event bridge keeps Horo as the only
Master/device owner; the vendor does not open an independent endpoint. Backend
replacement makes the adapter the only final mixer/device owner. Event bridge and
replacement, two final Masters, or two independent devices cannot coexist in one
runtime.

### Middleware Backend Contract

Middleware integrations use explicit extension points rather than replacing
scene/audio ownership with ad hoc plugin calls.

```cpp
class IAudioMiddlewareBackend {
public:
    virtual Result<void> Initialize(const AudioBackendConfig& config) = 0;
    virtual Result<void> Submit(const AudioFrontendFrame& frame) = 0;
    virtual AudioMiddlewareStats QueryStats() const = 0;
    virtual void Shutdown() = 0;
};

class IAudioMiddlewareEventBridge {
public:
    virtual Result<AudioMiddlewareEpochToken>
    PrepareOutputEpoch(const AudioMiddlewareOutputConfig& config) = 0;

    virtual Result<void>
    ActivateOutputEpoch(AudioMiddlewareEpochToken preparedEpoch) = 0;

    virtual Result<void>
    PostEvent(AudioEventInstanceId instance,
              StableEventId event,
              const AudioEmitterContext& emitter,
              const AudioCommandTiming& timing) = 0;

    virtual Result<void> StopEvent(AudioEventInstanceId instance,
                                   AudioFadeDescriptor fade) = 0;
};

class IAudioParameterBridge {
public:
    virtual Result<void> SetParameter(AudioParameterTarget target,
                                      StableParameterId id,
                                      AudioParameterValue value,
                                      AudioCommandTiming timing) = 0;
};
```

These classes illustrate Horo's internal semantic adapter shape; they are not a
third-party C++ ABI. Packaged middleware negotiates ADR-069/ADR-072 versioned C
tables and is wrapped by a private Horo adapter target. STL, exceptions, vendor SDK
types and allocator ownership do not cross that binary seam.

AUD-016.6 binds `AudioMiddlewareVoiceBudget` to an immutable runtime, model and capacity snapshot.
The exclusive control owner evaluates native requests through the same budget and reserves each event
before posting. Its canonical registry projection includes one priority-matched proxy per reservation.
The budget charges only the remaining worst-case physical and virtual tokens on top of that projection.
Physical posts reserve both declared maxima. A virtual start requires explicit adapter capability and
reserves only its declared virtual maximum. Realization beyond that reservation requires retirement
and a fresh admission. A nominated victim must retire before reevaluation.

Reports carry an exact event generation and increasing sequence. Lower usage, stealing and tails retain
reservations. A zero-count rejection before acceptance or final retirement releases them. Excess counts
block new admissions until retirement. Backend replacement alone may originate adapter admissions
without proxies and must account for aggregate usage against the same immutable limits. The adapter
owns enforcement before spawning work. No vendor object or private playing ID crosses the contract.

For AUD-016.2 `PrepareAudioFrontendFrame` copies exact source and listener poses
from a selected spatial frame. The host supplies the output epoch, absolute
sample time, content generation, bus and proxy. The private control bridge
validates numeric bindings and acknowledged output before activation, reserves
the declared voice cost before adapter submission and returns typed outcomes
with request IDs. Sequence one records adapter admission. Later observations
release the reservation only on retirement, including fades and cancellation.
Same-content output changes require unchanged registries and renewed readiness.
Horo retains final output. The host must connect the bridge to frontend work
and supply a compatible adapter and stem renderer.

For AUD-016.3 the internal `AudioMiddlewareOutput` session requires an exclusive
grant from the host, a matching adapter generation, a validated replacement
voice budget and explicit capabilities. The host resolves native submix needs
before admission. The adapter receives normalized operations and a bounded
diagnostic channel. The control owner rejects stale requests and blocks
reentrant access. Interruption end releases the external barrier. Only an
explicit host resume regains focus. Loss or adapter failure requires a host
decision. No native driver is opened as a fallback. The host must keep the
session and adapter pinned until `Close` confirms detachment, even after
partial initialization. A replacement needs a fresh grant and session.

AUD-016.4 uses the private `AudioMiddlewareBanks` owner for EventBridge package activation.
The package host supplies verified identities, license approval and strong leases for a complete
generation of up to 32 assets. A neutral initialization bank roots the dependency graph. Localized
event banks and streamed media match the selected language or use neutral content. Every registered
event has one owning event bank. Activation checks target, version, revision, digest and peak resident
cost including reload overlap before publishing the registry. Failed loads preserve the previous leases.
An idle device rebind keeps the exact mapping and content generation.

Unload closes ordinary submissions and allows stops, cancellations and retirement observations.
The owner keeps all pins until proxy voices, tails and external readers have drained. A busy owner
must be retained. Release runs in reverse dependency order. The package host and trusted adapter
remain responsible for file verification, bank parsing, stream preparation and quiescence evidence.

AUD-016.5 compiles host-supplied middleware cook provenance and target artifacts into an internal
`AMWC` version-one contribution. The package record locks the model, package, adapter, ABI, SDK,
runtime, schema and bank format versions, platform, architecture, tool identity, recipe, project inputs,
native library inventory, bank content and event bindings. The encoder sorts identities and dependency
edges, writes little-endian fields and canonicalizes signed zero before computing the SHA-256 cache key.
Device, scene, content generation and live lease values never affect that key.

`CheckMiddlewareContribution` rebuilds the discovered inventory and compares both canonical bytes
and fingerprint with the trusted package record. `LoadMiddlewareContribution` gates ordinary EventBridge
bank activation on that comparison. Cook and activation share the same catalog and binding validators.
The package host supplies verified artifacts, tool execution evidence and release approvals. Audio
does not scan paths, execute tools or load native binaries.

For AUD-016.7 an adapter publishes one normalized `AudioMiddlewareStatsSnapshot`
through `AudioMiddlewareStatsBridge`. A single producer writes a fixed-size
numeric observation. When the slot is occupied the newer observation is
dropped and the transport counter increases. The adapter's own drop total
remains separate. Missing and unsupported counters are distinct from a measured
zero. Control consumes each revision once and maps the optional producer time
with the ordinary sample-clock correlation. A stale mapping cannot replace the
measured cursor. Only telemetry uses this path. Fault recovery and lifecycle
acknowledgements retain their normal delivery guarantees. Quiesce the bridge
on any scope change. Vendor queries and private labels stay outside the bridge.

Backend replacement may bypass Horo's native `MixerGraph` and `VoiceRegistry`,
but it must still consume normalized frontend frames, apply the effective Horo
budget/profile and publish bounded observations/stats. Native Horo source/bus/DSP/
spatial semantics are available only when the adapter declares exact mapping or
`HoroSubmixInput`; required absence fails activation.
Event middleware uses `AudioSourceKind::MiddlewareEvent` and routes stable event
IDs, emitter transforms, and parameters through the same command staging path as
native clip playback. It reserves proxy and conservative event-cost tokens before
posting, correlates private vendor playing handles to `AudioEventInstanceId`, and
routes declared vendor stems into Horo buses.

Parameter bridge IDs are stable authoring/runtime IDs. They are registered in
the audio parameter registry during project cook or package build so that
middleware-specific RTPC/FMOD-style parameters are resolved to numeric IDs
before entering the real-time command buffer. Runtime code never maps strings
to parameter IDs inside the audio callback.

```cpp
struct AudioParameterRegistry {
    StableParameterId Register(StableParameterName name);
    std::optional<StableParameterId> Find(StableParameterName name) const;
};
```

Middleware event IDs follow the same rule. Event names are registered in the
audio event registry at cook/build time and resolved to stable numeric event IDs
before runtime. The bridge receives `StableEventId`, not raw strings.

```cpp
struct AudioEventRegistry {
    StableEventId Register(StableEventName name);
    std::optional<StableEventId> Find(StableEventName name) const;
};
```

Event string-to-ID lookup is forbidden on the audio thread. Missing event IDs
are reported through metrics and diagnostics, not through runtime logs.

The cooked middleware binding manifest is the private translation boundary. It
maps stable Horo event/parameter IDs to exact adapter, SDK, bank and vendor identity
bytes with typed schemas and conservative cost. Vendor strings, GUIDs, hashes,
playing IDs and handles never enter ordinary gameplay APIs, scene components,
frontend frames, save data or metric dimensions.

Adapter, complete binding manifest and all required banks preflight and publish as
one generation. Missing/mismatched content, target, capability, budget, trust or
license evidence rolls back the candidate; a partial event set never activates.
Old banks/code remain leased until events, voices, tails, callbacks, queues and
profiler views retire.

All adapters publish a normalized bounded stats snapshot for voices/events,
command lag/queue pressure, render load, underruns, bank memory and faults, with
unknown/unsupported distinct from zero. Vendor-specific profiler data stays in an
explicit integration panel/capture and is labeled with provenance.

The middleware backend participates in the device lifecycle. `Initialize` and
`Shutdown` are invoked from the same state machine that manages native device
transitions. Device loss, reopen, and reconfigure events are reported by the
middleware backend so that Horo's `AudioRuntime` remains in a typed state even
when the middleware owns the device.

### Explicit Editor Preview Output Replacement

The editor preview owner admits a switch only for the selected object, current
document revision and exact active device/format/callback epoch. The request
chooses a backend-local default role and a restart or preserve policy. Restart
retires the old output and resolves the requested role in the selected backend's
fresh catalog. It then creates a new runtime and restarts the originally
admitted clip from its beginning. The host retains one bounded decoded source
off the callback so later file changes cannot alter the restarted preview.

The preview publishes one receipt per accepted switch. Application requires the
replacement callback's exact Start receipt. The workspace can revoke a pending
switch through its normal preview stop or selection/revision invalidation. An
unsupported preserve policy leaves current playback running, since this
composition has no exact fractional cursor transfer contract. A native device
notification alone does not authorize a replacement. If the exact source reports
device loss while an admitted restart is retiring it, the restart waits for
the same native detachment and closure proof. Other retirement failures still
fail the switch, and revoking it prevents replacement.

## Platform Focus And Suspension Policy

Audio focus behavior is explicit per host/profile:

```text
On focus lost:
  - continue audio
  - pause all buses
  - pause gameplay buses but keep music
  - mute output
```

Editor preview, play-in-editor, and packaged games may use different defaults,
but each policy is typed configuration. Focus loss must not silently leave the
audio runtime in an undocumented state.

Focus policy is distinct from host suspension and device loss. Host/application
policy submits the requested action; audio control orders and commits it. During
explicit host suspension the required bounded audio lifecycle pump remains on the
owner-thread command/end-frame boundaries while ordinary variable update is
skipped. The callback follows only the committed continue/hold/silence/quiesce
policy and never infers suspension from missing render frames. The remaining pump
drains lifecycle-critical acknowledgements/device/fault records and can publish
reserved critical work; ordinary scene/game command preparation stays suspended.

This policy is configured in Project Settings > Audio > Focus Behavior, with
per-platform profiles for editor preview and packaged games. The same page
defaults mute-on-minimize on most desktop hosts, pause-gameplay-buses for
mobile focus loss, and continue-everything for dedicated audio preview windows.

The AUD-007.9 control contract is `AudioFocusController`, owned by
`HoroAudioCommands`. A host chooses an explicit preview, play-in-editor, or
packaged-game profile and supplies complete focus, minimize, host-suspend, and
device-interruption facts on the Audio control thread. The controller prepares
one FIFO policy transition at a time, closes ordinary admission immediately for
suspension/interruption, and commits only after exact callback/device-epoch
acknowledgement. Resume also requires a fresh clock-discontinuity revision;
an interruption-end fact alone never resumes output. Recovery may adopt a new
validated device epoch without resuming automatically. This boundary is
backend-neutral and does not move native pause/resume authority into editor,
scene, or callback code. Concrete host composition supplies the ordered callback
work and acknowledgement when the parent Audio Runtime is assembled.

## Typed Failure And Recovery Boundary

`HoroAudioApi` publishes an additive `AudioFailureRecovery` control-side contract.
It classifies exact declared `horo.audio` codes from assets, codecs, streams,
queues, voices, mixer candidates, devices, providers, middleware and memory into
an affected-operation state, a proposed control/host action, and an active-epoch
disposition. Existing `Result` callers do not change; adapters that need recovery
policy can adopt the classifier without parsing messages. Foreign or undeclared
codes fail closed to host policy with retained callback-visible ownership.

Classification is a pure value operation, never an executor. The control caller
must identify whether a request/candidate or the active epoch failed; even a
candidate device/backend failure preserves the active epoch. Request and candidate
failures preserve the active mixer and voice state. Stream underrun may
render only admitted silence while control refills; ordinary queue saturation
retains the producer's request and cannot consume the critical reserve. Device
loss closes device-dependent admission and enters ADR-062 recovery through a
quiescence barrier. A callback fault always enters the fatal retained-epoch path,
regardless of the enclosed code. Control reconciles operations and proves native
detachment before releasing state; the process host alone chooses product-level
fallback or termination. Optional provider policy is never inferred from an error
code, and no middleware fallback is automatic. Codes reserved for not-yet-built
stream, graph, provider and middleware producers define stable output identities,
not evidence that those producers or recovery executors are implemented.

## Metrics

[AUD-010](https://github.com/HoroCore/horo-engine/issues/626) delivers the
bounded metrics, profiler correlation and qualification baseline for M5 — 1.0.
Feature-specific Post-1.0 metrics extend this catalogue only when that feature is
included; their architecture definitions are not evidence that the feature ships.

Audio exposes:

- callback duration and budget utilization
- underrun count
- command/event queue depth and drops
- active, virtualized, and rejected voice counts
- stream buffer fill
- decoded and resident audio bytes
- device sample rate and buffer size
- per-bus peak/RMS levels where supported
- mixer CPU time
- effect CPU time
- rejected voice count by reason
- spatializer fallback count and reason
- occlusion/zone staleness age and deadline misses
- parameter lookup failures (missing stable ID)
- event lookup failures (missing stable event ID)
- variation container selection telemetry (optional)

No ordinary log formatting occurs on the callback thread.

### AUD-010.1 metric bridge

`HoroAudioMetrics` owns the additive `Horo/Audio/AudioMetrics.h` contract. A
control owner samples the actual `AudioEventQueue::Stats`,
`AudioCommandStaging::Stats`, and complete set of `AudioMemoryStats`; it classifies
consumed callback facts and explicit command admission/pump outcomes. The callback
never registers instruments, formats labels, locks the bridge, or exports data.
The host registers the fixed `audio.*` catalog once at activation and publishes
only safe-point snapshot deltas through Foundation Telemetry; editor, headless,
and local sinks consume the same numeric snapshot/descriptor contract.
One owner generation cannot be reset in place, and a closed owner cannot publish
new values. Existing audio callers need no migration; hosts adopting this optional
bridge must retain the source owners through each control safe point.
Within one owner generation, the host assigns strictly increasing, non-reused
source generations to event-queue and memory-pool/arena replacements. The bridge
retains cumulative drop and failure totals after a source retires, rejects stale
source replay and same-source counter rollback, and bounds simultaneously live
memory sources to sixteen. Source generations are internal comparison facts,
never metric labels.

For AUD-009.7, `AudioMetrics::TryRefresh` reads the latest control projection into
a frame owned by the consumer. Publication, retirement and owner-side `Snapshot`
never take the reader mutex. External readers serialize only the bounded copy.
Contention leaves the requesting frame untouched. A measurement is unavailable
until observed, current only on a fresh live revision that sampled it, and stale
on repeat, missed observation or closure. Retired profiler values retain the last
measurement while OBS resets gauges to zero. First attachment reports lifetime
loss totals. Subsequent reads distinguish event and extraction loss deltas from
skipped control publications.

### AUD-010.2 callback extraction

`Horo/Audio/AudioMetricExtraction.h` is the narrow additive callback-to-control
contract, owned by `HoroAudioMetrics`. Hosts prepare one bounded, exact-epoch
SPSC queue off-callback and retain it until callback detachment and control
drain. The callback admits only fixed numeric records: callback/mixer/effect/
spatial cost or deadline/allocation/lock diagnostics. It calls `Flush` at each
callback boundary. A fixed per-kind pending slot coalesces repeated observations
within that boundary, retaining the worst duration and a bounded sample count.
The callback never allocates, locks, formats a string, invokes an exporter or
reaches the OBS bridge. Capacity, storage-byte budget and diagnostic frame
interval are set before callback activation; the ring cannot grow. Full-ring
source observations increment a cumulative dropped counter; diagnostic records
filtered by the rate policy increment a separate rate-limited counter. Neither
is silently interpreted as a zero measurement. There is no dynamic metric label.
The producer keeps per-observation counters local. At each `Flush` it publishes
the write cursor and cumulative counters together in one of three fixed pages.
Control owns the page it reads. An atomic exchange returns a released or skipped
page to the callback, so neither side waits for the other. The consumer sees
completed records and their corresponding totals from the same boundary. It
advances the shared read cursor after copying each record, allowing the producer
to reuse that slot. Both handoffs use sequentially consistent atomics.

The creating control thread alone drains fixed records and samples queue stats
at a safe point. `AudioMetrics` projects records and cumulative pressure into
the same fixed OBS catalog, using a non-reused source generation so replacement
does not reset lifetime totals. Callback epochs prevent old-device records from
entering a new queue. The host must call `Close` on the callback, detach/join,
then drain; queue destruction or movement while either side runs is forbidden.
Existing `AudioEventQueue` lifecycle facts and the development watchdog remain
separate; this queue does not replace their critical-delivery semantics.

The catalog has no dynamic dimensions or per-device, bus, voice, asset or user
labels; each named instrument has one series. Counters include callback underruns,
command-queue admission rejections and retained retries, actual event-queue
telemetry drops, allocation and backend failures, voice
rejections, spatial fallbacks and stable-ID lookup failures. Gauges include queue
depths, voice counts, stream fill, memory, device format, callback budget,
occlusion staleness and bus levels. Callback/mixer/effect/spatial costs are
seconds-valued histograms. Sample rate uses the additive `Hertz` telemetry unit,
retained in local records; other units are count, bytes, ratio and seconds. A metric
without a measured source observation is unavailable, not a fabricated zero.
Callback underruns count consumed facts; separately measured telemetry drops
explain records lost under event-queue pressure. Critical retries are not called
drops, because the caller retains the work.

For AUD-010.3, `AudioCallbackViolation::DeadlineObservation` projects a drained
deadline miss into a timestamped profiler observation. Pass it to
`CaptureAudioProfilerPoint` with the original device and sample-clock correlation.
The event time marks entry to the measured block. Its measured duration and
budget remain on the drained record. Hook attempts and untimestamped observations
cannot supply a deadline point. The projection is for diagnostics only. Never
submit it to the lifecycle queue or replace its timestamp with drain time.

### Development callback safety watchdog

The build-tree-only `AudioCallbackWatchdog` instruments each SDL3 Horo render-port
invocation when `NDEBUG` is not defined. Its deadline is the negotiated block
period (`callbackFrames / sampleRate`); it measures preparation, Horo render work,
conversion and SDL stream submission, not downstream device/driver latency. The
callback publishes only fixed
epoch/sample-frame facts to a 64-slot SPSC ring, plus lock-free sampled-count and
latest-duration summaries. Per-kind records are limited to
one per sample-rate worth of frames; overflow and rate-limited counts remain
observable. `AudioBackend::DrainSafetyViolations` runs only on audio control and
returns caller-owned values for subsequent OBS formatting/storage. Callback
detachment must precede watchdog destruction. NullAudio retains deterministic
simulated time: it participates in explicit forbidden-operation hooks but has
no physical deadline samples.

Explicit callback-safety hooks run immediately before heap construction in the
Horo audio memory pool and scratch arena, and before each ingress staging mutex
attempt. These are control-only operations under the normal ownership contract;
if a supplied render port invokes one from a callback, the active backend scope
records the forbidden attempt. The hooks do not globally interpose C++/C
allocation or third-party/native locks; such operations require separate platform
or sanitizer qualification. They are inert outside the instrumented callback
scope and in `NDEBUG` builds. No callback log, exception, heap fallback, blocking
wait, or unbounded scan is added by the instrumentation itself.

## Testing

The [Voice Playback Qualification](audio-voice-qualification.md) ledger maps
AUD-003 source/test coverage and records its remaining device-recovery evidence
gates. A listed test is not a claim that its hardware/platform lane has passed.

The following is the cumulative contract catalogue. The 1.0 qualification gate
requires the AUD-001 through AUD-011 items that are implemented by that checkpoint.
Capture, procedural, advanced-propagation, adaptive-music and middleware items
become required only for products/packages that include those Post-1.0
capabilities. Documenting their tests now is not a 1.0 support claim.

Required applicable tests cover:

- voice and resource handle generations
- runtime/device/callback-epoch legal transitions and stale acknowledgement rejection
- startup cancellation/failure unwind at every acquired stage and callback-ready timeout
- mixer routing and gain behavior
- constrained-DAG root, parent, send/return, route, and feedback validation
- deterministic stable-ID topological and accumulation order across serialization,
  registration, and job-completion order
- graph-build failure, stale revision, atomic swap, last-good retention, and
  generation-safe DSP/provider retirement
- voice capacity policies
- real-time queue saturation
- streaming underrun recovery
- device loss and reopen
- WASAPI/Core Audio/PipeWire/SDL3Audio/NullAudio common backend-contract parity
  plus native per-platform hardware qualification
- native-default and explicit startup backend resolution with no registration-
  order selection or implicit SDL3Audio/NullAudio fallback
- requested, effective, API-reported, and measured format/buffer/latency separation
- explicit checked sample-rate presence and invalid/overflow rejection for every
  block and published render plan, with no hidden default-rate substitution
- layout-only conversion preserves sample rate and resampling preserves semantic
  channel roles; each operation requires its own admitted plan
- scene unload with active voices
- scene-context unload barriers under saturation, late producer completion, and replacement
- null backend deterministic clock
- callback path allocation and lock checks
- audio asset format validation
- planar block alignment/stride/capacity/silence and borrowed-lifetime validation
- exact speaker preset and native/file role-map fixtures without index reinterpretation
- ACN/SN3D Ambisonic order/count and FuMa/N3D conversion/rejection fixtures
- denormal, non-finite, internal headroom, final clamp, and integer conversion policy
- 2D vs 3D source behavior
- distance attenuation policy
- listener selection and missing-listener diagnostics
- default bus/category routing
- editor preview command path
- mixer mute/solo/volume controls
- middleware extension boundary does not bypass real-time thread rules
- third-party callback contributors negotiate the versioned ADR-069 Audio RT C ABI,
  with public-header checks rejecting vendor/native types and C++ ABI leakage
- command staging from MPSC queue to SPSC real-time buffer
- parameter automation and fade ramp behavior
- audio snapshot/ducking transitions
- gapless loop metadata preservation
- platform focus/suspension policy
- suspend/resume discontinuity, device recovery, failed reopen, and no silent Null fallback
- callback/control fatal failure, terminal reconciliation, and detachment-gated reclamation
- repeated shutdown after active, suspended, recovering, failed, and partial-start states
- decoder plugin registration and cook-time selection
- DSP node prepare/process real-time contract
- spatializer registration and fallback behavior
- exact/ordered/automatic spatial-provider resolution independent of registration
  order, including required-capability preflight failure with no stereo fallback
- optional spatial fallback observability, runtime provider fault recovery,
  device/profile/content re-preflight, and generation-safe provider retirement
- occlusion provider one-frame-late ramp behavior
- scheduled batch atomicity for timeline and animation events
- middleware event and parameter bridge validation
- locale-aware clip resolution happens before audio runtime
- middleware device lifecycle state propagation
- stable parameter ID authoring-time registry resolution
- stable event ID authoring-time registry resolution
- variation container resolves to concrete clip at voice creation
- sidechain duck node configuration and gain reduction
- occlusion provider deadline miss produces stale-value fallback and metric
- spatializer fallback emits observable metric
- parameter/event lookup failures emit observable metric
- capture permission denial, revocation, input-device replacement, overrun,
  cancellation, and shutdown
- allocation/lock checks on the capture callback path
- speech consumers cannot obtain native device handles or convert transcripts
  into implicit editor approval

### Capture and recording qualification

`HoroAudioSdl3Tests` exercises SDL's dummy recording callback through bounded PCM
overflow and capture restart. It checks that withdrawing monitor consent silences
the private source while output callbacks keep running. The speech capture test
switches from the system output to a pinned output, then drains past the old
queue capacity to verify that newly captured PCM preserves its generation,
sequence, and clock domain. Withdrawing speech consent then retires capture
while the replacement output continues rendering. `HoroAudioOfflineTests`
covers background WAV publication, cancellation, and a retry after running out
of staging space. `HoroAudioApiTests` verifies that a revoked live PCM stream
reports zero playable frames while keeping its reservation until retirement.
Stop and revocation also prevent a delayed first attachment from creating
a new render port or retirement pin. Existing ports still require detachment.

Core Audio discovery and permission observation can run without opening a
microphone. The supported-platform matrix also requires physical-device evidence
for sustained recording, input disconnect and replacement, permission changes,
and a monitored output route switch while playback is active.

Record the host, backend, tested revision, and result for each physical route.
For sustained recording, include the elapsed capture duration, overflow count,
and whether the WAV imported through the normal project asset pipeline. For
input replacement and consent withdrawal, record the observed terminal state
and verify that the outgoing stream cannot publish a recording or a speech
command. For an output route switch, verify that the private monitor retires
with the old output and that playback resumes on the replacement. Record only
aggregate outcomes and retain no microphone PCM or transcript in the evidence.

## Editor UI Wireframes

Audio editor surfaces must include an ASCII wireframe or equivalent design note
in this architecture document or in a feature-specific UI plan before
implementation begins. This applies to audio modals, pages, panels, tabs,
inspectors, and tool windows.

The wireframe is not decorative. It defines the expected layout, grouping,
alignment, primary actions, secondary actions, scroll regions, and empty/error
states before code is written.

Required wireframe coverage:

| Surface | UI Placement | Access Pattern |
|---|---|---|
| Audio Source component | Inspector | Select object with AudioSourceComponent |
| Audio Listener / Camera integration | Inspector | Select camera or listener object |
| Audio Mixer / Bus panel | Persistent dockable panel/tab | Menu: Window > Audio > Mixer |
| Audio asset import/cook settings | Inspector + Project Settings | Select AudioClip asset or Project Settings > Audio > Import |
| Audio preview | Inline inspector panel | Select clip/asset, click Preview |
| Active Voices / Profiler | Profiler tab or dedicated Audio Profiler panel | Menu: Window > Audio > Profiler |
| Missing clip/listener/bus diagnostics | Diagnostics/Validation panel + inline inspector warnings | Scene save/validation or build |
| Project Settings > Audio > Focus Behavior | Project Settings page | Edit > Project Settings > Audio |
| Per-platform audio profile | Project Settings page | Edit > Project Settings > Audio > Platforms |

Modal usage for audio is restricted to:

- import conflict resolution
- missing dependency repair wizard
- destructive mixer/bus reset confirmation
- delete bus with active references confirmation
- unsaved mixer changes prompt

Persistent audio tools (mixer, profiler, bus meters) should not be modals.
They must remain visible while the user edits the scene so audio state can be
compared against scene state.

Example mixer panel wireframe:

```text
+--------------------------------------------------------------+
| Audio Mixer                                           [Reset] |
+----------------------+---------------------------------------+
| Buses                | Selected Bus: SFX                     |
|                      |---------------------------------------|
| > Master             | Volume     [-----------o-----]  -6 dB |
|   Music              | [ ] Mute   [ ] Solo                   |
|   SFX                | Route      Master v                   |
|   UI                 | Effects                               |
|   Voice              |   + Gain                              |
|   Ambient            |   + Low Pass                          |
|                      |                                       |
+----------------------+---------------------------------------+
|Output: 48 kHz / 512 frames | Voices: 24 active, 3 virtualized|
+--------------------------------------------------------------+
```

Example audio source inspector wireframe:

```text
+--------------------------------------------------------------+
| Audio Source                                                 |
+--------------------------------------------------------------+
| Clip        [ explosion_01.ogg                         ... ] |
| Bus         [ SFX                                      v   ] |
| Mode        (x) One Shot  ( ) Loop  ( ) Stream               |
| Spatial     ( ) 2D        (x) 3D                             |
| Volume      [-----------o-----] 0.80                         |
| Pitch       [------o----------] 1.00                         |
| Priority    [ Normal                                   v   ] |
|                                                              |
| Attenuation                                                  |
|   Min Distance [ 1.0 ]   Max Distance [ 40.0 ]               |
|   Rolloff      [ Linear                              v   ]   |
|                                                              |
| [Preview] [Stop]                              [Apply]        |
+--------------------------------------------------------------+
```

Implementation should not introduce a modal/page/tab whose layout expectation
has not been captured at architecture-note or feature-plan level. If the
implementation intentionally deviates from the agreed wireframe, the design note
or feature plan must be updated in the same change.

## Usage Scenarios

| Scenario | UI action | Runtime path | Result / note |
|---|---|---|---|
| 1. Asset import | Project panel → Assets/Audio/SFX → Import Asset → `explosion.wav` | Import dialog → AssetImporter validates WAV → AudioCooker builds platform formats → AudioClip asset + registry | The asset appears in the browser; the inspector shows duration, sample rate, and loop settings |
| 2. Add Audio Source | Hierarchy → Player → Add Component → Audio → Audio Source → sound (clip or variation container)/bus/mode/spatial/preview | AudioSourceComponent serializes into the scene → SceneRuntime extracts the transform → sound resolves → CreateVoice → MPSC → SPSC → callback → SFX bus → mixer | Preview uses the normal command queue rather than a separate bypass |
| 3. Configure a mixer bus | Window → Audio → Mixer → set SFX bus volume to -6 dB, mute, or editor-only solo | AudioFrontend coalesces redundant commands → SwapMixerGraph / SetVoiceParameters → apply at the buffer boundary | Mute affects the runtime SFX bus; solo is not serialized into the scene |
| 4. Post-1.0 middleware event | Inspector → Audio Source Kind: Middleware Event → StableEventId from registry (authoring name `enemy_footstep`) | AudioFrontend → VoiceRegistry proxy slot/cost reservation → IAudioMiddlewareEventBridge → AudioEventInstanceId | Native and middleware voices share the same voice budget and policy |
| 5. Trigger a snapshot | Game code: `AudioMixer.ApplySnapshot("pause_menu")` | AudioFrontend snapshot command → Mixer ramps Music↓, UI↑, SFX↓ | Ducking applies without clicks or pops |
| 6. Animation event | Animation editor → frame 42 → Event type: Play Audio Clip → `footstep_run` | Animation becomes a command producer → CreateVoice + StartVoice with timestamp | Sound remains synchronized without polling Animation from the audio thread |
| 7. Timeline-synchronized audio | Timeline → align explosion/dialogue/music cues to one timestamp | Timeline → ScheduledCommandBatch → SPSC → callback applies atomically | Sounds start with sample-accurate synchronization |
| 8. Mobile focus loss | User switches to another application | Host focus event → Project Settings > Audio > Focus Behavior authors `audio-focus-policy.json` → AudioRuntime reads policy → gameplay buses pause while music continues | Game audio does not leak; playback resumes according to policy on return |
| 9. Audio Profiler | Window → Audio → Profiler | Callback publishes bounded metrics → observability queue → panel reads; callback does not log or allocate | Real-time cost remains visible without disrupting the audio thread |
| 10. Localized dialogue | Project locale is tr-TR; scene uses the `dialogue_greeting` clip | Asset pipeline resolves `dialogue_greeting` → `dialogue_greeting_tr-TR` → runtime receives the resolved AssetId | Runtime does not interpret locale; it sees only the final AssetId |

## Related Documents

- [Audio Mixer UI Reference](../../../mock-studio/designs.md#architecture-runtime-audio-mixer): bus routing, DSP chains, meters, and middleware bridge status panel.

- [Asset Pipeline](./asset-pipeline.md)
- [Runtime Lifecycle](./runtime-lifecycle.md)
- [Scene Runtime](./scene-runtime.md)
- [Game UI And HUD](./game-ui-and-hud.md)
- [Configuration System](../foundation/configuration-system.md)
- [Accessibility Architecture](./accessibility-architecture.md): Semantic caption cues independent of playback; fixed-size audio-only metadata
- [ADR-015: Accessibility Ownership, Typed Transport and Non-Gating Policy](../../adr/015-accessibility-ownership-typed-transport-and-non-gating-policy.md)
- [Observability Metrics And Profiling](../observability/observability-performance.md)
- [XR Architecture](./vr-ar-architecture.md)
- [Editor AI Agent Architecture](../editor/editor-ai-agent-architecture.md)

### Deterministic physical voice admission (AUD-003.5)

`EvaluateAudioVoiceAdmission` in AudioApi consumes a complete, strictly
handle-ordered runtime projection and up to eight applicable concurrency buckets.
These include both authored groups and source-local limits; neither overrides the
other. Each bucket state must match the global registry projection. The exclusive
Audio control owner evaluates and commits one request before evaluating another.
The evaluator retains no spans and creates, stops, releases or renders no voice.
Valid evaluation allocates nothing. Validation is linear per bucket; victim
selection is bounded by voice count times bucket count times log(bucket size).

Created/Ready/Scheduled reservations and Stopping work can hold physical capacity;
Virtual states cannot hold physical reservations. Terminal states may retain a
physical reservation until render retirement; they cannot be stolen. Paused
reservations are explicit. Native
voices and event proxy reservations occupy the same physical budget; protected
proxy owners set `stealable=false`. Terminal slots remain owned until normal
reconciliation. A replacement decision does not authorize premature reuse of
in-flight render storage: control schedules the selected victim's stop and waits
for detachment/retirement before realizing the replacement.

At a full ceiling, Reject rejects the incoming request; Allow also respects the
ceiling. Oldest and Replace select minimum admission order. Quietest selects
minimum effective post-attenuation gain; LowestPriority selects minimum priority;
Furthest selects maximum distance in a common frame. Ties use minimum admission
order, then the complete generation-safe handle. Stopping, terminal and protected
voices are never victims. A victim must free *every* saturated bucket and, when
physical capacity is full, a physical reservation. If no single victim can do so,
the request rejects. A lowered budget already exceeded rejects until reconciled.
Cooldown rejects even when the instance limit is simultaneously full. Every
normal result carries exactly one reason and only replacement carries a victim.

Virtualize permits virtual admission only when physical capacity is the sole
restriction. It never evades a counted-instance limit or cooldown. AUD-003.6 owns
virtual cursor advancement and realization; AUD-016.6 owns middleware state and
full-replacement exceptions. Neither provider may silently exceed this shared
budget. No middleware exception is implicit in the evaluator.

The control profile can lower `AudioVoiceAdmissionRequest::maximumVirtualVoices`
independently of the physical limit. Each nonterminal voice with no physical
reservation consumes one virtual slot, including pending starts and paused
virtual voices. A full virtual pool rejects a fallback with `VirtualCapacity`.
Physical admission still works at exact virtual capacity. Lowering the limit
below current usage rejects further admissions until reconciliation. The field
defaults to `MaximumAudioVoiceSlots` and the reason appends to the enum. Rebuild
native consumers for the request layout change.

Control-side resource rejections retain their existing error identities.
The diagnostic code under `audio.budget.*` names the first exhausted dimension,
and its message reports the requested charge and remaining capacity. Stream
admission checks combined ring, decode, worker and package bytes before slots.
Resampler plans check sample products, history bytes and look-ahead frames in
that order. Mixer compilation retains profile and asset context on the outer
error and attaches the budget diagnostic to the underlying cause. These work
bounds are admission estimates. Measured callback deadlines remain the
watchdog's responsibility.

Migration: concurrency enum values 0 through 4 retain their meanings. The old
`StealLowestPriority` alias incorrectly serialized as quietest; existing persisted
`steal_quietest` continues to mean quietest. Recompiled callers using the priority
name now receive distinct priority behavior (value 5). Scene source parsing and
writing support `steal_lowest_priority`, `steal_furthest` and `replace` explicitly.
The additive admission header is owned by AudioApi and covered by its generated
public-header consumer. Existing registry and eligibility callers are unchanged.
