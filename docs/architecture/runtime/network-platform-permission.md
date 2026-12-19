# Platform permission for a packaged transport

[NET-011.5](https://github.com/horocore/horo-engine/issues/1194) reserves a
host-side policy for platforms with session or compliance restrictions.
The product's private, platform-gated adapter owns SDK handles, user
credentials and compliance decisions. The open build requires no vendor SDK.
The desktop package platform list and version 1 project format are unchanged.
A shipping console still needs its own qualified packaging and native adapter.

## Activation order

1. The trusted product composition creates the package binding. For restricted
   products always engage `platformPolicy`, even when no adapter is installed.
   Only unrestricted hosts may omit it. Project, package and network inputs
   cannot choose or remove this policy.
2. On the owner thread, verify and enable the module, read the current host
   revision and call `Start` with the exact selected target. The normal project,
   product, package and host checks run before requesting permission.
3. The host supplies a synchronous, nonblocking `authorize` callback. Use
   the request's project fingerprint, build, revisions, role, provider and
   protocol to check the private platform session. Keep prompts and asynchronous
   SDK work outside this callback. Return `Unavailable` until ready. A policy
   restriction maps to `TransportBackendUnsupported`. Missing credentials,
   missing adapter, unknown outcomes and adapter exceptions map to
   `TransportBackendUnavailable`. Neither case selects a fallback.
4. Approval requires a live cancellation token. The host keeps its source
   and cancels it on sign-out or restriction changes. Revocation during the
   factory call cancels the returned instance before publication. Repeating
   a successful start for the same live target reuses its permit. Changing
   the target requires a new activation and approval.
5. On revocation, quiesce and withdraw the module on the owner thread.
   `Facts`, `Status` and `Start` also observe revocation and shut down the
   expired registration before reporting it unavailable. The adapter owns
   immediate traffic suspension between owner-thread checks. The permission
   governs local transport activation only. Peer authentication and game
   admission remain separate.

The headless `HoroNetworkTransportPackageTests` use the real package lifecycle
and an injected local policy. They cover an unrestricted legacy binding,
unavailable or rejected approval, stale generations, reentrant shutdown,
incorrect inventory, retry and revocation without platform credentials.
