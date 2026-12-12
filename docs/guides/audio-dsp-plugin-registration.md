# Registering a trusted Audio DSP insert

`AudioDSPPluginRegistry` is an Audio control-owner adapter for the proposed
[ADR-069](../adr/069-audio-extension-capability-and-abi.md) handoff. The
extension host must verify the installed artifact, complete descriptor digest,
entry-point ownership and high-trust native `audio.dsp.node` approval before
supplying an `AudioDSPApproval`. Its lease pins the exact loaded module. Project
data cannot grant approval. Audio performs no package discovery or loading.

## Version 1 limits

The C table in `Horo/Audio/AudioDSPPluginABI.h` covers one main input and one
output in the same canonical mono or stereo layout. It uses binary32 planes
aligned to 64 bytes. The sample rate must match the selected bus. Each
contribution binds a unique stable ID to an existing gain insert in the
registration graph. The parameter is linear gain in [0, 16]. The mixer converts
the authored decibel value and supplies sample automation. Bypass copies input
inside the host. Arbitrary plugin parameters, sidechains and new persisted
effect kinds require separate contracts.

The module implements the exact v1.0 table with all four real-time guarantees.
The host supplies nonempty, zeroed state and shared block scratch. The module
may keep its state contents until paired destruction. All block, sample and
scratch pointers expire when the call returns. Process and reset must complete
without allocation, blocking, logging, external calls or exceptions. The
provider reports the processed extent, remaining tail and operations for every
call. The host checks these declarations and finite output. Native code still
requires trust and independent qualification.

## Control and retirement

1. Pass the approved identity, verified contribution set and matching graph
   catalog revision to `Register` on a single control thread. Activation
   generations must increase, including after revocation.
2. The normal mixer compiler admits graph topology, state and scratch storage,
   callback work, latency and tail limits. It prepares each instance, probes
   full and one-frame blocks on private planes, then resets it. Failure leaves
   the previous catalog intact. A failed prepare cleans up its own partial
   initialization. The host pairs every successful prepare with one destroy.
3. Publish the returned plan through `MixerGraphRuntime`. `Find` exposes only
   the committed contribution ID. `Compile` can prepare another graph using
   the same owner and activation. Neither call publishes a graph to a callback.
4. Any live processing fault fails the block to mixer silence and closes that
   catalog to new graph admission. Revoke the exact generation on disable or
   trust loss, then arrange normal graph retirement. Leases remain pinned
   through the final instance destruction after acknowledgement or detachment.

Run `HoroAudioMixerTests "[plugin]"` for trust, table, resource, preparation,
rollback, callback and retirement tests. The test module runs in process
without device access. Allocation counters and debug safety hooks cover the
instrumented calls only. They cannot prove an arbitrary native module safe.
