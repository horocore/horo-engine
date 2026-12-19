# Optional network service discovery

NET-011.3 adds a client-side boundary for platform matchmaking, identity-assisted
discovery, relay and NAT traversal. Direct connections, dedicated servers and
deterministic transports continue to work without an external provider.
Existing version-one project settings and network product manifests need no
migration. They grant no discovery capability on their own.

## Ownership and configuration

The application host chooses a service explicitly. It maps a stable
`NetworkExternalServiceId` to an approved adapter and owns the platform session,
provider tokens, signaling, credentials and any asynchronous work. Keep these
private to that adapter. A service ID is independent of transport provider IDs,
player identities, session handles and platform user IDs.

Supply `NetworkDiscoveryTarget::packaged` from the approved client package
binding for this exact build, project fingerprint and transport provider.
Supply `installed` independently from the current host capability publication.
Missing evidence disables discovery. Refresh the host revision whenever the
adapter, its capabilities or the active platform session changes. Never derive
either declaration from a provider response. The optional binding lives outside
the version-one transport manifest. Its production and verification belong to
the packaging host.

## Request lifecycle

1. On the owner thread, select an explicit route and issue a fresh, strictly
   increasing ticket generation. Preserve the generation across owner replacement
   while older callbacks can still arrive. Never wrap or reuse a generation.
2. Call `NetworkServiceDiscovery::Begin` before dispatch. It assesses the client
   with `AssessNetworkTarget` and independently checks packaged and installed
   discovery, route and optional identity capabilities. A relay or traversal
   request cannot fall back to a direct hint.
3. The host dispatches work only after success. Marshal completion back to the
   owner thread with the original ticket and current target evidence. Call
   `Cancel` on timeout, dispatch failure, logout or teardown. Cancel external
   work and drain callbacks before releasing the adapter or owner.
4. `Resolve` consumes the matching pending ticket once. A changed target,
   revoked capability or invalid address rejects that request. A foreign or
   late completion leaves the current pending request intact. The slot holds
   bounded value types and retains no external callbacks, service pointers,
   provider payloads or endpoint history.

A resolved address is an untrusted connection hint. The host still applies
its destination and exposure policy. The selected transport must establish
connectivity, and the normal session controller must negotiate, authenticate
and obtain server admission before gameplay. Discovery cannot issue a peer,
connect a socket, activate a backend or publish a session. Identity support
only qualifies the requested adapter capability.

## Offline verification

Run the `[network][discovery]` tests with the in-memory target fixture and
loopback address. They cover legacy configuration round trips, unavailable
capabilities, role and package mismatches, host replacement, cancellation,
duplicate callbacks and generation exhaustion without starting a service.
