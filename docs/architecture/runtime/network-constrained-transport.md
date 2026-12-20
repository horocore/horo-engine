# Cooperative client streams

NET-011.4 reserves an opt-in profile for a client that can progress a reliable
ordered stream only through the host's event loop. A browser or restricted
socket host can use this contract when its provider has those properties.
Other transports retain their own delivery, threading and role contracts.
[ADR-097](../../adr/097-default-real-time-transport-backend.md) keeps provider
selection explicit.

## Host contract

1. Bind the exact installed backend and provider through
   `TransportTargetBinding::cooperativeStream`. Supply the qualified Horo
   protocol ID and same-major version range. Set `ownerPumpAvailable` only if
   the host can make bounded, nonblocking progress on the owner thread.
   A provider that needs a blocking wait or a dedicated polling worker does
   not qualify for this profile.
2. Seal composition and call `CaptureNetworkTargetHostFacts`. The capture
   copies the profile with the corresponding registration without activating
   any factory. Refresh the host revision whenever the profile or pump
   availability changes. Discard selections carrying the previous revision.
3. Call `AssessNetworkTarget` on the exact product, package inventory,
   host, project and invocation. A missing pump or a selected listen or
   dedicated server role yields `Provider / HostUnsupported`. A wire family
   or selected version outside the provider's qualification yields
   `Protocol / Incompatible`. The ordinary product and host protocol checks
   still apply.

The package and installed provider must both expose `ReliableOrdered` as
their only available delivery policy. Neither may advertise per-message
deadlines. Logical channels and message sizes remain subject to normal
negotiation. A project requiring unordered delivery, datagrams or mandatory
deadlines cannot use this stream. No request is rewritten and no fallback
provider is selected.

## Packaging and verification

The profile describes host execution and is absent by default. Existing v1
product manifests and migrated project settings need no new fields. Host
facts remain necessary for assessment after migration. Wire manifest
generation also runs target assessment, so automated verification must
supply current host evidence. An absent profile on a desktop or headless
provider preserves its existing behavior. Rebuild consumers of the extended
host fact and binding structures together.

The `[cooperative]` target tests exercise client admission, protocol and
delivery rejection, and automated wire manifest gating. The sealed composition
test verifies that capture keeps the profile scoped to its exact backend.
These checks run in memory. They add no browser platform identifier, SDK,
event loop implementation or live provider.
