# Networking Architecture

## Purpose

This document defines the optional network transport, connection lifecycle,
message serialization, asynchronous I/O, security boundaries, runtime
integration, and observability for Horo Engine.

Networking is an optional engine capability. Hosts, tools, and games that do not need it
do not construct, link, or activate concrete transport backends.

`HoroEngine::NetworkTransportPolicy` owns backend selection and lifecycle
composition against the neutral `HoroEngine::NetworkApi` contracts. Existing
`HoroEngine::NetworkRuntime` consumers inherit the policy header and symbols
through its public link. The `network-core` profile builds contracts and policy
without the Scene runtime or a native transport. Its tests use the deterministic
Null transport when they need a backend.

Run `cmake --workflow --preset ci-network-core` to configure, build and test
the isolated profile used by Linux network CI. It checks target manifests,
wire schema compatibility, deterministic delivery and transport selection.
CTest writes `build/ci-network-core/ctest.xml` and fails on an empty suite.
The CLI module test and CI both select `HORO_NETWORK_CORE_ONLY`. The full
application graph separately verifies release archives and provider packages
in `HoroNetworkSchemaReleaseTests` and `HoroNetworkTransportPackageTests`.
These tests require application libraries and the extension fixtures. Neither
the portable profile nor the package tests require a live server.

Future Character replication/rollback must consume
[ADR-092](../../adr/092-character-controller-determinism-and-state-composition.md)'s
canonical typed state/codec rather than defining another authoritative Character
field set. Network authority, interest, baselines, prediction, packet framing,
compression, acknowledgement and security remain Network-owned. Exact canonical
deltas may wrap the state; lossy presentation snapshots are distinct and cannot be
used for canonical restore/hash. Connection/session/packet state never enters the
Character checkpoint.

## Core Decisions

- **Strict Layered Architecture**: Networking is separated into target-level tiers: public contracts and types (`HoroEngine::NetworkApi`), session coordination and replication runtime (`HoroEngine::NetworkRuntime`), and private concrete transport backends (`HoroEngine::NetworkTransportNull`, `HoroEngine::NetworkTransportGNS`).
- **Production Baseline**: ADR-097 selects open-source GameNetworkingSockets (GNS) for production direct-IP real-time transport. Null remains the deterministic/offline backend; ICE/P2P, relay and provider integrations require explicit optional composition.
- **Transport vs Session Split**: `INetworkTransport` is a packet-transport abstraction. Protocol negotiation, authentication, replication, and `NetworkSession` live in `NetworkRuntime`. Transport backends do not implement application authentication.
- **Admission Before Gameplay**: Transport directional readiness (`Accepted` inbound, `Connected` outbound) creates a pre-active session only. The runtime's bounded admission controller is the sole authority that may negotiate, authenticate, activate and publish a session to gameplay.
- **Host-Owned Trust**: The composition root supplies an immutable loopback-development, LAN or remote trust-policy snapshot. Project data, peers and transports cannot choose trust roots, weaken authentication or widen bind scope.
- **Handle-Based Public Transport API**: Public transport operations use `INetworkTransport` plus generation-checked `ConnectionHandle` / `ListenerHandle` values. `ITransportConnection` and `ITransportListener` are not public types.
- **Complete Native Encapsulation**: Public headers expose zero OS socket descriptors (`SOCKET`, `int fd`), OS socket headers, TLS/OpenSSL contexts (`SSL*`), event loops, or GNS/provider transport structures.
- **Optional Link and Composition**: Single-player games, asset tools, and offline CLI utilities compile and run without linking transport backends. Products can compose `NetworkTransportNull` or omit the network runtime entirely.
- **Host-Owned Injection**: The composition root instantiates a concrete transport and transfers unique ownership into `NetworkRuntime`. `NetworkRuntime` never links a concrete backend directly.
- **Thread Isolation & Zero I/O State Mutation**: Network I/O executes on dedicated background worker threads owned by the concrete transport that needs them. I/O threads never directly mutate Scene, ECS, Entity, Component, Editor, or Gameplay state.
- **Transport-Owned Cross-Thread Queues**: The transport owns inbound event and outbound send queues. `NetworkRuntime` observes inbound traffic only by calling `PollEvents()` on the simulation thread.
- **Dedicated Frame Schedule Phases**: Inbound transport events and session state updates are processed on the simulation/main thread during `FrameScheduler::Phase::NetworkPoll`. Outbound replication snapshots and RPCs are serialized and submitted during `FrameScheduler::Phase::NetworkFlush`. These phases do not depend on render command extraction.
- **Copy-On-Send Payloads**: `Send()` copies caller payload bytes before returning. The transport does not retain the caller-provided span.
- **Bounded Queues and Backpressure**: Inbound and outbound message queues enforce fixed capacity bounds and deterministic drop/rejection policies for overloaded connections.
- **Explicit Schemas & Negotiation**: Messages use typed schemas and handshake negotiation. Raw C++ memory layout, vtables, pointers, and unstructured object graphs are never serialized.
- **Deterministic Cancellation and Shutdown**: Every connection reaches a definitive terminal state. Disconnections, timeouts, cancellations, and engine shutdown follow bounded, leak-free teardown protocols.
- **Opt-In Prediction**: NonPredicted is the baseline and constructs no history/replay machinery. LocalPrediction and RollbackResimulation require validated ADR-100 descriptors, bounded histories and owner-provided fixed-tick hooks.
- **Network-Owned Scheduling**: One NetworkRuntime scheduler applies immutable renderer-independent project profiles, per-connection bandwidth/work/queue ledgers, bounded interest and weighted-deficit fairness.
- **Single Capture Strategy**: ADR-175 captures declared canonical state once at the post-commit owner safe point into bounded immutable NetworkRuntime storage. Dirty marks are lossy scheduling hints; polling component memory and gameplay-owned replication shadows are prohibited.
- **Typed Runtime Mode Plan**: ADR-102 separates package-supported modes from the one standalone, client, listen-server or dedicated-server plan selected before world publication. Gameplay receives world/session-generation-scoped roles and capabilities; process globals, locality and headless state never grant authority.
- **Shared Typed Configuration**: ADR-103 applies ADR-009 once across editor, CLI, MCP, CI and packaged hosts. Project defaults, preview preferences, release role, host requests and credential bindings retain distinct owners; product capability/security floors constrain runtime selection.

### Host mode composition boundary

`ResolveNetworkModePlan` consumes one admitted `AssessNetworkTarget` result and its
exact selection. It validates the closed Standalone/Client/ListenServer/
DedicatedServer world shape, distinct Scene instances, server-only authority epoch,
and host presentation selection before any factory runs. A mode plan is immutable
for its host generation; neither listener presence nor a renderer/headless state
can create authority. The application composition root supplies concrete factories
for the required transport, session, replication, Scene, Physics and optional
presentation/local-player participants. `NetworkRuntime` owns no concrete factory.

`NetworkModeComposition` prepares the complete selected participant set, activates
it through the same ordered lifecycle, and publishes world-scoped role evidence
only after all participants succeed. Standalone invokes no transport, session or
replication factory. Dedicated uses the same authority-world Scene/Physics and
network participant contract as listen mode, with no GUI, renderer, audio, input
or local-player participant. Absent presentation participants are no-ops in the
canonical `RuntimePhase` schedule, not an alternative headless scheduler. The
runtime host, not this contract, drives `FrameScheduler` and supplies concrete
Scene/Physics implementations.

The headless `horo-engine --run-network-product` path is an application-owned
composition consumer. Its product declaration is baked into that executable;
package inventory is derived from its actual optional GNS link edge, never from
the selected mode. The no-GNS artifact declares standalone only and invokes no
transport factory. The GNS artifact may select client, listen or dedicated only
with explicit bind/connect endpoints; it does not substitute Null or loopback for
an unavailable production provider. `NetworkProductHost` applies target admission
before factory invocation and installs the mode as a `RuntimeHost` participant, so
all modes execute the same canonical phases. `HeadlessNetworkServices` supplies
the same runtime Scene and canonical Physics world construction to standalone,
listen and dedicated worlds; dedicated selects no presentation or local-player
factory. This built-in minimal Scene is not a general authored-project loader.
The reference executable has no installed credential/trust authorities: native
`Accepted` and `Connected` events are bounded by its transport poll and explicitly
closed, never admitted as gameplay sessions. Hosts that provide trust authorities
can use the [player roster](network-player-roster.md) after peer activation
(NET-007.3). Typed project/map launch belongs to NET-007.4.

Client session exposure requires `PeerSessionLifecycle::AdmitGameplay` for the
exact connection and generation; pre-Active transport connectivity is invisible
to gameplay. Disconnect revokes only the matching client session and never
promotes it to standalone or transfers the listen server's authority. Aggregate
travel prepares all replacement Scene/Physics/local-player participants, then
swaps fresh Scene and authority identities at `CommitDeferredLifecycleChanges`;
failure retains the old pair. Shutdown revokes role views first and releases
participants in reverse construction order. Host-provided factories remain
responsible for their concrete worker, lease, and native-resource teardown.

Travel copies the validated world set before invoking service factories. A
callback cannot start another replacement during preparation. Shutdown during
construction, preparation or activation unwinds detached services in reverse
order without publishing them.

The private application `ClientSessionOwner` retains the exact shared
`PeerSessionLifecycle` supplied by the host trust authority. Its explicitly
selected `NetworkProductSessionClock` retains its source and defines a positive
tick quantum and nonnegative epoch shared with admission deadlines. Ticks are
one-based integer intervals, never render-frame counts or implicit wall time.
Non-standalone products require that capability before factories run; standalone
omits it. The reference product selects a millisecond domain from a retained
monotonic source, without installing a credential authority.

At the start of `NetworkPoll`, the application publishes one clock tick and
expires its admitted lifecycle **before** invoking Transport. The same published
tick reaches the inbound dispatcher, so a packet at credential/deadline equality
cannot dispatch gameplay. The existing Session service boundary then reconciles
transport-produced close/failure/cancellation before Scene/Physics callbacks;
service ordering remains Transport, Session, world services. Clock rollback
permanently fails closed, revokes the role and rejects queued travel. Recorded
travel failures survive automatic/explicit shutdown until consumed once; a new
travel request cannot erase an unread result. Shutdown discards an unexecuted
request without inventing a failure. Independent hosts start with no prior result,
and a retired owner cannot restart. Original
canonical terminal kind/reason survives later native failure and shutdown.

The same owner observes the dispatcher's non-packet events. A terminal affects
only its exact connection handle; a replacement session requires a new transport
generation because native events do not carry a gameplay-session generation.
Unknown connectivity is closed, never authenticated. Transport services detach
the borrowed binding before native destruction, including partial preparation
rollback. Detach retires the binding, and restart requires a fresh owner.
Shutdown terminalizes the retained peer before its borrowed diagnostics/services
retire. This private host migration replaces caller-supplied admission ticks and
borrowed lifecycle references with the explicit shared lease/domain; the product
launcher and concrete host fixtures use that same seam. It neither defines a
pre-active wire protocol nor installs credential/trust services.

Headless network world activation consumes the complete authored replication
inventory against the actual immutable native/Lua registration generation. The
actual world request selects ServerActivation or ClientActivation; missing policy,
Unknown completeness and an explicit mismatching operation fail closed. Empty
complete inventory remains distinct from unknown metadata, and a no-gameplay
world assesses against no installed modules. Standalone intentionally omits this
network gate. Admission grants neither authentication nor state-apply authority.
Native policy runs after inert registry freeze and before service factories or
module Start; Lua policy runs before behavior activation. Gameplay retains the
accepted descriptor/code lease until callbacks and registries are retired, then
releases it before native module retirement. Failed travel keeps the old world
and its accepted generation; no schema or module is inferred from requirements.

## Target Topology and Module Ownership

The network subsystem is organized into four distinct CMake targets with strict compile-time boundaries:

```text
               +---------------------------+
               |   HoroEngine::Foundation  |
               +-------------+-------------+
                             ^
                             |
               +-------------+-------------+
               |   HoroEngine::NetworkApi  |
               +------+--------------+-----+
                      ^              ^
                      |              |
+---------------------+----+   +-----+-------------------------+
| HoroEngine::NetworkRuntime|   | Concrete Transports (Private) |
| (depends also on Runtime) |   | - NetworkTransportNull        |
+---------------------------+   | - NetworkTransportGNS         |
                                +-------------------------------+
```

### 1. `HoroEngine::NetworkApi`

- **Role**: Backend-neutral public interface and data type definitions.
- **Direct Dependencies**: `HoroEngine::Foundation` only.
- **Public Header Location**: `include/Horo/Network/`
- **Exposed Contracts**:
  - Stable value types: `NetworkAddress`, `NetworkId`, `DeliveryPolicy`, `ChannelId`, `NetworkRole`.
  - Generation-checked opaque handles: `ConnectionHandle`, `ListenerHandle`.
  - Result and error types: `Result<T, NetworkErrorCode>`, `NetworkErrorCode`, `DisconnectReason`.
  - Message abstractions: `MessageView`, `ConstMessageSpan`, `IMessageSerializer`.
  - Transport interface and events: `INetworkTransport`, `ITransportEventConsumer`, `TransportEvent`, `TransportConnectionState`, `TransportCapabilities`.
  - Replication schema contracts: `ReplicationSchemaId`, stable `FieldId`, `ReplicationSchemaVersion`, field descriptors, canonical codec bindings and `ReplicationCondition`.
  - RPC declaration contracts: stable `RpcId`/`RpcParameterId`, typed parameter
    codec bindings, immutable descriptor generations, direction, delivery,
    recipient, caller-permission, rate and payload bounds. Executable handlers
    remain outside descriptor construction and later require exact accepted-ID
    binding by NetworkRuntime and the gameplay owner.
- **Not Public**: `ITransportConnection`, `ITransportListener`, native peers, OS sockets, and backend queue types.

### 2. `HoroEngine::NetworkRuntime`

- **Role**: Session management, protocol negotiation, authentication, replication coordination, and simulation-thread dispatch.
- **Direct Dependencies**: `HoroEngine::NetworkApi`, `HoroEngine::Foundation`, `HoroEngine::Runtime`.
- **Does Not Own**: Transport I/O threads, native connection objects, or the cross-thread inbound/outbound queues. Those remain inside the injected transport.
- **Construction**: Receives `std::unique_ptr<INetworkTransport>` from the host composition root. The runtime destroys the transport only after `Shutdown()`.
- **Key Components**:
  - `NetworkRuntimeCoordinator`: Owns the injected transport and active sessions, and ticks during `NetworkPoll` / `NetworkFlush`.
  - `NetworkSession`: Application-facing session that starts after inbound `Accepted` or outbound `Connected` readiness.
  - `SessionAdmissionController`: Owns bounded compatibility, peer trust, credential verification and activation before gameplay dispatch.
  - `SessionStateMachine`: Manages session transitions (`Created` -> `Negotiating` -> `Authenticating` -> `Activating` -> `Active` -> `Closing` -> `Closed`).
  - `ReplicationManager`: Pins the validated schema generation and manages explicit dirty hints, immutable captured snapshots, baselines, interest, wire routing and validated apply commands without owning gameplay state.
  - `MessageDispatcher`: Routes incoming RPCs and replication payloads to registered game handlers on the simulation thread.

### 3. `HoroEngine::NetworkTransportNull`

- **Role**: Deterministic in-memory loopback and null transport backend.
- **Direct Dependencies**: `HoroEngine::NetworkApi`, `HoroEngine::Foundation`.
- **Must Not Depend On**: `HoroEngine::Platform`, OS sockets, or a network I/O thread.
- **Purpose**: Unit testing, CI verification, single-player offline simulation, and synthetic latency/loss testing harnesses. `PollEvents()` and `Send()` run on the caller thread against in-memory queues.

The backend has three explicit modes: network-disabled rejection, in-memory
loopback, and a versioned seeded impairment scenario. Scenario evaluation uses a
fixed integer generator and stable draw order for latency, jitter, loss,
duplication, and reordering. Fragmentation copies into prepared fixed slices, and
all scheduled delivery, payload, connection, message, byte, and rate work remains
bounded. Exact connection and queue-ticket generations fence replacement and late
delivery. Disconnect and shutdown are explicit caller-thread lifecycle events.
Null/simulated evidence qualifies deterministic orchestration only; it never
qualifies native sockets, encryption, latency, or production throughput and is
never an implicit fallback from a failed production backend.

`NetworkChaosScenario` is an explicitly composed `NetworkTransportNull` test/preview
owner, not a decorator around a production transport. Its default profile is
`Disabled`; release composition must preserve that policy. Every send, close and
tick carries the exact pinned host/session generation. A scenario cannot discover
another transport, listener, session, or credential authority.

The versioned replay input copies up to 16 unique initial connection slots, 128
ordered timeline actions and 64 expected checkpoints into fixed storage. The
finite duration and declared event-drain budget are part of replay identity.
Timeline actions run before the tick's delivery drain, using consecutive relative
ticks. Impairment replacements preserve seed/random-stream identity and fragment
storage; they affect future sends without rewriting queued deliveries. Stalls
retain bounded work while rate-budget ticks advance. Disconnect removes pending
old-generation deliveries. Restart retains the real old-generation disconnect
event and defers opening the exact next generation until that event is drained.
Stalls and a saturated output budget preserve this bounded pending state; explicit
close, duration expiry and shutdown cancel it. Overlapping lifecycle actions for
an undrained restart fail terminally. The ordinary session router receives the
actual disconnect before any next-generation packet admission. Restart grants
no session authentication or replication authority.

Checkpoint mismatch terminates and discards the remaining run. Optional evidence
contains only local ticks and aggregate action/fragment/disconnect/checkpoint
counts; disabling this evidence does not disable expected-checkpoint validation.
The immutable copied topology, seed and timeline remain available to the test
owner for replay. No payload, endpoint, account or secret is captured.

Simulated links reserve bytes for each fragment and duplicate before propagation.
Loopback ignores impairment. By default a single-link preview accepts one
bounded preset change per tick after planned actions and checkpoints finish.
The host can explicitly enable temporary overrides between planned conditions
as described under NET-008.6 below. The owner must supply a fresh grant for the
active scope and generation. Revision and tick checks precede mutation.
The replay records effective impairments and omits the grant.

### 4. `HoroEngine::NetworkTransportGNS`

- **Role**: Production direct-IP reliable and unreliable message transport implemented with open-source GameNetworkingSockets.
- **Direct Dependencies**: `HoroEngine::NetworkApi`, `HoroEngine::Foundation`, `HoroEngine::Platform`.
- **Encapsulation**: Links GNS, its selected crypto provider, protobuf and platform socket libraries strictly as `PRIVATE`. No third-party headers, values or socket types leak into public includes.
- **Owns**: I/O thread, native GNS/socket state and messages, inbound event queue, and outbound send queue.
- **Baseline Features**: Direct IPv4/IPv6 only. ICE/P2P and Steam/provider-specific integration are disabled unless a product explicitly composes and qualifies them.

## Public Header Encapsulation

To maintain portability, compile speed, and memory safety, public headers under `include/Horo/` enforce complete encapsulation:

1. **No Socket Headers**: Headers such as `<sys/socket.h>`, `<netinet/in.h>`, `<arpa/inet.h>`, `<winsock2.h>`, and `<ws2tcpip.h>` are forbidden in public headers.
2. **No Native Sockets / Handles**: Sockets are encapsulated as opaque integer handles or private members within backend `.cpp` files. Public APIs operate exclusively on `ConnectionHandle` and `ListenerHandle`.
3. **No TLS / Crypto Contexts**: OpenSSL, mbedTLS, or native TLS context pointers (`SSL*`, `SSL_CTX*`) never appear in public interfaces.
4. **No Native Event Loops**: Event loop primitives (libuv `uv_loop_t`, epoll file descriptors, kqueue, IOCP handles) remain private to backend implementations.
5. **No Third-Party Types**: GNS interfaces, handles, messages, connection-info structures, configuration values, callbacks and Steam networking structures are strictly confined to concrete backend sources.

## Host Composition and Transport Ownership

The host composition root selects and instantiates the backend. `NetworkRuntime` never links `NetworkTransportNull` or `NetworkTransportGNS`.

The implemented `TransportBackendComposition` is the bounded, host-owned
registration and selection seam for this decision. The host registers inert
`TransportBackendDescriptor` values and factories only for backends its target
actually links. A status reports installed, host-supported, configured,
selected, and active independently. Exact selection fails with a typed result
when an ID is absent, unsupported, or unconfigured; it never substitutes Null.
Only activation invokes the selected factory. Cancellation closes activation
and asks an active backend to stop; shutdown releases it before the host unloads
factory code. Dynamic extension factories need an external code lease through
the approved application-capability/provider boundary before registration.

The `DISABLED` and `HEADLESS_NULL` target profiles have configure-time
transitive-link checks against production transport libraries. The Null profile
can explicitly create a bounded `DeterministicTransport` lifetime without a
production backend. The GNS profile fails configuration until the separate
GNS implementation target is installed. This composition lifetime is not yet
the future packet-level `INetworkTransport`/`NetworkRuntimeCoordinator` handoff;
adding that handoff must preserve the exact-selection and optional-link rules.

```cpp
auto transport = CreateGnsTransport(config); // or CreateNullTransport(config)
NetworkRuntime runtime({
    .transport = std::move(transport),
});
```

Ownership rules:

- The host transfers unique ownership of `INetworkTransport` into `NetworkRuntime`.
- Shared ownership is forbidden. The runtime is the sole owner after injection.
- The host must not call `PollEvents`, `Send`, `Close`, or `Shutdown` on a transport after transferring it.
- `NetworkRuntime::Shutdown()` shuts down the transport, joins any I/O thread the backend owns, then destroys the `unique_ptr`.

## Capability Interface

```cpp
namespace Horo::Network {

struct ConnectRequest {
    NetworkAddress endpoint;
    std::chrono::milliseconds timeout{5000};
    uint32_t channelCount{2};
    CancellationToken cancellation{};
};

struct ListenRequest {
    NetworkAddress bindAddress;
    uint32_t maxConnections{32};
    uint32_t channelCount{2};
};

class INetworkTransport {
public:
    virtual ~INetworkTransport() = default;

    virtual Result<void> Initialize(const TransportConfig& config) = 0;
    virtual Result<void> Shutdown() = 0;

    virtual Result<ListenerHandle> Listen(const ListenRequest& request) = 0;
    virtual Result<ConnectionHandle> Connect(const ConnectRequest& request) = 0;
    virtual Result<void> Send(ConnectionHandle handle, ChannelId channel, ConstMessageSpan payload, DeliveryPolicy policy) = 0;
    virtual Result<void> Close(ConnectionHandle handle, DisconnectReason reason) = 0;

    virtual void PollEvents(ITransportEventConsumer& consumer) = 0;
};

} // namespace Horo::Network
```

Handles are 64-bit generation-checked identifiers preventing ABA handle reuse issues.

### Connect and Listen Semantics

`Connect()` is asynchronous:

- After request validation, `Connect()` allocates a `ConnectionHandle` and returns it immediately.
- The returned connection is `Created`, or `Resolving` when `endpoint` contains a hostname.
- DNS, socket connect, and transport handshake continue in the backend. They must not block the caller.
- State changes and inbound packets are reported later through `PollEvents()`.
- A successful `Connect()` return is not a connected session and is not an authenticated `NetworkSession`.

`Listen()` likewise returns a `ListenerHandle` immediately after bind-request validation. Accept events arrive through `PollEvents()`.

### Payload Lifetime

- `Send()` copies the caller-provided `ConstMessageSpan` before returning. The transport does not retain that span.
- The caller may destroy or reuse the source buffer as soon as `Send()` returns.
- `MessageView` values delivered to `ITransportEventConsumer` are valid only for the duration of that callback. Consumers that retain payload bytes must copy them.

### Handle Lifetime

| Call | Result |
|---|---|
| `Connect()` / `Listen()` validation failure | No handle is issued; typed `NetworkErrorCode` |
| `Send` / `Close` with never-issued or generation-mismatched handle | `NetworkErrorCode::InvalidHandle` |
| `Send` on a handle whose connection is `Closing`, `Closed`, or `Failed` | `NetworkErrorCode::ConnectionClosed` |
| `Close` on an already `Closed` or `Failed` handle with matching generation | Success (idempotent) |
| `Close` on `InvalidHandle` | `NetworkErrorCode::InvalidHandle` |

A handle remains generation-valid until the transport reclaims the slot. Reuse advances the non-zero 32-bit generation without
wrapping; an exhausted slot is retired. Every operation compares slot and generation against the owner registry, so an old handle
cannot name a replacement. `PeerHandle` is transport correlation only and never authenticates a remote principal. Diagnostics may
project the opaque numeric slot and observed generation, but those values are neither wire identity nor a native handle.

## NetworkAddress

`NetworkAddress` is a first-class endpoint value. It must represent:

- IPv4 literals: `127.0.0.1:7777`
- IPv6 literals: `[::1]:7777`
- Hostnames: `game.example.com:7777`

Literal addresses skip `Resolving`. Hostname endpoints require asynchronous DNS as part of the transport connection lifecycle. Resolution failure transitions the transport connection to `Failed` with `NetworkErrorCode::NameResolutionFailed`.

Public `NetworkAddress` stores IPv4/IPv6 bytes in network byte order or an owned lowercase bounded ASCII DNS hostname plus a
non-zero numeric port. IPv6 is bracketed at the parse boundary. Empty labels, trailing-dot aliases, non-canonical dotted decimal,
URI schemes, IPv6 zones, Unicode/IDNA input, service names and oversized values fail closed before backend work. Numeric and DNS
representations compare by canonical owned data; diagnostic text is bounded and never authoritative. It never exposes `sockaddr`,
`addrinfo`, or other OS types.

## Transport and Session Lifecycles

Transport connection state and session state are distinct machines. Authentication is not a transport state.

```text
TransportConnection
  Created
    -> Resolving          // hostname only
    -> Connecting
    -> Connected
    -> Closing
    -> Closed

  Any non-terminal state -> Failed
```

```text
NetworkSession
  Created                 // allocated when transport reaches Connected
    -> Negotiating        // protocol version, channels, capabilities
    -> Authenticating     // runtime/session token validation
    -> Activating         // transcript-bound mutual activation acknowledgement
    -> Active
    -> Closing
    -> Closed

  Any non-terminal state -> Failed
```

- **Transport `Created`**: Handle allocated; request validated. `Connect()` has already returned.
- **Transport `Resolving`**: Asynchronous DNS for a hostname endpoint.
- **Transport `Connecting`**: Native connect and transport-level handshake. No application token is exchanged here.
- **Transport `Connected` state**: Packets can flow. The owner publishes inbound `Accepted` or outbound `Connected` readiness; `NetworkRuntime` now creates a pre-active `NetworkSession`.
- **Session `Negotiating`**: Schema/protocol version, compression, and MTU agreement.
- **Session `Authenticating`**: `NetworkRuntime` validates host/peer trust and application credentials against the immutable listener policy. Tokens are runtime/session data, not `ConnectRequest` fields on the transport.
- **Session `Activating`**: Both peers validate transcript-bound activation acknowledgements; no gameplay dispatch is permitted yet.
- **Session `Active`**: Gameplay messages, RPCs, and replication are admitted.
- **Closing / Closed / Failed**: Each layer tears down independently. Session close requests transport `Close()`. Transport `Failed` fails the associated session.

Future provider transports replace only the transport machine. They must not absorb session authentication.

## Queue Ownership

Model A is normative:

```text
Transport I/O thread (GNS) or caller thread (Null)
    -> transport-owned inbound event queue
    -> NetworkRuntime calls transport.PollEvents(consumer)

NetworkRuntime NetworkFlush
    -> transport.Send(...)            // copies into transport-owned outbound queue
    -> transport I/O thread sends
```

The transport owns:

- I/O thread, when the backend needs one
- raw/native connection state
- inbound event queue
- outbound send queue

`NetworkRuntime` does not know the queue's mutex, lock-free, or ring-buffer implementation. The architecture requires a bounded thread-safe queue. Spinlock versus mutex is a backend implementation choice, not a public contract.

`NetworkIoService` is the reusable Horo-owned normalization boundary inside one
concrete transport. The transport still owns and schedules its I/O thread; the
service owns the injected private polling source and its prepared completion
FIFO. `PollBackend` gives the source a generation-scoped producer with an exact
per-call budget. A producer retained after that call is stale and cannot publish.
The source may contain native sockets or provider state in its private concrete
type, but normalized completions contain only Horo handles, packet leases and
typed terminal records.

The service binds owner-thread identity at construction. `DrainOwnerThread` is
the only consumer callback boundary, removes one record under synchronization,
then releases the lock before invoking the borrowed callback. Consumers are
never retained. Queue exhaustion rejects publication explicitly; it does not
grow storage, invoke application code on the I/O thread or silently drop a
record. Shutdown closes producer admission before requesting the private source
to wake, serializes against the final poll, discards unobserved records and then
releases the backend. This contract does not create a process-global I/O loop or
move connection lifecycle authority out of the concrete transport.

`NetworkLifecycleRegistry` is the owner-thread boundary immediately after that
normalized drain. It prepares finite listener and connection slots at setup and
accepts only Horo `ListenerHandle` / `ConnectionHandle` values paired with a
non-zero asynchronous operation generation. Connections advance explicitly
through created or resolving, connecting, and authentication-ready states; the
last state is a handoff boundary, not an authenticated gameplay session.

Close requests are idempotent, while terminal publication is exactly once. The
first graceful, failed, cancelled, timed-out, or shutdown result is retained as
immutable typed evidence. A reused slot must carry the exact next non-wrapping
handle generation, and every completion must also match the current operation
generation. Bounded deadline scans, cancellation and shutdown therefore cannot
let a late DNS, connect, close, or native callback revive a replacement. The
registry is owner-thread-only; private transport threads publish through
`NetworkIoService` and never mutate lifecycle state directly.

`TransportBudgetController` is the owner-thread admission boundary before payload
copy or native send-queue mutation. Host composition prepares finite connection
and queued-work storage, then installs a complete immutable versioned policy.
Reliable traffic is rejected explicitly under overload; replaceable state may
coalesce by stable key or be discarded as an explicit result. Per-connection and
global byte, message, rate, and connection limits are enforced together. Repeated
input in one tick cannot amplify saturation work, while distinct saturated ticks
may require lifecycle-owned connection close. Policy replacement is atomic and
revision-fenced, queued completions are generation-fenced, and shutdown closes
admission before discarding bounded outstanding work. The controller owns no
payload, socket, transport thread, or connection lifecycle transition.

`PollEvents()` may be called only on the simulation/main thread during `NetworkPoll`. It drains the transport-owned inbound queue into `ITransportEventConsumer` callbacks. Those callbacks must not block, allocate unboundedly, or re-enter the transport.

## Threading Model and Frame Schedule Phases

To prevent race conditions and frame stalls, network operations are strictly partitioned:

```text
[ Background I/O Worker Thread ]          // GNS only; Null has none
  OS Socket Poll -> Recv Packets -> Framing
         |
         v
  +--------------------------------------+
  | Transport-owned inbound event queue  |
  | (bounded, thread-safe)               |
  +--------------------------------------+
         |
         v  NetworkRuntime::PollEvents during NetworkPoll
[ Simulation / Main Engine Thread ]
  Frame Phase: NetworkPoll
    - transport.PollEvents(consumer)
    - advance TransportConnection states
    - create/advance NetworkSession (negotiate, authenticate, activate)
    - dispatch Active-session messages to ReplicationManager / gameplay
  Frame Phase: Simulation & Gameplay Update
  Frame Phase: NetworkFlush
    - ReplicationManager admits dirty/revision hints and bounded reconciliation
    - capture each selected owner once from the complete committed simulation state
    - publish one immutable candidate only after full identity/field validation
    - serialize outbound snapshots and RPCs
    - transport.Send(...) for Active sessions
  Frame Phase: RenderExtraction
  Frame Phase: Render
         |
         v
  +--------------------------------------+
  | Transport-owned outbound send queue  |
  | (bounded, thread-safe)               |
  +--------------------------------------+
         |
         v
[ Background I/O Worker Thread ]
  Packetize -> OS Socket Send
```

### Dedicated Frame Scheduler Phases

1. `FrameScheduler::Phase::NetworkPoll`:
   - Runs before scene simulation and physics update.
   - Drains transport events and advances session state on the simulation thread.
2. `FrameScheduler::Phase::NetworkFlush`:
   - Runs after scene simulation and before render command extraction.
   - Captures declared canonical state from the complete post-simulation commit and submits derived outbound packets.
   - Has no dependency on render extraction. Flush is ordered before extract so replication latency is not coupled to rendering work.

Allowed adjacent orders are `NetworkPoll -> Simulation -> NetworkFlush -> RenderExtraction -> Render`. `NetworkFlush` after `RenderExtraction` is forbidden as the default because it adds render-extract latency to the network path without a transport requirement.

## Message Schema, Protocol Negotiation and Session Trust

Messages consist of:

- 16-bit Protocol Identifier and 16-bit Schema Version.
- 16-bit Message Type ID.
- 32-bit Sequence / Acknowledgement Numbers.
- Bounded payload bytes with validated length headers.

Replication payloads further carry ADR-099 authority epoch, network object ID/
generation, authoritative tick, schema ID/version and canonical ascending stable
`FieldId` records. Property paths, native offsets and component memory layouts are
never protocol identity.

`NetworkRuntime` performs handshake negotiation after the transport reports
directional readiness: exactly one `Accepted` for an inbound generation or one
`Connected` for an outbound generation. Both mean the backend handshake has
completed and `Send` is available; neither grants authenticated gameplay. Native
acceptance while still connecting reserves only the existing bounded backend
slot. The inbound ready event retains its exact accepting listener generation.
Pending failure, cancellation and timeout remain terminal paths, without a ready
event or any session authority. Until the session is `Active`, it accepts only bounded admission
messages on the reserved control channel. Early gameplay, RPC, replication, voice,
console and extension messages are rejected and never buffered for later dispatch.
A peer closure before this readiness terminalizes the pending attempt as a
transport connection failure, rather than an established-session close. The
application retains the exact accepted outbound handle until canonical session
preparation or terminal failure. It must observe and roll back a failed attempt
before world/travel callbacks even when no peer/session generation was created;
shutdown preserves that first outcome. This pending projection grants no
principal, authentication or gameplay authority.

`HandshakeNegotiator` is the owner-thread, backend-neutral compatibility seam. Its
construction copies a host-owned local policy into fixed-capacity storage. One peer
offer is then validated synchronously against the exact connection and admission
generation, deadline, protocol/version interval, schema fingerprint, mandatory
features, compression policy and immutable transport-capability revision. Acceptance
publishes one immutable `HandshakeSelection`; rejection, timeout, cancellation and
shutdown are terminal and late or replacement-generation calls cannot alter the
result. The seam does not parse native packets, authenticate principals, select a
transport, activate gameplay or retain borrowed offer storage.

`AuthenticationSessionAdapter` is the next owner-thread, backend-neutral seam. The
host supplies its immutable `NetworkTrustPolicySnapshot`, fresh transcript-bound
`AuthenticationChallenge`, absolute deadline and borrowed credential, certificate,
private-key and peer-verification authorities. The adapter validates bounded response
framing and normalized transport/certificate evidence before invoking any authority.
Authentication proof bytes remain a synchronous borrow into the credential authority;
they are never copied into adapter state, accepted output, errors or the redacted
`AuthenticationDiagnostics` projection. Provider failures are translated to closed
safe authentication classes without forwarding provider text.

Every authority completion carries the exact connection and admission generation plus
a non-zero authority generation. The accepted principal and private-key authority's
`SecureChannelHandoff` are committed atomically only when all completion fences match,
the principal is canonical and unexpired, and the handoff names the exact transport
channel generation. Remote admission requires confidentiality, integrity,
authenticated peer evidence and product-anchor trust; LAN requires paired or
product-anchor trust. Only an explicitly configured, proven in-memory loopback may
omit transport protection. Unavailable authorities, weaker trust, malformed evidence,
timeout, cancellation and shutdown all fail closed and cannot publish late results.

### Runtime admission control composition and wire version 1

`NetworkAdmissionController` composes the existing negotiator, admission ledger,
authentication adapter and canonical lifecycle. Applications inject one immutable
policy, existing codec snapshot and retained authority/proof/channel/random
capabilities before transport initialization. `ValidateHandshakeLocalDescriptor`
validates inert compatibility metadata without constructing a peer; the controller
also requires the exact selected transport capability declaration. Local capability
resolution uses that descriptor's exact revision after equality with the selected
transport; peer selection uses the revision carried by its validated immutable
capability descriptor, never a synthetic revision or a local handle. Neither creating
policy nor capturing application configuration invokes providers or opens listeners.

The optional GNS secure factory captures an explicit `NetworkTransportConfig` and
publishes its exact inert selected delivery declaration before initialization.
This describes the configured candidate, not native socket or authentication
readiness. Initialization must match all captured limits; successful native
startup does not invent another descriptor revision. Native provisioning,
listeners, connections and authority inspection remain separate readiness gates.
Raw transport construction preserves its existing lifecycle behavior.

The host fixes `NetworkTransportConfig::maximumChannels` before initialization.
The GNS adapter accepts one through three real native lanes, with one retained as
its default for explicit transport qualification. Gameplay composition requiring
independent control/command (and selected snapshot) delivery configures distinct
lanes and requires the same count in its captured transport declaration. The
adapter configures each native connection with `ConfigureConnectionLanes` before
publishing Accepted/Connected. Failure terminalizes the pending connection without
publishing readiness. `SendMessages` carries the exact native lane, and received
`m_idxLane` is checked against the selected bound before a packet is published.
No envelope field substitutes for native lane identity. Reliable order is per
lane; equal lane priority/weight does not promise cross-lane receive order.

This extends the former channel-zero-only GNS contract. Existing callers retain
one lane by default; callers selecting gameplay must capture the complete exact
configuration and migrate their control/command policies together. Each active
peer/lane has one outbound sequence owner shared by all producers on that lane.
Admission control on channel zero precedes Active and uses its existing closed
negotiation sequence; the active delivery gate begins its separate admitted
application sequence after activation. Native readiness still grants no gameplay
authentication, world identity, or object authority.

GNS secure composition owns an explicit public CA root/app selection and retained
startup issuer. The issuer signs the native-generated public CSR outside native
and Horo locks before any listener/connect operation; it does not supply a native
private key. No credentials, root or issuer are discovered from CLI/project data.
One backend lease implements the existing certificate, peer, channel and key
handoff interfaces. It reads the exact verified native certificate and live
encrypted-key owner under the native lock; no copied session authority exists.
Its bounded public binding digest is correlation only, not authentication, a MAC,
signature, exporter or proof of possession. Native CA/identity and the canonical
credential proof remain authoritative. Terminal state, crypto reset, trust reset
and detach revoke the lease before keys/native state are destroyed. Failed native
drain/retirement retains an explicit cleanup token in the same process owner and
blocks replacement until retry completes.

The maintained exact-pin bridge is compiled in a build-owned native source copy;
shared FetchContent inputs and immutable compiler generations remain pristine.
Only the three bridge-owning native translation units enable exception unwinding
after upstream's disabling options. The effective upstream C++17 compilation
requirement stays unchanged; the private POD interface uses C++11-compatible types
and exposes no native header through installed Horo APIs. The private secure GNS
factory interface deliberately consumes NetworkRuntime's existing authority
contracts; NetworkRuntime never depends on GNS.

The product reserves four distinct mandatory identities in its existing protocol
inventory, in `AdmissionControlKind` order. There are no global reserved message
IDs. Admission uses reliable ordered channel zero and the canonical message
envelope, schema version 1.0, no extension fields and a positive strictly increasing
sequence per endpoint. Raw frame bytes and work counts are charged before parsing.
`InspectMessageEnvelope` and owned decoding share the same validation implementation;
the admission controller borrows proof payload bytes synchronously instead of
creating an ordinary decoded proof vector. Outbound proof/frame scratch is bounded
and securely cleared. The normal active dispatcher continues to decode gameplay.

All payload integers are unsigned, big endian; booleans are exactly zero or one.
Each payload begins with one byte equal to 1. Parsers reject truncation, trailing
bytes, invalid enum values, duplicate/unsorted features and all declared bounds.
The closed payload layouts, in field order, are:

| Kind | Canonical payload after the version byte |
| --- | --- |
| Offer | Handshake contract u32; protocol u16; minimum and maximum version (major/minor u16 each); schema fingerprint u64; supported then required features (u8 count, ascending u16 IDs); compression support booleans and required-compression u8; 32-byte nonce; transport requirements; immutable transport capabilities |
| Challenge | Selected protocol u16, version (u16/u16), fingerprint u64, selected features (u8 count, ascending u16 IDs), compression u8 and selected transport evidence; policy u64, policy revision u64, owner transcript digest 32 bytes, client nonce 32 bytes, server nonce 32 bytes |
| Proof | Policy u64, revision u64, owner transcript digest 32 bytes, client nonce 32 bytes, server nonce 32 bytes, proof length u16, bounded proof bytes |
| Acknowledgement | Response boolean; owner transcript digest 32 bytes; secure-channel binding digest 32 bytes; client nonce 32 bytes; server nonce 32 bytes |

Transport requirements encode delivery booleans in `DeliveryPolicy` order, channel
count u32, message ceiling u64, deadline requirement u8 and deadline ceiling u32.
Capabilities encode contract u32, revision u64, delivery support u8 values in enum
order, channel count u32, message ceiling u64, deadline support u8 and ceiling u32.
Selected transport evidence encodes capability revision u64, admitted-delivery
booleans, channel count u32, message ceiling u64, deadline-enabled boolean and
ceiling u32. These layouts are implemented once in the runtime admission codec.

Connection handles and admission generations are endpoint-local and never appear
on the wire. The challenge owner computes its digest using its own canonical
selection and local fences. The other endpoint validates public selection, policy
and both role-ordered nonces, preserving that opaque owner digest. Its own adapter
validates the canonical certificate-to-peer authority prefix before minting a
private `ProofIssuanceAuthorization` bound to local generation, evidence and deadline.
Only that grant reaches the injected bounded synchronous proof source. The source
must validate context; it cannot select trust or publish authentication. Providers
requiring asynchronous I/O cannot use this synchronous capability.

Each endpoint independently authenticates the proof for its own challenge. A
binding proposal is echoed by the peer, but its acknowledgement alone never grants
Active: the local adapter must already have accepted authentication, then revalidate
current channel/certificate/peer evidence, deadline and credential expiry. Activation
uses the same lifecycle retained by the dispatcher and client application owner.
An optional prepared projection retains that same pending lifecycle solely for
terminal diagnostics; it grants no client role or dispatch authority and cannot
replace a live candidate. Server pending state stays in bounded runtime slots. A required client projection that expires
at either pending or activation publication cancels the candidate locally and
revokes any exact router registration. It is not reported as peer authentication
failure. Server-only observers remain optional; repeated shutdown preserves the
first canonical terminal and does not retire a peer twice.

`Created`, `Negotiating`, `Authenticating` and `Activating` may record a truthful
protocol/authentication rejection. `Closing` preserves its first close reason;
Active and terminal sessions cannot be rewritten as admission failures. Runtime
publication rollback uses canonical cancellation and exact registration revocation.
Untrusted peer denial closes only that generation; transport-wide failures retain
the original typed infrastructure error and terminalize the owned sessions.

The private application `NetworkProductAdmission` capture owns feature/channel
storage, codec and provider lifetimes. Both the real GNS factory and paired native
regressions use `CreateNetworkProductTransport`; only the application factory selects
a backend. The shared clock publishes one monotonic tick before transport polling.
Pending/active expiry and rollback run before ingress, and post-poll reconciliation
precedes world simulation/travel. Shutdown retires controller and dispatcher before
transport detach/destruction, and releases captured providers last. Partial startup,
overlapping transport attachment and repeated shutdown follow the same ownership
boundary. Standalone and absent-admission callers retain explicit fail-closed
semantics; no account, lobby, default credential or implicit trust provider is added.

The narrow public migration adds the controller/proof capability and borrowed
envelope view to their existing owning targets. `NetworkRuntime` publicly depends
on `Security` only for backend-neutral `SecureBytes` and `SecureRandomSource`;
platform entropy/backend implementation stays at application composition. Existing
negotiator construction reuses inert validation; existing adapter callers may still
authenticate directly, while product control admission requires the issuance grant
and activation revalidation. Public-header consumers and actual paired product
regressions cover these declared edges. The private launch takes an optional owned
capture; all existing callers deliberately omit it and remain without a trust
fallback until their composition root injects real capabilities.

`PeerSessionLifecycle` owns the next created-through-closed gameplay-session boundary.
It pins the exact `HandshakeSelection` and `AuthenticationResult`, admits activation
only for the authenticated secure-channel generation/binding digest, and admits
gameplay only while that same connection/session generation is `Active` and within
credential expiry, inactivity and absolute-lifetime deadlines. Activity extends only
the inactivity deadline and never credential authority or the immutable lifetime
ceiling.

Protocol rejection, authentication rejection, transport failure, local cancellation,
each stage/activity timeout, graceful local/remote close and shutdown remain distinct
typed terminal reasons. Graceful close pins its reason before transport drain; a later
transport failure or shutdown completes that close without replacing the first reason.
Every other terminal path publishes once, clears gameplay admission and rejects late
messages/callbacks or replacement generations. Transport close remains externally
owned and cannot rewrite the session snapshot.

`NetworkTickAlignment` is a NetworkRuntime owner-thread projection for one admitted
connection/session generation. The host supplies committed local fixed ticks and
owner-stamped round-trip samples expressed in negotiated fixed-tick units; wall
time never assigns simulation ticks. A sample estimates receive-time server tick
from send tick plus ceiling of half the bounded measured round trip; that
symmetry assumption is quality evidence, not gameplay authority. Its fixed
eight-sample ceiling produces a
median server-tick estimate and immutable quality/drift evidence. Each local
fixed-tick advance maps to at most two projected server ticks (or holds one
server tick), bounding correction to one tick without invoking additional
fixed updates. The mapper does not own an input journal, canonical state,
checkpoint, restore, or rollback path: those remain under ADR-100's declared
prediction/provider contracts. Pause and host suspension freeze projection,
increment a local sample epoch, and discard old samples. Reconnect accepts an
explicit newly admitted handle (same-slot reuse requires its exact next
generation) and a different session generation; a new admitted session on the
same connection is also fenced. Loss ages
quality to stale while projection advances ordinarily; it never silently
expands history or simulation catch-up limits.

The canonical hello exchange includes:

- Product/protocol family identity and minimum/maximum wire versions.
- Gameplay schema-set fingerprint and compatibility epoch.
- Required/optional capability IDs, compression and MTU limits.
- Trust-policy ID/revision, transport protection evidence and fresh nonces.

The server selects the highest mutually supported version above both configured
compatibility/security floors. Required capabilities and schema fingerprints use
an explicit compatibility table; no string comparison, native-layout inference or
silent downgrade is permitted. Both peers bind verification and activation to a
canonical transcript digest.

Mismatched protocol versions, trust failures or invalid credentials fail the
**session** with a typed safe error and then close the transport. Transport
backends must not interpret application credentials.

GNS connection encryption and packet integrity are private transport capabilities;
they do not authenticate a Horo user, authorize a session or replace application
protocol negotiation. `NetworkRuntime` owns credential/token exchange, peer trust,
session admission and replication authority.

NAT traversal is an optional capability boundary. A concrete adapter may own an
ICE/STUN/TURN or provider-native mechanism, while `NetworkRuntime` and the host own
signaling policy, credential acquisition and provider selection. The baseline GNS
composition does not enable traversal, Steam signaling/authentication, Steam
Datagram Relay, WebRTC or console-provider SDKs.

### Exposure and Admission Policy

The host supplies an immutable `NetworkTrustPolicySnapshot` before listener/connect
creation. Effective bind scope must agree with its exposure:

| Exposure | Required channel/peer policy | Application admission |
|---|---|---|
| Loopback development | Proven loopback bind/peer; native encryption when supported; Null may remain in-memory | Explicit local principal or configured credential |
| Local network | Encryption/integrity plus product trust anchor, exact pin or explicit out-of-band pairing | Credential or explicitly configured bounded LAN guest principal |
| Remote | Encryption/integrity plus authenticated server identity | Required short-lived transcript/nonces/server-bound admission proof |

IP/private-subnet identity, successful key exchange and encrypted-but-
unauthenticated transport are not peer authentication. A remote connection cannot
become active without both server trust and application admission. Provider/native
identity is verifier evidence, not gameplay authority.

Successful verification creates an immutable Horo `SessionPrincipal` containing a
fresh random session ID, principal ID, trust level, bounded roles/capabilities,
credential provenance and expiry. Client claims never grant authority directly.
Expiry or revocation closes the M0 session; transparent reauthentication is not
part of this baseline.

Admission has finite byte/message/field, pre-active connection, verifier-work,
attempt, per-source rate, negotiation and activation limits. Cheap canonical
parsing and compatibility checks precede expensive verification. Timeout,
cancellation or shutdown invalidates the admission generation, so late transport
or verifier completion cannot activate a session.

`AdmissionProtection` is the host-owned, owner-thread ledger for NET-002.9. The
host selects its protocol security floor and finite pending, per-source, work,
byte and diagnostic limits before accepting connections. It derives a stable
source bucket from transport evidence, calls
`ComputeAdmissionTranscriptDigest` over the selected
protocol/version/schema/features/transport, both fresh nonces and exact
connection/session generations, then calls `Begin` after handshake
selection and before constructing authentication. The host must use an
unpredictable nonce generator and its credential authority must verify the proof
against that same transcript; the bounded recent-nonce ledger is an additional
replay fence, not a replacement for cryptographic freshness. It charges hostile
bytes and parse failures before parsing, passes the ledger into
`AuthenticationSessionAdapter` to charge attempts and each verifier call, and
charges diagnostic events before emitting them. A rejected charge closes the
specific admission and transport connection; the owner calls `End` on success,
failure, timeout, cancellation or disconnect, and `Shutdown` before releasing
the host policy or authority providers. The ledger uses fixed 64-slot peer,
source and recent-nonce storage with no per-attempt allocation. A full source
ledger rejects new sources until its accounting window expires. This public
contract is additive: existing authentication callers remain valid, while
production session composition must pass the shared ledger to enforce global
limits. It stays in `NetworkRuntime`; transports and gameplay never own it.

## Delivery Semantics and Backpressure

[ADR-070](../../adr/070-capture-and-voice-io-ownership.md) keeps voice packet policy
in NET. Network voice may consume bounded timestamped PCM from Audio and return
validated remote PCM through the playback-source seam, but NET retains framing,
codec/packet negotiation, encryption, peer/session routing, jitter/reorder/loss,
bitrate, QoS, mute/block and moderation. Audio never receives sockets, packet
headers, credentials or remote peer authority.

SDL capture exposes a purpose-scoped read for one host-admitted network voice
generation. It returns interleaved PCM with the capture clock and overrun
evidence. Withdrawing the grant retires the generation and drops its queued
samples. Recording and speech readers cannot consume that generation.

After peer and playback admission, the host can submit decoded PCM to a
nonseekable live stream. Audio charges its ring against the normal streaming
budget and renders it through an ordinary scene-bound voice and mixer bus.
The host supplies PCM in playout order. Audio rejects an entire block when
space runs out, renders silence when the ring runs dry, and retires queued
samples when the host stops the stream, including on mute or disconnect.

Delivery policies:

- **UnreliableUnordered**: Fast state updates (e.g. high-frequency physics/transform telemetry); latest packet overwrites previous.
- **UnreliableSequenced**: Discards out-of-order packets; only newer packets are accepted.
- **ReliableOrdered**: Guaranteed delivery in order (e.g., game events, inventory actions, chat).
- **ReliableUnordered**: Guaranteed delivery without strict ordering constraints.

The session owner admits each decoded message through a generation-fenced,
single-owner message delivery gate immediately before calling an application
handler. Each explicitly configured channel is an independent sequence/replay
scope; unrelated command, snapshot, and control work needs separate negotiated
channels to avoid head-of-line coupling. Sequence keys start at one and never
wrap within a session. Ordered channels require the next key, sequenced and
replaceable snapshot channels discard older keys, and unordered channels keep
a fixed 64-key replay window and reject older arrivals. Absolute owner-clock
expiry is checked before replay state or gameplay mutation; equal to the expiry
tick is expired. Disconnect/shutdown permanently closes the gate, and a new
session generation receives new state. The gate is backend-neutral and uses
the already admitted transport capability snapshot; it never silently changes
delivery policy. The owner supplies metadata derived from the validated
transport event and decoded envelope, not untrusted application payload fields.
Admission consumes a replay key before handler invocation. Typed handler failure
is propagated and an exception escapes to the owner boundary; neither permits
ambiguous replay of a handler that may already have mutated state. The gate
allocates only when configured, not on its admitted-message path; handler work
has its own budget and error contract.
This adds a NetworkApi-owned optional policy seam; existing envelope, transport,
and session callers retain their contracts. A host adding gameplay dispatch
must construct the gate after session admission, derive its inputs from the
validated event/envelope, call `Apply` at the owner safe point, and shut it down
before retiring that session. It does not replace the owner-thread routing and
handler registry work tracked separately by NET-002.7.

`InboundMessageDispatcher` is the NetworkRuntime owner-thread route for NET-002.7.
A host supplies its transport and immutable codec snapshot, registers only an
already-Active `PeerSessionLifecycle` issued by its trust/admission authority,
and transfers a generation-matched delivery gate. `RunNetworkPoll` stages
transport events first; only after `PollEvents` returns does it decode bounded
envelopes and call an exact protocol/message handler through the gate. Handler
ownership is weak, work is rate-bounded and restricted to `NetworkPoll`, and
absent, revoked, expired, malformed or overloaded work never reaches gameplay.
Queue overflow closes the entire route rather than silently dropping an ordered
packet. The minimal headless product still has no credential authority and
deliberately closes native peers; connectivity alone cannot register gameplay.

`RpcGameplayDispatch` is the NET-004.9 owner-thread RPC handler composed behind
an exact admitted `InboundMessageDispatcher` message binding. Its bounded payload
format is little-endian `RpcId:u64, authorityEpoch:u64, objectSlot:u64,
objectGeneration:u32, schemaMajor:u16, schemaMinor:u16, logicalSequence:u64,
recipientPeer:u64, parameterCount:u16`. For role revision 1 the count is
unchanged (0–64). For every later role publication set bit 15 of the count
and append `roleRevision:u64` immediately after it, before the ascending,
distinct `RpcParameterId:u32, byteLength:u32, canonicalBytes` records.
The remaining 15 bits still encode 0–64 parameters. The extended encoding
requires revision 2 or later. A revision is evidence of freshness only.
Receipt and execution both check the server-issued binding.

For NET-004.14, update senders and receivers together before enabling live
transfers. Reserve eight extra bytes in the descriptor and transport budgets.
A legacy receiver rejects the extended count. A legacy invocation remains
valid only at revision 1, so a delayed packet can never inherit a later grant
to the same peer. Keep reliable sequence numbers monotonic across transfers.

Recipient is zero for client-to-authority calls and the exact host-bound
local peer for authority-to-client calls. Framing, descriptor compatibility, canonical typed
decoding, live object/role/session authority and reliable logical replay are
checked before queuing. The transport delivery class comes from admitted context,
and a reliable declaration cannot arrive through an unreliable lane. Each invocation
has a finite host-selected wire and retained-value byte ceiling, including optional
defaults; pending storage is bounded by that ceiling times the command capacity,
plus at most 64 typed-value slots per command. The fixed-step Gameplay drain repeats mutable checks
while retaining world, handler and module leases through the callback. Host composition
must supply an exact module-generation lease with every executable binding. Binding
compaction retires serializers before releasing their original code lease, and
serializer callbacks are pinned and revalidated after return. The registration
call takes its handler pin by value and moves both that pin and the
module lease into ordered local owners before validation. This prevents implicit
derived-to-interface smart-pointer temporaries or parameter teardown from retiring
code before a handler destructor. Existing call expressions remain source-compatible;
consumers of this new RPC API must rebuild for the updated function signature.
The factory-only
construction path uses private admission keys with standard smart-pointer
factories; consumers cannot bypass descriptor/capacity validation. Standard allocation
and callback exceptions become typed terminal failures. A final catch-all is required
at each untrusted module boundary because C++ callbacks can throw non-standard values;
removing it would let hostile module code escape the host's lifecycle contract.
The host retires the
network mapping before destroying its Scene entity; the Gameplay handler resolves
the generation-qualified entity again before staging its transaction. Handler
mutation is an all-or-nothing Gameplay transaction; failed or thrown callbacks
are terminal and never replayed. Binding replacement retains replay high-water
for the active connection and object occurrence. Peer, object or handler
revocation cannot erase replay high-water for the same generation; a new
connection or object generation creates a distinct scope. Unsupported custom caller
permissions fail closed until a host-approved policy is composed. Rate-limit
enforcement is owned by NET-004.10.

### Backpressure and Overload Policies

All transport queues have bounded capacities:

- **DropOldestSnapshot**: When the outbound queue for unreliable state exceeds threshold, older snapshots are discarded in favor of the latest state.
- **RejectSend**: Reliable message requests exceeding queue limits return `NetworkErrorCode::QueueFull`.
- **DisconnectAbusivePeer**: Inbound queues experiencing sustained flood without consumption trigger connection termination.

## Deterministic Cancellation and Shutdown

- **Cancellation**: Connect and resolve requests accept `CancellationToken`. Triggering cancellation halts DNS lookups and connection attempts, closes any native attempt and reports exactly one terminal `NetworkErrorCode::OperationCancelled` event through `PollEvents()`. Generation checks discard late native callbacks.
- **Graceful Teardown**: Session close asks the transport to `Close()`. The transport transmits a disconnect frame and starts a bounded drain timer. Upon expiry or peer ACK, native resources are reclaimed.
- **Process Shutdown Sequence**:
  1. The host calls `NetworkRuntime::Shutdown()`.
  2. Runtime stops admission, invalidates verification generations, removes every session from gameplay dispatch and cancels verifier work.
  3. Runtime calls `INetworkTransport::Shutdown()`: listeners stop accepting, pending connects are cancelled, connections send disconnect notices and perform only the bounded close drain.
  4. The backend stops and joins its I/O thread, drains or explicitly discards native and normalized messages under the shutdown policy, then releases native library state.
  5. Runtime destroys the unique transport. No callback may target it after destruction.
  6. Session pools and dispatcher tables are freed.

## Runtime Network Modes and Authority Exposure

[ADR-102](../../adr/102-runtime-network-modes-and-authority-exposure.md)
separates the immutable modes supported by a product artifact from the one mode
selected for a host generation. Runtime flags and project configuration can select
only a declared mode; they cannot add a missing target/backend or synthesize
server authority.

| Runtime mode | World composition | Network service ownership | Gameplay authority exposure |
|---|---|---|---|
| `Standalone` | One standalone world | Omitted by default; an explicit Null facade remains inert | Normal local Scene/Gameplay ownership without a network session, grant or authority epoch |
| `Client` | One client world | Outbound attempts and Active sessions owned by `NetworkRuntime`; no listener | Autonomous/simulated capabilities only through the current admitted session and object grants |
| `ListenServer` | Separate authority-server and local-client worlds | Server listener/admission plus an explicitly admitted loopback client session | Server authority appears only in the server world; locality never grants the client world authority |
| `DedicatedServer` | One authority-server world | Server listener, admission and sessions; no outbound gameplay client | Server-world authority with no local player, renderer, audio, input or window requirement |

The host validates the whole world/listener/outbound/local-player matrix before
publishing a world. Gameplay receives an immutable `GameplayNetworkRoleView`
scoped by plan, host, scene and optional session/authority generations. Privileged
operations revalidate those generations at the owner safe point. A process-global
`IsServer`, listener presence, local player, loopback address, executable name,
headless state or service-locator result is never authority.

Mode is fixed for one host generation. Travel replaces world/authority generations
without changing mode; reconnect creates a new session generation. Disconnect
unpublishes the client session view and cannot promote a client to standalone.
Shutdown unpublishes views and invalidates grants before worlds, sessions,
listeners or transports are destroyed.

Immersive Editor AI under
[ADR-172](../../adr/172-immersive-agent-ownership-authoring-mode-and-risk.md)
does not alter this authority model. Local XR presence, an agent/MCP session,
voice or physical interaction cannot mint a peer, session, object or server-world
grant. Remote participants cannot impersonate local proposal approval, and
network content remains untrusted context rather than editor-tool authority.

## Project Configuration and Product Capability

[ADR-103](../../adr/103-network-project-configuration-and-build-profile-ownership.md)
specializes the Foundation configuration resolver without creating a Network-local
precedence implementation. The Network module contributes inert `network.*`
descriptors and projects the resolved snapshot into one validated
`EffectiveNetworkConfiguration`. Editor, CLI, MCP, CI and packaged hosts call the
same application use case and receive the same typed diagnostics/provenance.

Portable project policy owns protocol/profile/trust/provider intent; local user
configuration owns preview-only preferences; the product release profile owns
supported ADR-102 modes, exact targets/providers, security floors and qualification
evidence; a host request selects only within that envelope. Renderer backend,
device/quality tier, developer CMake profile and headless state cannot select a
network mode, transport or ADR-101 scheduling profile.

Packaging emits a safe versioned `NetworkProductCapabilityManifest`. It describes
supported modes/providers, public compatibility/security evidence and permitted
override bounds, but grants no authority. Project files and manifests contain no
raw credential/private-key values or private credential bindings. They declare
stable credential requirements; private host/CI input binds an opaque provider
reference, and the consuming operation resolves a short-lived value/operation
handle. Missing mode/provider/credential/trust capability fails explicitly without
fallback.

Every preview, release job and runtime activation pins the effective configuration
revision. Migration is versioned and cannot infer network values from renderer
tiers. Runtime mode/provider/exposure changes require ADR-102 host recomposition;
existing sessions keep their negotiated generations until bounded replacement or
shutdown.

The portable `NetworkProjectSettings` codec accepts a closed, bounded JSON object.
It is owned by `HoroEngine::NetworkProjectPolicy` together with the address,
protocol identity, replication declaration and transport capability contracts
used by the settings. Project readers and migration stages can link this
target directly. `HoroEngine::NetworkApi` re-exports it for existing consumers.
The public include paths and wire formats remain stable.

Version 2 adds a canonical optional default endpoint and a public numeric credential
requirement ID. Version 1 documents omit those two fields; pure migration supplies
an absent endpoint and no credential requirement before complete validation. Unknown
fields, duplicate keys, malformed integers, and future versions fail. The codec
never stores a private credential binding or secret. Default construction creates
a standalone-only policy with finite scheduling limits; projects must explicitly
declare network roles and required transport capability evidence before packaging
or activation. `PreflightNetworkProjectSettings` validates the selected role and
exact transport evidence before an operation publishes state.

`NetworkTargetCapabilities` is the product-target admission boundary. The
packager/release plan supplies an immutable version-one manifest for a specific
build and platform; final package verification supplies a separate inventory of
the roles, runtime, provider artifacts/capabilities and protocol actually present. The host composition root supplies a fresh,
provider-mapped snapshot of registered transports, host support, configuration,
runtime presence and protocol support. The project/release supplies required
roles and an optional exact provider; the invocation selects one role, provider
and protocol version. The pure assessment exposes package, installed,
host-supported, project-required and selected facts separately and rejects the
first missing capability with a typed remediation. A declaration alone cannot
prove that a runtime or provider was packaged. The host must not synthesize
`NetworkTargetHostFacts` from the product manifest or a renderer/device tier.
Native provider names, factories and credentials remain in host-private mappings.
`CaptureNetworkTargetHostFacts` reads sealed `TransportBackendComposition`
registrations through an explicit typed provider-to-backend mapping; it never
calls a factory and preserves absent/unsupported/unconfigured distinctions.
Only an admitted, build-identity/revision-fenced assessment may precede activation; it does not
activate anything itself. Standalone requires no provider or protocol selection.

The manifest codec accepts only bounded, closed version-one JSON with non-zero
build/revision/profile IDs, a typed platform and role set, exact protocol/schema
range, and at most eight provider capability descriptors. It rejects duplicate
keys, unknown fields and future versions. Migrated version-one project settings
still pass through the same package/host assessment after their documented
version-two normalization; migration never manufactures packaged capabilities.
Automation must use this same assessment and final inventory evidence rather
than inferring server support from a build variant or headless mode. Producers
must bump product, host or project revisions on replacement and re-assess before
publication; cancellation and shutdown deny admission.

## Optional Composition and Product Configurations

Horo Engine products declare only the modes and network targets they can realize:

| Configuration | Composed Targets | Behavior |
|---|---|---|
| **Editor / IDE** (`HoroEditor`) | `NetworkApi`, `NetworkRuntime`, `NetworkTransportGNS`, optional Null test backend | Validates an explicit standalone/client/listen/dedicated preview plan; no editor-only authority role. |
| **Network-capable game artifact** | `NetworkApi`, `NetworkRuntime`, selected qualified transport(s) | May support client/listen/dedicated modes according to its cooked product capability declaration. |
| **Standalone artifact** | Network targets omitted by default; optional `NetworkApi`, `NetworkRuntime`, `NetworkTransportNull` test facade | Standalone role only; the optional facade creates no listener, session, replication or authority epoch. |
| **Dedicated-server artifact** | `NetworkApi`, `NetworkRuntime`, `NetworkTransportGNS` | Headless dedicated plan without renderer, audio, input, window or local-player dependencies. |
| **Tooling / Packager** (`horopak`) | *None* | Links zero network targets; compiles cleanly with minimal footprint. |

## Observability and Diagnostics

Networking integrates with Horo's diagnostic and metric infrastructure:

- `NetworkFailureKind` maps each supported terminal path to exactly one declared
  `horo.network` error descriptor. `NetworkFailureLayer` and
  `NetworkFailureDisposition` provide backend-neutral branching for transport,
  protocol, session, replication, and gameplay-dispatch outcomes; adapters never
  branch on fallback message text.
- `NetworkTerminalRecord` owns at most eight strictly ordered typed context fields.
  Protocol-scoped close reasons carry both `ProtocolId` and `CloseReasonId`;
  connection evidence is an opaque slot/generation projection, never a native
  handle or authenticated peer identity.
- Private adapters normalize native diagnostic text through a bounded inspection
  boundary. No source byte, credential, token, payload, native code, or provider
  type is retained in the public record. Disabling instrumentation removes only
  evidence flags and cannot change the canonical terminal kind, disposition, or
  lifecycle result.
- Each owner-thread connection slot accepts exactly one immutable terminal result
  for its current generation. Duplicate completion loses deterministically;
  cancellation, shutdown, and success use the same publication gate. Replacement
  requires the exact next non-wrapping handle generation, so late callbacks cannot
  terminate a new connection.
- Hosts compose one `NetworkLogStream` per admitted connection/session generation
  with a borrowed, host-owned `INetworkLogSink` (normally a
  `NetworkTelemetryLogSink`). The stream consumes
  canonical `NetworkTerminalRecord` failures and owner-published
  `PeerSessionTerminalSnapshot` lifecycle outcomes; its closed categories and fields
  carry host-operation, connection slot/generation, session, optional runtime-scene
  instance, host-issued ephemeral player pseudonym, and owner-clock tick. The
  pseudonym issuer never accepts an account/player identifier. Ordinary payloads,
  private backend text, credentials, addresses, and authenticated principals are
  absent from the log record type and telemetry projection. The adapter submits an
  empty diagnostic context instead of inheriting potentially sensitive ambient
  thread-local context. Network feature code does
  not initialize the process logger or choose a persistence backend.
- Peer-controlled failures have a fixed per-kind, per-window first-occurrence
  allowance (1..8) and one aggregate suppression record at window retirement or
  terminalization. The aggregate retains only a saturating count and latest tick.
  Stream state is fixed-size; disabled instrumentation needs no sink and cannot
  call one even when provided.
  Exact connection/session generations and monotonic ticks fence late callbacks;
  replacement requires the next connection generation after terminal publication.
  Hosts must bound admitted streams with their connection capacity. A saturating
  generation-scoped sink-failure count preserves evidence when an export throws,
  resets on connection replacement, and never changes the network result. This
  additive `NetworkRuntime` public
  header has no migration requirement for existing callers; hosts opt in by
  composing the stream at their connection owner boundary.

- **Counters**: `net.bytes_sent`, `net.bytes_received`, `net.packets_lost`, `net.packets_dropped`.
- **Gauges**: `net.active_connections`, `net.inbound_queue_depth`, `net.outbound_queue_depth`, `net.rtt_ms`.
- `net.rtt_ms` uses the appended `MetricUnit::Milliseconds` descriptor for local records. Existing metric-unit numeric identities are unchanged; hosts
  using typed descriptors need no migration.
- **Tracing**: Transport connection events and session handshakes log to the `LogCategory::Network` category. Payloads are scrubbed of sensitive data by default.

The host may compose `NetworkMetrics` with the selected transport, I/O service,
peer-session lifecycle, and replication-world lifecycle. A metrics owner outlives
those services and shuts them down before closing or destroying the collector.
Only the owning network thread records measurements. I/O producers retain a
separate shared admission flag, not the collector, so a late completion cannot
access a retired metric owner. Closing the collector disables producer-side
capacity-drop accounting immediately. The host calls `Publish` at a network
safe point; `Snapshot` returns the last coherent fixed-size value to editor,
headless, or other readers without touching in-flight network state. Process
composition alone registers telemetry descriptors and passes pre-bound handles
to `NetworkMetricPublisher`; no network component chooses an exporter.

Transport-category outbound counts are admitted send requests; inbound counts
are delivered normalized transport events. The deterministic transport counts
each emitted fragment as a received event and its actual emitted bytes; seeded
loss does not fabricate receive traffic.
Additional closed control/replication/RPC categories are semantic observations,
not partitions of those wire totals. Replication mapping counters count only
successful register/retire operations, not unimplemented wire spawns or updates.
`net.packets_lost` is qualified by `lossAvailable`: a backend without an actual
loss counter does not turn absence of evidence into zero loss. RTT is the mean
of owner-observed finite connection samples in one publication window and is
unavailable when that window contains none. Queue and connection gauges are
owner-safe-point values. Every series name and category is compiled from a
closed vocabulary; peer handles, addresses, protocol IDs, message IDs, payloads,
and native diagnostics never become metric dimensions. Saturation clamps
counters and marks the snapshot; instrumentation failure never affects network
admission, send, terminal state, or replication authority.
The new observer parameters on existing network factories default to null;
existing callers keep their behavior and need no migration. Hosts opting in
must enforce the documented owner and shutdown order.

### Optional network work tracing

Enable `NetworkIoServiceLimits::traceEnabled` at service construction and
use `PollBackendAtTick` with the positive network tick. The default remains
off. Rebuild consumers of the limits and completion consumer interface
together. Existing consumers keep their ordinary callback through the
default `ConsumeTraced` implementation. A zero tick or a cancelled job uses
ordinary delivery. Tracing cannot make a rejected completion admissible.

The producer assigns a process-local correlation at successful FIFO admission
and stores a context beside the completion. Owner dispatch records the
elapsed queue time as its offset and the callback cost as its duration.
The connection generation and tick always refer to the original admission.
Copy the context into jobs to time later session, capture, encode, schedule,
decode, apply, replay and Gameplay work. These additional scopes are explicit
host instrumentation. Independent pipelines can use a session-owned
`NetworkTrace` and start a root with `Begin`.

```cpp
NetworkTraceScope decode{context, NetworkTraceStage::Decode};
auto result = DecodeRecord();
if (result.HasValue())
    QueueApply(result.Value(), decode.Context());
(void)decode.Finish(result.HasValue() ? Telemetry::SpanStatus::Succeeded
                                      : Telemetry::SpanStatus::Failed);
```

Nested work uses Foundation operation IDs and the parent's numeric ID.
Children may finish first. No ambient logging fields, packet bytes, names,
addresses or application objects are recorded. The local connection handle
is for in-process correlation. Keep these records out of diagnostic exports.
The root token propagates cancellation. Unfinished scopes cancel on destruction.
Closing the owner fences later publication. Job contexts hold only weak
trace ownership and cannot keep the service alive.

Drain into caller storage with `DrainTrace` or `NetworkTrace::Drain`.
The fixed FIFO retains up to 256 terminal stages. Producers drop new evidence
on contention or overflow. A drain reports saturating drops since the last
drain and preserves unread rows. Drain once after shutdown for final evidence.
Disabled services allocate no side queue and never sample a profiling clock.

### Full updates after confirmed initial state

Hosts using world binding may opt in to `NetworkStateUpdatePolicy` and supply
an `INetworkStateUpdateHost` in the same composition. Existing world bindings
keep their current behavior without those additions. Opted-in hosts register a
distinct required feature and codec on the exact configured
`UnreliableUnordered` Snapshot channel. The per-connection message and wire
allowances must fit the project profile. The route's sequence and burst
accounting are independent of reliable Control. Excess Snapshot packets are
dropped for that tick without retiring the admitted session.

The authority only sends full Update records after receiving the exact initial
receipt for that session and world. By default updates retain the initial recipient,
descriptor generation and object ownership, and resolve the exact current
object generation and schema before sending. The client prepares its
incremental receiver before initial publication and retains it only if initial
application succeeds. Snapshot decoding only stages state. The structural
commit phase applies it through the selected owner, and world retirement
revokes the receiver before mapping teardown. This route does not grant a
baseline or send state for occurrences absent from the confirmed initial cohort.

### Reliable ownership changes on the full Update route

A host can select a distinct required `ownershipFeature` in
`NetworkStateUpdatePolicy`. Both peers must negotiate it in addition to the
initial and Snapshot features. Rebuild consumers of the policy and batch
structs together. A missing feature keeps the original fixed ownership
contract. Never infer a transfer from an Update with a different revision.

The public transform host reads the committed recipient grant and offers one
advanced revision per committed simulation tick in stable roster order.
`NetworkStateUpdateBatch::ownershipChange` carries a successor **instead of**
field records. The recipient, descriptor generation and ordered live object
occurrences must still match the acknowledged cohort. A changed roster needs
a new initial synchronization to change grants. Existing unchanged grants can
continue to receive full records after unrelated despawns.

A 104-byte big-endian message uses the already protected, reliable ordered
initial Control route. Its header contains two bytes `HO`, version 1 and
kind 0 for proposal or 1 for receipt. The remaining fields in order are
session, authority epoch, initial tick, previous ownership tick (zero for the
first change), new committed tick, recipient, descriptor generation, object
slot, object generation, previous revision and owner, successor revision and
owner. Object generation occupies four bytes and every other numeric field
after the header occupies eight. Zero denotes an absent owner.

The authority pauses non-Control dispatch for this peer while the change is
outstanding. The client validates the exact predecessor and requires a newer
tick than any staged full record. At the structural safe point it builds a
detached Update receiver and checks every codec against the replacement
projection. The old receiver drops queued state during shutdown. No Spawn
adapter runs again. The client echoes the proposal with only its kind changed
after publication. Control retries retain the original deadline. The server
resumes only after the exact echo and subsequent captures still have to match
the live authority grant. A failed preparation or timeout retires that peer.
The next Snapshot must be newer than the barrier, even for an unchanged row.

`CurrentClientOwnership` returns the confirmed client projection of a live
occurrence. `InitialClientOwnership` remains historical. Neither grants
command authority. Keep RPC, prediction and interest attached to the live
authority role at commit time, independently of recipient acknowledgement.
This negotiated extension does not distribute command credentials, migrate
prediction state, switch descriptors or cover a changing prefab roster.

### Per-connection acknowledgement and snapshot history

`ReplicationSnapshotHistory` is an opt-in `HoroNetworkRuntime` owner composed
alongside `ReplicationStateCodec`. It stores only immutable committed capture
pins and the exact projection, role and negotiated descriptor evidence used for
each completely encoded send. Before submission the host reserves correlation
with `RetainSent` and attaches its non-local correlation to outgoing framing; failed or cancelled
submission calls `CancelSent` to release only that reservation. A selective
acknowledgement identifies a complete local
connection/session/Scene/history incarnation, non-wrapping send sequence, object
occurrence and publication revision. Transport handles remain local routing
metadata and are never serialized. The host resolves them from the authenticated
channel while preserving the echoed negotiated session/Scene/incarnation; old
acknowledgements must never be relabelled with current generations.
Acknowledging a later send never implies receipt of an earlier send. Duplicate
acknowledgements cannot extend the fixed send-time lease.

The host budgets a finite prepared entry window and conservative retained-source
byte allowance for each connection, and separately budgets capture pools and
descriptor registries. Maintenance during acknowledgement, send retention and
baseline selection releases expired or revoked pins. Missing, lost, expired or
incompatible evidence selects a full record without recapturing Gameplay.
Overflow releases the complete window and returns a typed capacity error: the
admitted policy requires a new full-state encoding before retention retry,
or permanently closes the history for host-driven disconnect. Lease-clock and
sequence exhaustion close admission rather than wrapping. Memory pressure
releases all history while preserving sequence identity. Hosts must call
`Shutdown` on disconnect or Scene replacement and allocate a fresh, never-reused
history incarnation before composing a replacement owner.

Migration: the new public header is owned solely by `HoroNetworkRuntime`; existing
codec callers keep their behavior. Hosts opting in replace ad hoc acknowledgement
storage with this owner, retain only completely encoded sends, cancel rejected
submissions, and pass selected short-lived baseline copies into the codec. Copies must be released before
maintenance or lifecycle retirement. No Scene/Gameplay mutation, transport I/O,
automatic registration or public dependency direction changes are introduced.

### Replication authoring evidence

The behavior inspector reads a detached project registry projection. For both
native and scripted behaviors the exact owner and version select the schema.
Retired field IDs appear separately from active field values and stay reserved
for compatibility. They have no edit action. A module identifier alone cannot
associate an RPC with an individual behavior.

### Network debugger projection and capture

`NetworkDebugger` is an opt-in `NetworkApi` diagnostics owner. Host composition
stamps each generation with process, diagnostic session, runtime Scene identity
and Scene activation generation. Source replacement requires a strictly newer
process/session/Scene-generation tuple. Producer adapters cache that exact source
when bound, so callbacks from retired owners cannot relabel old data as current.
Peer-session evidence additionally carries the actual admitted session generation;
transport connectivity alone never means gameplay admission.

The collector owns fixed histories of 32 connection, replication, RPC, timing,
interest, divergence and scheduling records each plus 256 metadata-only capture entries. Histories evict the oldest
entry with saturating eviction counts; capture overflow drops the incoming entry
and increments a saturating dropped count. Recording allocates nothing and retains
no payload, endpoint, credential, player name or native diagnostics. Explicit
provider provenance distinguishes deterministic in-memory measurements from native
transport evidence. The collector never discovers or constructs a backend.

#### Authorized link previews

`INetworkPreviewControl` is a separate, optional application capability. A
read-only debugger and the standard capture controls cannot change transport
conditions. The Net pane exposes preset actions only on a host-supplied endpoint.
The console host must separately register `NetworkConsolePreviewDescriptor`
and `BindNetworkConsolePreview` with the audited owner-thread executor. No
default catalog or product launch path opts in.

Use `net.debug_status` to obtain the exact process, session, scene, generation
and revision. The command accepts those five positive Int64 arguments in that
order, followed by `clear`, `congested`, `blackout`, `lag_spike` or `pause_traffic`. For example,
`net.preview_link 7 3 12 4 91 congested` requests congestion for that publication
alone. Only Editor and Development registries with developer permission and
audit admission accept it. Successful submission means queued. The owner
revalidates the grant and the publication before applying the preset.

The **Pause delivery for 3 ticks** button and `pause_traffic` command stall
delivery on the authorized preview link for three network ticks. Existing
queue and impairment limits still apply to sends. At tick T+3 delivery resumes.
The owner requires a running link, no pending schedule or checkpoints,
two journal slots and enough time to resume before the end of the run.
Replay uses the same stall and resume records.

The **Trigger lag spike** button and `lag_spike` command add four latency
ticks for sends during three consecutive network ticks. The owner journals
both transitions together, retaining jitter, loss, reordering, duplication,
bandwidth and seed. The original policy resumes before sends at the fourth
tick. Packets already in flight keep their scheduled times. The request
requires an empty pending schedule, two free journal entries and two
available impairment revisions. A run too short to resume rejects the
request without advancing its tick. A single audited request covers both
transitions. Rebuild consumers of the extended preview action and command.

`HoroNetworkPreviewControlInternal` exists only in testing builds. A host pins
one isolated simulated Preview link, maps its scope to the debugger's process
and session, and constructs the control for that activation. Consume at most one
request before the next network tick with `ApplyPending`. A successful call
already advances the scenario. Otherwise handle the error without advancing a
replacement link. A scenario revision changed by an independent owner edit
retires the control on its next drain. Create a new control for that revision.
A mistimed command can retry on the existing control after a fresh publication.
The owner retains only the last 16 audit outcomes. Revoke before unbinding or replacing
any dependency. No replay seed, transport capacity, endpoint or credentials are
accepted through the commands.

#### Published evidence

For object inspection, call `InspectReplicationObjects` before each debugger
publication with one live world lease and the selected recipient's sorted,
authorized routing evidence. Keep the optional capture and selected baseline
alive through the call only. The projector checks the exact mapping and role
publication. Client bindings must name the selected local peer. Captured states
and acknowledged baselines must pin the same live world record, even when
another world uses identical numeric identities. A page copies up to 32
occurrences and eight field IDs per matching schema. It reports both totals, retaining neither values nor mapping or capture
pins. An absent or different schema version leaves the mapping visible as unknown.
A publication without inspection clears the page. A changed world or recipient
resets paging. The panel searches the displayed page. Row selection follows the
exact epoch, slot and generation and is cleared on recipient or source changes.
Optional navigation is an editor host capability. On activation the pane
queries the source again and checks the publication, recipient, mapping page
and selected occurrence against the rendered evidence. The host must still
re-resolve the object before revealing an entity or authored source.

An independent 64-event RPC log records local submissions, registered peer receipts, gameplay
execution and retirement. Global size, session and thread guards still run before
instrumentation. The registered peer supplies sender identity and direction.
A complete envelope supplies the RPC ID, object occurrence and invocation
sequence. Rejected undecodable envelopes carry no such identity. Receipt ticks
and execution ticks are distinct. Revocation and shutdown preserve the original
receipt tick, since those operations have no simulation timestamp. Duplicate
classification comes exclusively from the reliable replay check. An expired
handler reports a missing target at receipt or execution, preserving the
original dispatch error and terminal counters. The panel
filters the redacted metadata and localized outcomes, including the exact
connection generation. It retains neither parameter values nor error messages.
For outbound evidence the host calls `NetworkMetricTransport::SendRpc` at
NetworkFlush with an authorized encoded envelope and identity copied from the
same invocation. It forwards the envelope once. The result distinguishes local
acceptance, capacity limits and transport failure. A successful submission may
still be lost. Missing diagnostic evidence never changes delivery. Generic
`Send` remains opaque and cannot create an RPC event.

Receipt does not establish a successful send on the remote peer. After the
live route check, evidence includes the descriptor target and, for client
destinations, the registered local recipient. Rejected wire recipient IDs
are excluded. Execution and retirement preserve the validated route even
after a handler disappears. Losing the active world retires all pending
commands once at their original receipt ticks. Both the history and source
navigation reject incoherent lifecycle events. Existing
aggregate terminal counters remain independent of this log. Rebuild consumers
of the snapshot and dispatcher together.

The Connections overview identifies its process, diagnostic session, Scene,
activation and publication. A host may supply an ordered roster through
`AttachSources`. It owns each query/control pair until detachment. Switching
applies on the next frame and clears pinned event details. Filtering a client
never reattributes session totals to a single connection. The negotiated family
and version appear only on confirmed session events, independently of admission.
Only session events report gameplay admission. Only a packet observation
reports a byte count, including a measured zero.

Transport rates use byte differences between two distinct unsaturated metric
publications and their monotonic observation interval. A second rate sums
bytes and elapsed time over the most recent eight consecutive usable intervals.
The view shows the actual window length during warmup. Saturation, counter
rollback, a zero interval or a closed or disabled source clears the window.
Duplicate samples and capture actions cannot refresh metrics. Older revisions
are rejected before processing queued actions. RTT is a window mean and loss
a cumulative observed packet count. At each successful product poll the bound
debugger requests at most one RTT sample for the active admitted local client.
An absent ping or provider failure leaves RTT unavailable. A measured zero is
valid. The original host cannot publish to or detach a replacement source.
Queue and connection gauges distinguish observed zero from absent data. Rebuild consumers of the extended in-memory snapshots together. Existing
single-source hosts keep `Attach`; no protocol or telemetry export format changes.

Hosts may pass a borrowed `NetworkObjectProbe` to `ApplyInterestPolicy` and `Schedule` on the producer
thread for one exact session, recipient and object occurrence. The probe observes
the existing decision after admission. Only the first limiting resource is
reported, and eligibility age saturates at the starvation deadline. No observer
can consume tokens or request a new simulation sample. Rebuild consumers of the
snapshot and scheduler together. Existing callers omit the optional probe.
The Network pane reads only published records. Timing, budget and divergence
remain unavailable without evidence. Timing samples identify the transport
connection, admitted peer session generation and clock epoch together.
Historical selections preserve these identities across reconnection. Older
unattributed records leave all three fields unavailable. Clock continuity across pause or suspend
does not count as a measured mapping. The first new sample in that clock epoch
restores timing evidence. Until then the details show the committed local tick.
A stale mapping still reports its sample age and hides the obsolete server
estimate. A measured age of zero remains a valid observation.

Divergence shows the localized state category, accepted input range, schema,
field, ownership revision and absolute correction in millionths without retaining
input values or exposing state hashes. A search can match the epoch, slot and
generation together. The accepted autonomous grant supplies the recipient
peer for filtering and inspection. Missing attribution stays unavailable.
Conflicting known peer identities for one input stream are rejected against
the retained history and the pinned first mismatch. Rebuild consumers of
`NetworkPredictionDivergence` and debugger snapshots together.

`NetworkDebuggerService` in the dedicated `NetworkDebuggerApplication` target
exposes narrow immutable query and typed capture-command capabilities. Only owner
safe points publish a monotonically revisioned copy; readers cannot observe
in-flight counters. A short mutex protects only published copies and an eight-slot
source/revision-fenced command mailbox. Recording stays on the constructing thread;
pause/resume/clear take effect when that owner next publishes, with no GUI-side
optimistic mutation. Detached, disabled and stale evidence rejects commands.
Freshness is assessed from the process monotonic clock, independently of paused
simulation ticks.

The editor Net pane receives those capabilities through `PanelContext`; it owns
only search/view state and copied evidence. Controls use shared dock primitives;
long text wraps at the semantic body size and the toolbar scrolls horizontally at
narrow widths. A padded toolbar is followed by a separate filter row, a bounded
record table, and selected-record details. Details move below the table in narrow
panes. Selection copies one typed record with its exact source/revision and is
revoked on source replacement, category change, detach or an accepted clear
request. Other readers observe the last clear revision even if the owner has
already repopulated the history before their next frame. The marker is local to
the diagnostic source and resets on replacement. Rebuild snapshot readers and
producers together. A record is an owner observation or aggregate report, not necessarily a
wire packet; the pane does not invent packet timestamps, durations or payloads.
Drop/eviction counters remain visible. Standalone editor Play publishes the actual cloned Scene as disabled
and revokes publication on stop, failure and reload. Real transport events,
committed mapping/capture reports, admitted RPC terminal totals and tick alignment
are optional explicit producers. Missing interest/rollback producers remain
unavailable rather than manufacturing preview values. The native reference product
composes the measured transport and application bridge and revokes old Scene
publication before travel; rebinding a traveled source requires a fresh explicit
producer composition.

This is an additive public contract. Existing producer factory/constructor calls
retain behavior through default-null observer parameters. Opting-in hosts must own
the debugger longer than each borrowed adapter, stop producers before releasing it,
and explicitly bind a fresh source after replacement. New public headers belong to
`NetworkApi` and `NetworkDebuggerApplication` respectively, with independent
consumer coverage; no repository-wide include path or concrete backend dependency
is added to either capability target.

## Testing and Verification Strategy

The networking subsystem requires targeted automated verification:

1. **Unit Tests (`tests/unit/runtime/networking/`)**:
   - `NetworkConfigurationTests`: legal source/precedence matrix, security-floor constraints, cross-surface parity, renderer/build-profile isolation and unavailable capability errors.
   - `NetworkArtifactPlanTests`: mode/provider target inventory, canonical manifest, migration and proof that credentials/private bindings never enter public outputs.
   - `NetworkAddressTests`: IPv4, IPv6, hostname, loopback, port parsing, serialization.
   - `TransportConnectionStateTests`: `Connect()` returns immediately; `Created` / `Resolving` / `Connecting` / `Connected`; invalid transitions; timeout.
   - `SessionStateMachineTests`: `Negotiating` / `Authenticating` / `Activating` / `Active`; only Active reaches gameplay dispatch.
   - `SessionAdmissionTests`: protocol/schema compatibility, transcript binding, exposure/bind policy, principal creation, expiry and revocation.
   - `NetworkHandleTests`: stale handle -> `InvalidHandle`; send-after-close -> `ConnectionClosed`; duplicate `Close` is idempotent.
   - `NetworkFailureTests`: complete canonical kind/layer/disposition mapping,
     bounded typed context, private-detail redaction, instrumentation-disabled
     parity, exactly-once terminal publication, cancel/shutdown ordering, stale
     completion rejection and non-wrapping generation replacement.
   - `SendPayloadLifetimeTests`: caller buffer may be overwritten after `Send()` returns.
   - `ReplicationManagerTests`: ADR-175 safe-point capture and immutable publication; lost/duplicate dirty hints, stale identity, cancellation, shutdown, delta compression and interest queries.
   - `ReplicationSerializerTests`: complete owner/type/codec binding, immutable adapter lifetime pins, canonical scalar encoding,
     explicit quantization equivalence, field bounds, incompatible tags and malformed payload rejection.
2. **Deterministic Transport Tests (`NetworkTransportNullTests`)**:
   - No `Platform` link; no OS sockets; no I/O thread.
   - Simulated latency, jitter, packet loss, duplicate packets, and out-of-order delivery.
   - `PollEvents()` drains the transport-owned in-memory queue on the caller thread.
   - Graceful disconnect and timeout handling.
3. **Integration & Lifecycle Tests**:
   - Complete standalone/client/listen/dedicated plan matrix, including unsupported package modes and incompatible world/listener/outbound/local-player capabilities.
   - World-scoped role exposure rejects authority inferred from flags, headless state, listeners, local players, loopback or same-process pointers.
   - Listen-server worlds remain isolated through admitted loopback, travel and local-client disconnect; client disconnect never promotes to standalone.
   - Travel/reconnect replace scene, authority and session generations; stale grants, role views and late work cannot mutate or republish state.
   - Full client-server connect, session authenticate, transfer, and disconnect sequences.
   - Connected peers sending early gameplay never reach gameplay/replication callbacks.
   - Loopback, LAN and remote valid flows; wrong pins/roots, unauthenticated encryption, invalid/expired/revoked credentials and downgrade/replay attempts.
   - Bounded malformed/truncated/oversized admission input, rate/flood limits and verifier exhaustion.
   - Cancellation during DNS and connect; `Connect()` already returned a handle.
   - Negotiation, verification and activation timeout/cancellation races discard late completions.
   - Unique-ptr injection: runtime shutdown destroys the transport exactly once.
   - Process shutdown with active connections and pending queued messages without hangs or memory leaks.
4. **GNS Adapter Contract Tests (`NetworkTransportGNSTests`)**:
   - Successful direct-IP IPv4/IPv6 listen, connect, reliable/unreliable transfer, close and reconnect.
   - Zero/max message, connection, listener, channel/lane and queue boundaries; unsupported capability combinations fail explicitly.
   - Malformed, truncated, oversized, duplicate, reordered and flood input is rejected without unbounded allocation or runtime mutation.
   - Cancellation racing native success/failure publishes one terminal event and cannot revive a stale handle.
   - Shutdown before initialization, after partial failure and with active native callbacks/messages is bounded, idempotent and callback-free after destruction.
   - Dependency builds and smoke tests cover every claimed platform/toolchain and crypto-provider configuration; sanitizer/fuzz evidence is retained where supported.

## Related Documents

- [ADR-020: Network Target Ownership and Dependency Boundary](../../adr/020-network-target-ownership-and-dependency-boundary.md)
- [ADR-097: Default Real-Time Transport Backend](../../adr/097-default-real-time-transport-backend.md)
- [ADR-098: Protocol, Session and Trust Policy](../../adr/098-protocol-session-and-trust-policy.md)
- [ADR-099: Replication Ownership, Authority and Compatibility](../../adr/099-replication-ownership-authority-and-compatibility.md)
- [ADR-100: Prediction Capability Tiers and Determinism Policy](../../adr/100-prediction-capability-tiers-and-determinism-policy.md)
- [ADR-101: Interest, Priority and Network Budget Model](../../adr/101-interest-priority-and-network-budget-model.md)
- [ADR-102: Runtime Network Modes and Authority Exposure](../../adr/102-runtime-network-modes-and-authority-exposure.md)
- [ADR-103: Network Project Configuration and Build-Profile Ownership](../../adr/103-network-project-configuration-and-build-profile-ownership.md)
- [System Design](../foundation/system-design.md)
- [Desired Project Trees](../desired-project-tree.md)
- [Multiplayer Replication Architecture](./multiplayer-replication-architecture.md)
- [Runtime Lifecycle](./runtime-lifecycle.md)
- [Concurrency And Job System](../foundation/concurrency-and-jobs.md)
- [Network Debugger UI Reference](../../../mock-studio/designs.md#architecture-runtime-network-debugger)
- [Application Security Architecture](../security/application-security.md)

## Multiplayer play topology profiles (NET-008.3)

`HoroEngine::PlayTopologyApplication` owns inert editor preview profiles, not
runtime or release network configuration. A project catalog contains at most
16 profiles. Standalone requires no server, clients, provider, port or simulator;
listen requires one server and at most seven additional clients (its local client
is already part of the host); dedicated requires one server and at most eight
clients. Scene identities are bounded project-relative `.horo` paths. Provider
and simulation identities are references, never backend factories or credentials.

The workspace opens a transient localized authoring modal through a typed
command. Its application store publishes `config/play_topologies.json` under an
exclusive writer lock and atomic durable replacement. Machine port overrides use
an independent revision and `.horo/local/play_topology_overrides.json`; they never
rewrite project defaults. The closed codecs reject unknown or duplicate
fields, oversized documents, invalid counts, traversal and future versions, and
sort identities for deterministic serialization. Reload failure retains the last
committed projections; stale writers cannot overwrite another publication.

Documents without custom presets retain the version-one format. The first
custom preset selects version two and adds a nonempty `presets` array of at
most 16 unique nonzero identities. Each entry contains only `id`,
`latencyTicks`, `jitterTicks`, `lossPerTenThousand`, `duplicatePerTenThousand`,
`reorderPerTenThousand` and `bandwidthBytesPerTick`. A zero bandwidth value
removes shaping. The host retains the seed, revision, connection and storage
limits. `SaveProjectPresets` and `SaveUserPresets` replace one list under the
same document lease and revision as the profile or port override. Clearing
the list returns that document to version one. Older readers reject version
two and must be upgraded before editing custom conditions.

An authored timeline selects version three for its entire document. Each
preset then includes a `timeline` array with zero to 16 steps. Emptying
all timelines writes version two again. Each step contains only `tick`
(a positive, strictly increasing network tick) and `action`. Action IDs
0–7 mean clear, congested, blackout, restore this preset's initial values,
stall delivery, resume delivery, disconnect and restart respectively.
The editor rejects repeated stalls, unmatched resumes, duplicate disconnects
and lifecycle transitions during delivery stalls. Restart advances the
current link generation. A user-local preset replaces its project counterpart
as a whole, including all steps.

The preview owner must separately enable `conditionTimeline` for the
resolved actions. Rebuild consumers of the changed preset and capability
types. The internal adapter refuses to combine a host timeline with an
authored one and checks every tick against the host duration before opening
the link. The preview owner advances the timeline using `Advance`. Reissue
the exact active grant after restart. Authored documents never provide
authority, endpoint handles, random seeds or transport revisions.

After all checkpoints, a preview with no remaining actions can append a
condition. To temporarily change conditions while an authored schedule is
running, the host can explicitly set `allowPreviewOverrides` on its descriptor.
This option defaults off and cannot be set by the project or user preset.
`AdvancePreview` accepts an unoccupied next tick only when a planned condition
will resume before disconnect or restart. The planned action times and values
remain unchanged. The bounded journal moves pending actions by one entry and
increments colliding impairment revisions until the first gap. Capacity or
revision exhaustion rejects the edit before moving anything. The grant,
checkpoint, connection and tick rules remain in force.

Rebuild preview consumers of the extended descriptor. Its spans borrow the
scenario's fixed storage. An executed prefix stays stable. To archive a prior
version of an editable schedule, copy its pending actions before advancing it.
Replaying the final descriptor needs no live commands.

For a listed preset ID the local entry takes precedence over a portable
entry. Without either entry the ID stays a host reference. Custom entries
also require the owner's `customConditions` capability. The internal testing
bridge in `HoroNetworkPreviewControlInternal` depends on
`HoroPlayTopologyApplication` for preflight revalidation. The topology
application has no dependency on the simulation provider.
`CreateCustomPreviewLink` checks the pinned values and current plan,
matches the preview generation to the grant's host, and creates a single
simulated link. The initial conditions consume one transport revision.
Subsequent timeline changes must advance from that revision. The topology
modal edits the reference ID and opens separate project and local
condition forms for a saved reference. Each save or removal targets that
ID only. A stale project snapshot also blocks a machine-local preset write.

Launch callers must supply current owner-issued preview capability evidence to
`PreflightPlayTopology` before constructing any participant. It checks the entire
catalog and override document, all required roles, exact map/provider/preset, and
active preview lifecycle. The resulting value plan carries project/user revisions
and the owner generation; `ValidatePlayTopologyPlan` rechecks these and the complete
participant intent at the launch safe point. No backend discovery, release override,
process creation or hidden fallback occurs. Multiprocess orchestration (NET-008.4)
and simulator preset providers (NET-008.6) consume this contract separately.

The modal/store run on the editor owner thread. The host retains its durable
filesystem and shared GUI context until modal shutdown; the modal owns the store
and draft and copies committed projections. Cancellation discards only the draft.
Existing single-session Play behavior remains its own lifecycle authority.

#### Multiplayer preview process ownership

`PlayPreviewWorkspace::Acquire` validates the complete plan before claiming
a unique generation and run under a private machine scratch root outside
the project. The listener marker serializes cooperating previews using the
same root and port. The operating system still arbitrates listener binding.
Only the host can attest read-only access to project inputs and correct use
of each child's settings, cache, save, working and diagnostic destinations.
Closing a panel has no effect on a run.

The application host retains a `PlayPreviewSession`, an `IPlayPreviewHost`
and a concurrent `IExternalProcessRunner`. Start checks every argument list
and revalidates the plan before dispatching the listening participant.
Arguments remain individual UTF-8 strings. The process receives a replacement
environment with its private writable roots. Diagnostics carry run identity,
ordinal, role and stream counts. Neither command lines nor raw child output
enter presentation. The host pumps the owner independently of panel lifetime,
including while admission is pending. Only independent readiness evidence
from the exact listener run permits client launch. Every participant must
be admitted before the group becomes running. Recheck the plan and startup
deadline before each dispatch and after the last readiness callback. A host
refresh during admission must cancel the old run before publishing readiness.

Any exit requests group cancellation. Owner stop, startup timeout, refusal,
changed preflight evidence and destruction drain all dispatched process trees
before releasing the listener. Empty temporary directories are pruned. Written
content, diagnostics and the used run identity remain. A terminal process result
or an explicit ProcessLaunchFailed confirms retirement. If the runner throws
or reports an I/O failure
without confirming termination, the listener marker stays quarantined.
Recovery requires all owners stopped and independent confirmation of descendant
exit as documented in `PlayPreviewWorkspace.h`.

The headless native fixture exercises three real processes under the platform
runner with a test-only readiness channel. The default executable lacks
a multiplayer admission provider and a matching readiness channel. It
remains unavailable to this coordinator. The topology editor does not launch
a gameplay process or infer readiness from stdout.


### Admission provider containment and synchronous event observation

The runtime admission provider boundary catches both standard and non-standard
foreign exceptions. Its private synchronous invocation helper is genuinely
`noexcept`: it returns an empty optional after a throw, including a result
construction failure. The boundary adds no allocation; a provider and its typed
result may allocate. The owning authentication/controller method constructs the
original sanitized typed failure or cancellation **after** the boundary returns.
Marking that allocating owner method `noexcept` would incorrectly turn a typed
failure construction problem into process termination and is not the contract.
Retirement instead records an allocation-free private cleanup outcome while
preserving the first canonical terminal reason and once-only close attempt.

`IInboundSessionHost::OnTransportEvent` now borrows `const NetworkTransportEvent&`
only for the synchronous call. The dispatcher owns the event through return;
observers copy anything they retain. The actual client observer retains only its
existing canonical generation-qualified lifecycle, never the borrowed packet.
This replaces the former by-value callback to avoid unnecessary large event
moves/copies; the dispatcher, application observer and external consumers must
rebuild for this deliberate signature migration.

Factory-only `NetworkAdmissionController` and inert `ReplicationMetadataCapture`
construction use standard shared ownership with a private nonaggregate admission
key. The key's constructor is inaccessible to callers, including braced
`X{{}}` expressions. Public consumers compile negative construction probes;
only the existing validated factory creates the key. This is a construction
migration, not a second registration or admission authority.

### Frozen schema evidence (NET-009.5)

A network release host can build a `NetworkWireSchema` from one protocol family,
its message codecs, required features, cook-admitted replication metadata, RPC
descriptors and exactly the serializer declarations referenced by those snapshots.
The canonical SHA-256 excludes contribution order and release identity. Each
product sets the project, package and session schema fingerprint to its first
eight bytes in network order. The existing handshake still negotiates protocol
versions, transport and features. A matching 64-bit token alone cannot qualify
the artifact pair for publication.

After producing final artifact records and the other extensions, call
`NetworkSchemaReleaseMetadata` for the selected client, listen or dedicated role.
Supply independently frozen build, installed provider and cook evidence. Append
the returned `horo.network.schema` version 1 extension before freezing the final
release manifest. The candidate digest covers the canonical manifest with only
this extension omitted, avoiding self-reference. One nonempty asset archive is
required. Do not append additional extensions after collecting this evidence.

Before promotion, authenticate the final manifests and verify the corresponding
artifact trees. Call `CompareNetworkSchemaReleases` with the original immutable
declarations and exact target expectations. Admit only a successful result with
`NetworkSchemaMismatch::None`. This rechecks both providers against the opposite
transport requirements and compares the full wire digests through their component
identities. Each declared RPC needs an exact delivery mode common to the
packaged and installed providers on both peers. Unreliable RPCs accept either
sequenced or unordered delivery only when the same mode is available end to
end. Diagnostics carry stable schema/field or RPC/parameter IDs. When active
members agree, the first differing retired identity identifies the incompatible
field or RPC parameter. No rebuild,
backend activation or execution of gameplay adapters is needed. The adapter is
opt-in. Existing standalone release profiles do not acquire a network dependency.

For a release job requiring paired compatibility, install one
`NetworkReleaseCompatibilityProbe` in the release verifier's `Compatibility`
slot. Supply both frozen inputs, the peer manifest and its independently
verified candidate. Either product can be checked first. Keep both roots
quiescent. The verifier checks the current tree around the smoke call and
the probe rechecks the peer tree against the retained receipt. A stale peer
fails with `NetworkTargetManifestInvalid` and incompatible declarations fail
with `HandshakeIncompatible`. Use the pure comparison for component details.
The existing release host owns signing requirements, progress, cancellation
and publication. This check starts no processes and opens no network links.

### Offline release-pair operation (NET-009.11)

After the release host independently verifies both staged products, pass their
immutable declarations, manifests and receipts to `CheckNetworkReleasePair`.
Either input order produces the same client and server identities. The caller
must keep both inputs and directories unchanged through the operation.

The optional synchronous observer receives role resolution, schema
comparison and tree verification phases. Before each tree read it receives
`CheckingTree` with the client side first, then the server. Cancelling from
that callback skips the read. Cancellation during a read takes effect as
soon as that tree check returns. A rejected tree sets `failedTree` to its
side. Cancellation clears the side. Invalid or cancelled results carry
no receipt identities. Incompatible pairs report the stable declaration and
member IDs with both verified manifest digests. Only `Compatible` passes the
network check. The release host still owns signing policy, launch smoke tests,
the executable-mode check for dedicated servers and final promotion.

The operation reads no command line, emits no paths and starts no processes.
It is an application API for hosts with existing release receipts. No new
GUI, CLI or MCP command is registered. Network CI also selects qualification
for preview and console bindings, process smoke scripts and test support.
An incomplete rename or comparison keeps qualification enabled.

### Optional transport adapter package (NET-009.7)

A product can inject `NetworkTransportPackageHost` as the sole BackendCapability
owner in a dedicated module composition. Installation stores an inert archive.
At startup or a quiescent boundary the existing package lifecycle verifies
trust, engine and SDK compatibility, module selection, contribution-root
membership and capability admission. The host then matches an independently
approved package ID and version, archive SHA-256, descriptor, native artifact,
module ID and version, target OS, architecture and SDK ABI. This adapter accepts
desktop Linux, Windows and macOS package identities with x64 or arm64 architecture.

The verified module declares the backend role, one required capability
`network.transport` and one contribution of that type. Its ID is the host's
stable backend ID. The module has no other roles or service dependencies.
Legacy modules without the capability fail admission. The product binds its
own adapter factory and numeric transport provider ID. Package bytes never
select a factory, modify project settings or supply vendor options. This
contract supports host-linked adapters and does not load a vendor library
from an archive.

Construct and operate the adapter on the package owner thread. Cross-thread
activation, startup and fact queries return InvalidLifecycle. Off-thread status
queries return an empty snapshot without reading registration state.

Enabling publishes only a registration. Read `Facts()` for the current host
revision and pass that exact revision with the selected target to `Start`.
Both the packaged inventory and the project requirements must admit the
provider. The factory runs under an activation-scoped use lease. A live role,
build, protocol version or configuration change requires withdrawal and a new
activation. Disable through an empty quiescent selection and drain retirements
before replacing the registration. Revocation prevents new work, cancels and
shuts down the instance, and retains the module through in-flight callbacks.
A factory returning after cancellation cannot publish its late instance.
The package removal owner still decides whether physical removal is admitted.

### Dedicated server inventory (NET-009.6)

For the desktop single-archive layout, pass the accepted release plan, a
dedicated-only product and the exact approved outputs to
`AssembleNetworkServerManifest`. Specify the launcher and selected runtime
libraries under `bin/`, the server cook as `assets.horo`, any notices under
`notices/` and the optional checksum inventory at `checksums.txt`. A file
cannot double as a directory, including across ASCII case variants such as
`bin/game` and `bin/Game/transport.so`. Keep symbols in their separate product. The only implicit runtime feature is
`network`. The host must authorize every additional feature and binary from
the target graph. A directory listing cannot establish the role of a library.

The output includes the portable product declaration, launcher metadata and
schema evidence. Scene and Gameplay owners supply distinct, independently
validated public extension objects for this cook. The assembler checks their
presence, identities and exact bytes. Their internal semantics belong to
their respective owners. Provider records serialize by ascending ID. Legacy
version-one declarations in registration order remain readable. Preserve
already signed bytes and regenerate metadata only for new candidates.

Use the final records after signing has finished changing the packaged
files. The signing selection must match the frozen plan. Only the release
verifier can authenticate a signature. After `VerifyReleaseCandidate`, pass
its receipt and the same approved inputs to `VerifyNetworkServerArtifact`
before promotion. It rechecks exact tree membership and content, including
the verified envelope when present. Linux and macOS staging hosts also check
that a Linux or macOS entry point is a regular file with at least one execute
bit. Windows staging requires a separate target-mode check for POSIX packages.
This offline check requires no display,
project source or running server. It cannot establish process readiness,
headless launch support or runtime dependency closure on the target OS.
