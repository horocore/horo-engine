# Codec capability admission

AUD-011.2 adds a control-side contract for verified, in-process host adapters in
`HoroAudioApi`. Use `Horo/Audio/AudioCodecProvider.h` after the host has approved
an adapter. The descriptor carries C++ host types and stays inside the host.
Extension discovery, native code loading and import execution remain outside
this contract.

Pass `AudioCodecProvider::Create` the media registry and one or both version 1
families. The registry must contain each exact container, codec and optional PCM
representation. Invalid declarations reject the entire candidate. Keep the
previous provider if validation fails. A WAVE PCM importer and a cooked PCM
worker can coexist even when they use different containers.

* `CheckImport` checks only the offline tuple and source byte ceiling. It grants
  no decoder access and runs no importer.
* For runtime decoding, supply a cooperative, bounded package opener, its typed
  context, worker limits, minimum scratch, seek capability and a weak reference
  to the host's `AudioExtensionLifetime` with its exact activation. The host
  keeps the barrier alive and its lease retains the context and code.
* On control, call `Admit` with the package binding from trusted metadata, the
  stream request and optional preflight cancellation. A service built with
  `CreateLive` suffices without a default package source. Keep direct package
  source APIs for trusted first-party composition. Never wrap an importer in
  a package source.

The host serializes admission and unload. Each successful reservation holds
its own activation pin through worker join and decoder release. Starting
unload closes new admissions even through a cached descriptor. After admission
use service stop and retirement for cancellation. The worker must open a
decoder matching the requested specification before publishing PCM. The render
port consumes buffered PCM without negotiating capabilities or invoking code
from the provider.

Unsupported family versions return `OperationUnsupported`. Registry errors
propagate unchanged. A missing runtime or closed activation returns
`ProviderUnavailable`. Decoder memory, frame or channel bounds return
`CapacityExceeded`, unsupported seeking returns `SeekUnsupported`, and
preflight cancellation returns `Cancelled`. The streaming service retains its
own aggregate memory limits and worker failure reporting.
