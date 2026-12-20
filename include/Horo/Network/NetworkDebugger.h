#pragma once
/** @file NetworkDebugger.h
 * @brief Bounded immutable network diagnostic publication, with exact host lifetime fences.
 */
#include "Horo/Foundation/Sha256.h"
#include "Horo/Network/NetworkMetrics.h"
#include "Horo/Network/NetworkTransport.h"
#include "Horo/Network/ProtocolIdentity.h"
#include "Horo/Network/ReplicationRoles.h"
#include "Horo/Network/RpcDescriptor.h"

#include <array>
#include <mutex>
#include <optional>
#include <thread>

namespace Horo::Network {
    /** @brief Host-issued identities; sceneGeneration distinguishes repeated activation of the same scene. */
    struct NetworkDiagnosticSource final {
        std::uint64_t process{};
        std::uint64_t session{};
        std::uint64_t scene{};
        std::uint64_t sceneGeneration{};
        /** @brief Checks that every host lifetime dimension is present. @return True for a fully stamped source. */
        [[nodiscard]] bool Valid() const noexcept;
        bool operator==(const NetworkDiagnosticSource &) const = default;
    };
    /** @brief Closed evidence categories; payloads, addresses and credentials are never retained. */
    enum class NetworkCaptureKind : std::uint8_t {
        Connection,
        Replication,
        Rpc,
        Prediction,
        Interest,
        Count
    };

    /** @brief One sanitized transport event, not an admission or gameplay authority grant. */
    struct NetworkConnectionRecord final {
        ConnectionHandle connection{};
        NetworkTransportEventKind event{NetworkTransportEventKind::Failed};
        std::uint64_t bytes{};
        std::uint64_t peerSessionGeneration{}; /**< Zero for transport-only evidence. */
        bool gameplayAdmitted{};               /**< True only after the real session owner publishes Active. */
        ProtocolId protocol{};                 /**< Agreed family only when the session owner confirms negotiation. */
        ProtocolVersion version{};
    };

    /** @brief Actual committed mapping or state-copy totals; never inferred wire replication. */
    struct NetworkReplicationRecord final {
        std::uint64_t registered{}, retired{}, considered{}, published{}, failed{}, deferred{};
    };

    /** @brief Exactly-once execution accounting from an admitted RPC dispatcher. */
    struct NetworkRpcRecord final {
        std::uint64_t accepted{}, succeeded{}, failed{}, cancelled{};
    };

    /** @brief Closed RPC evidence classes. Never propagate application or peer error strings. */
    enum class NetworkRpcOutcome : std::uint8_t {
        Rejected,
        Queued,
        Duplicate,
        Rate,
        Permission,
        Target,
        Capacity,
        Invalid,
        Executed,
        Cancelled,
        HandlerFailed,
        Submitted, /**< Accepted locally by the transport. No remote delivery is implied. */
        TransportFailed,
        Count
    };

    /** @brief Retired carries the original receipt tick when the cancellation path has no simulation clock. */
    enum class NetworkRpcPhase : std::uint8_t {
        Receive,
        Execute,
        Retired,
        Send,
        Count
    };

    /** @brief Metadata only. Identity fields stay invalid for rejection before complete envelope validation. */
    struct NetworkRpcEvent final {
        ConnectionHandle connection;
        std::uint64_t peerSessionGeneration{};
        std::uint64_t tick{};
        NetworkPeerId sender;
        RpcDirection direction{RpcDirection::Count};
        DeliveryPolicy delivery{DeliveryPolicy::Count};
        RpcId id{};
        NetworkObjectId object{};
        std::uint64_t invocation{};
        NetworkRpcPhase phase{};
        NetworkRpcOutcome outcome{};
        RpcTarget target{RpcTarget::Count}; /**< Descriptor route after live validation. Count denotes missing evidence. */
        NetworkPeerId recipient{}; /**< Host-confirmed peer for a validated client destination. Never copied from rejected input. */

        /** @brief Check the event identity, route and lifecycle together. @return True for coherent metadata only. */
        [[nodiscard]] bool IsValid() const noexcept;
        bool operator==(const NetworkRpcEvent &) const = default;
    };

    /** @brief Measured timing projection; does not claim rollback or replay is implemented. */
    struct NetworkPredictionRecord final {
        std::uint64_t localTick{}, serverTick{}, sampleAgeTicks{};
        bool hasMapping{}, stale{};            /**< Mapping evidence requires a retained sample from the current clock epoch. */
        ConnectionHandle connection{};         /**< Timing source, absent only when both generation fields are zero. */
        std::uint64_t peerSessionGeneration{}; /**< Admitted session on that transport generation. */
        std::uint64_t clockEpoch{};            /**< Sample epoch, renewed on pause, suspension and session replacement. */
    };

    /** @brief Closed semantic state owners. No user labels or component data enter the debugger. */
    enum class NetworkPredictionCategory : std::uint8_t {
        Unavailable,
        Gameplay,
        Scene,
        Physics,
        Character,
        Animation,
        Clock,
        RandomStream,
        Count
    };

    /** @brief Two owner-computed canonical hashes for the same field at one committed fixed tick. */
    struct NetworkPredictionComparison final {
        std::uint64_t tick{};
        FieldId field;
        NetworkPredictionCategory category{};
        Sha256Digest predicted;
        Sha256Digest authoritative;
        std::uint64_t correctionMicrounits{}; /**< Absolute error in millionths of the field's declared unit, never a tolerance. */

        bool operator==(const NetworkPredictionComparison &) const noexcept = default;
    };

    /** @brief Redacted mismatch evidence. No input frame, credential, checkpoint or restore handle is retained. */
    struct NetworkPredictionDivergence final {
        NetworkPredictionComparison comparison;
        NetworkSessionGeneration session;
        NetworkObjectId object;
        ReplicationRoleRevision ownership;
        ReplicationSchemaId schema;
        ReplicationSchemaVersion schemaVersion;
        std::uint64_t inputStream{};
        std::uint64_t firstSequence{}, lastSequence{}; /**< Inclusive newly retired range, at most one input window. */
        std::uint64_t latestMissingTick{};             /**< Most recent neutral server decision, zero if none. */
        NetworkPeerId recipient{};                     /**< Autonomous client from the accepted grant, invalid when unavailable. */

        bool operator==(const NetworkPredictionDivergence &) const noexcept = default;
    };

    /** @brief Read-only outcome for a selected object. Aggregate records have no per-object outcome. */
    enum class NetworkInterestOutcome : std::uint8_t {
        Aggregate,
        Denied,
        Outside,
        Owner,
        Explicit,
        Always,
        Group,
        Spatial,
        Count
    };

    /** @brief Owner-provided interest accounting; unavailable until an actual scheduler publishes evidence. */
    struct NetworkInterestRecord final {
        std::uint64_t considered{}, relevant{}, deferred{};
        NetworkSessionGeneration session{};
        NetworkPeerId recipient{};
        NetworkObjectId object{};
        std::uint64_t tick{};
        NetworkInterestOutcome outcome{};
    };

    /** @brief First exhausted reservation in scheduler admission order. */
    enum class NetworkBudgetOutcome : std::uint8_t {
        Unavailable,
        Selected,
        Oversized,
        Reserved,
        Messages,
        Bytes,
        Fields,
        Work,
        Tokens,
        Count
    };

    /** @brief Sanitized per-object decision. Bytes are an encoding reservation, not transport throughput. */
    struct NetworkScheduleRecord final {
        NetworkSessionGeneration session;
        NetworkPeerId recipient;
        NetworkObjectId object;
        std::uint64_t tick{};
        std::uint64_t bytes{};
        std::uint32_t age{};
        std::uint8_t priority{};
        std::uint8_t relevance{};
        NetworkBudgetOutcome reason{};
    };

    /** @brief Fixed metadata-only capture entry; no peer-controlled text or payload bytes. */
    struct NetworkCaptureRecord final {
        std::uint64_t sequence{};
        NetworkCaptureKind kind{NetworkCaptureKind::Connection};
        ConnectionHandle connection{};
        std::uint64_t amount{};
    };

    /** @brief Finite oldest-first history. Dropped counts evictions for live evidence or rejected entries for capture. */
    template <typename T, std::size_t Capacity> struct NetworkDiagnosticHistory final {
        std::array<T, Capacity> records{};
        std::size_t size{};
        std::uint64_t dropped{};
    };
    /** @brief Explicit host-selected provider evidence; in-memory measurements never qualify native sockets. */
    enum class NetworkDiagnosticProvider : std::uint8_t {
        Unavailable,
        Deterministic,
        Native,
        Other
    };

    /** @brief Wire-total deltas between distinct publisher revisions. Zero duration means unavailable. */
    struct NetworkTrafficWindow final {
        std::uint64_t elapsedNanoseconds{};
        std::uint64_t sentBytes{};
        std::uint64_t receivedBytes{};
    };

    /** @brief Optional recipient cadence, separate from authority state. */
    enum class NetworkObjectCadence : std::uint8_t {
        Unknown,
        Irrelevant,
        Active,
        Reduced,
        Dormant,
        Count
    };

    /** @brief Metadata for a mapped occurrence. No values, serializer pins, template intents or entity pointers. */
    struct NetworkObjectRecord final {
        NetworkObjectId object;
        ReplicationSchemaId schema;
        ReplicationSchemaVersion version;
        std::uint32_t entityIndex{}, entityGeneration{};
        std::uint64_t authoredObject{};
        ReplicationExecutionRole role{ReplicationExecutionRole::Count};
        NetworkPeerId owner{};
        std::uint64_t groups{};
        NetworkObjectCadence cadence{};
        std::uint64_t lastUpdate{}, baselineRevision{};
        bool descriptorKnown{};
        std::array<FieldId, 8> fields{};
        std::size_t fieldCount{}; /**< Total declared fields. Only the leading identifiers fit in fields. */
    };

    /** @brief A bounded, occurrence-sorted page of one recipient's relevant set at one mapping revision. */
    struct NetworkObjectPage final {
        NetworkSessionGeneration session;
        NetworkPeerId recipient;
        std::uint64_t mappingRevision{};
        std::size_t first{}, total{}, size{};
        std::array<NetworkObjectRecord, 32> records{};
    };

    /** @brief Complete safe-point copy. Retaining this value never retains a runtime owner or mutable state. */
    struct NetworkDebuggerSnapshot final {
        NetworkDiagnosticSource source{};
        NetworkDiagnosticProvider provider{NetworkDiagnosticProvider::Unavailable};
        std::uint64_t revision{}, publishedNanoseconds{};
        NetworkMetricSnapshot metrics{};
        NetworkDiagnosticHistory<NetworkConnectionRecord, 32> connections;
        NetworkDiagnosticHistory<NetworkReplicationRecord, 32> replication;
        NetworkDiagnosticHistory<NetworkRpcRecord, 32> rpc;
        NetworkDiagnosticHistory<NetworkRpcEvent, 64> rpcEvents;
        NetworkDiagnosticHistory<NetworkPredictionRecord, 32> prediction;
        NetworkDiagnosticHistory<NetworkInterestRecord, 32> interest;
        NetworkDiagnosticHistory<NetworkCaptureRecord, 256> capture;
        bool attached{}, enabled{}, capturePaused{};
        NetworkDiagnosticHistory<NetworkPredictionDivergence, 32> divergence;
        NetworkDiagnosticHistory<NetworkScheduleRecord, 32> scheduling;
        std::uint64_t metricNanoseconds{}; /**< First observation of the current metric revision, independent of capture commands. */
        NetworkTrafficWindow traffic;
        NetworkObjectPage objects;
        /** @brief First accepted mismatch since Begin or Clear, independent of recent-history eviction and capture pause.
         * Observation order defines the first mismatch because ticks from different streams need not be comparable.
         * This redacted copy does not participate in duplicate suppression or retain an input receipt.
         */
        std::optional<NetworkPredictionDivergence> firstDivergence;
        std::uint64_t lastClearRevision{};  /**< Publication that last cleared histories for this source, or zero before any clear. */
        NetworkTrafficWindow recentTraffic; /**< Sum of up to eight consecutive valid session transport intervals. */
        std::size_t recentIntervals{};      /**< Number of intervals in recentTraffic. Zero means unavailable. */
    };
    /** @brief Typed command stamped with the immutable projection the user acted on. */
    enum class NetworkCaptureAction : std::uint8_t {
        Pause,
        Resume,
        Clear
    };

    /** @brief Single-owner producer and bounded cross-thread publication/command mailbox.
     * All recording and lifecycle methods run on the constructing thread. Readers copy only the
     * published value under a short mutex; commands enter an eight-slot mailbox under that mutex.
     * Shutdown detaches before dependencies die. Producer adapters cache their source at binding,
     * so old callbacks cannot stamp themselves as a replacement session. No recording allocates.
     * Source arguments are borrowed only for the call; activation state and queued commands own copies.
     */
    class NetworkDebugger final {
    public:
        NetworkDebugger();
        NetworkDebugger(const NetworkDebugger &) = delete;
        NetworkDebugger &operator=(const NetworkDebugger &) = delete;
        /** @brief Begins a fresh host lifetime, clearing retained data. @param source Valid host identity with a strictly newer
         * process/session/scene-generation tuple.
         * @param enabled Host instrumentation election. @param provider Actual host-selected provider kind. @return False on wrong thread
         * or invalid/reused identity. */
        [[nodiscard]] bool Begin(const NetworkDiagnosticSource &source, bool enabled,
                                 NetworkDiagnosticProvider provider = NetworkDiagnosticProvider::Other);
        /** @brief Returns the bound source on the owner thread. @return Exact source or absent on another thread. */
        [[nodiscard]] NetworkDiagnosticSource Source() const noexcept;
        /** @brief Check the collection gate before requesting optional provider measurements.
         * @param source Lifetime captured when the producer was attached.
         * @return True only for that enabled, attached source on its owner thread.
         */
        [[nodiscard]] bool Admits(const NetworkDiagnosticSource &source) const noexcept;
        /** @brief Records a sanitized actual transport event. @param source Cached producer identity.
         * @param record Actual event evidence. @return Whether admitted by the generation/collection gate. */
        [[nodiscard]] bool Observe(const NetworkDiagnosticSource &source, const NetworkConnectionRecord &record) noexcept;
        /** @brief Records actual committed replication accounting. @param source Cached producer identity.
         * @param record Owner report. @return Whether admitted. */
        [[nodiscard]] bool Observe(const NetworkDiagnosticSource &source, const NetworkReplicationRecord &record) noexcept;
        /** @brief Records actual RPC accounting. @param source Cached producer identity.
         * @param record Owner report. @return Whether admitted. */
        [[nodiscard]] bool Observe(const NetworkDiagnosticSource &source, const NetworkRpcRecord &record) noexcept;
        /** @brief Records one redacted RPC event. @param source Cached producer identity.
         * @param event Fixed identity and outcome. @return Whether admitted. */
        [[nodiscard]] bool Observe(const NetworkDiagnosticSource &source, const NetworkRpcEvent &event) noexcept;
        /** @brief Records timing evidence. @param source Cached producer identity.
         * @param record Owner report. @return Whether admitted. */
        [[nodiscard]] bool Observe(const NetworkDiagnosticSource &source, const NetworkPredictionRecord &record) noexcept;
        /** @brief Records only mismatched canonical hashes from a qualified owner.
         * @param source Cached producer identity. @param record Redacted comparison and receipt metadata.
         * @return False for matching, incomplete, out-of-window, repeated or stale evidence. */
        [[nodiscard]] bool Observe(const NetworkDiagnosticSource &source, const NetworkPredictionDivergence &record) noexcept;
        /** @brief Records actual interest accounting. @param source Cached producer identity.
         * @param record Owner report. @return Whether admitted. */
        [[nodiscard]] bool Observe(const NetworkDiagnosticSource &source, const NetworkInterestRecord &record) noexcept;
        /** @brief Record one selected object's scheduler outcome.
         * @param source Exact producer lifetime. @param record One bounded decision. @return Whether admitted. */
        [[nodiscard]] bool Observe(const NetworkDiagnosticSource &source, const NetworkScheduleRecord &record) noexcept;
        /** @brief Replace the pending inspection page for this publication only.
         * @param source Pinned debugger identity. @param page Exact bounded recipient metadata. @return Whether accepted. */
        [[nodiscard]] bool Observe(const NetworkDiagnosticSource &source, const NetworkObjectPage &page) noexcept;
        /** @brief Select the adjacent inspection page without changing simulation.
         * @param source Pinned identity. @param revision Displayed publication. @param next Forward when true.
         * @return Whether a valid page transition was requested. */
        [[nodiscard]] bool RequestObjects(const NetworkDiagnosticSource &source, std::uint64_t revision, bool next);
        /** @brief Retrieve the display cursor on the owner thread.
         * @param session Authoritative world. @param recipient Exact peer.
         * @return Zero for a new selection, otherwise the requested first index. */
        [[nodiscard]] std::size_t ObjectOffset(NetworkSessionGeneration session, NetworkPeerId recipient) const;
        /** @brief Publishes at an owner safe point and consumes bounded typed commands.
         * @param source Exact producer lifetime. @param nowNanoseconds Monotonic host time.
         * @param metrics Optional already-published metric evidence. @return False on invalid/stale input. */
        [[nodiscard]] bool Publish(const NetworkDiagnosticSource &source, std::uint64_t nowNanoseconds,
                                   const NetworkMetricSnapshot *metrics = nullptr) noexcept;
        /** @brief Copies only the coherent last publication. @return Immutable value projection. */
        [[nodiscard]] NetworkDebuggerSnapshot Snapshot() const;
        /** @brief Queues one action against an exact currently published revision.
         * @param source Expected lifetime. @param revision Expected revision. @param action Closed action.
         * @return False if detached, disabled, stale, invalid or mailbox full. */
        [[nodiscard]] bool Request(const NetworkDiagnosticSource &source, std::uint64_t revision, NetworkCaptureAction action);
        /** @brief Detaches and publishes final evidence before producer dependencies are released. */
        void Detach() noexcept;

    private:
        struct Command {
            NetworkDiagnosticSource source;
            NetworkCaptureAction action;
        };

        void Capture(NetworkCaptureKind kind, ConnectionHandle connection = {}, std::uint64_t amount = 0) noexcept;
        const std::thread::id owner_;
        NetworkDebuggerSnapshot current_;
        mutable std::mutex mutex_;
        NetworkDebuggerSnapshot published_;
        std::array<Command, 8> commands_{};
        std::size_t commandCount_{};
        std::size_t objectOffset_{};
        std::uint64_t sequence_{};
        NetworkDiagnosticHistory<NetworkTrafficWindow, 8> trafficIntervals_;
    };

    /** @brief Optional borrowed observation for one pinned recipient and occurrence. Rebind on activation change. */
    struct NetworkObjectProbe final {
        NetworkDebugger &debugger;
        NetworkDiagnosticSource source;
        NetworkSessionGeneration session;
        NetworkPeerId recipient;
        NetworkObjectId object;
    };

}  // namespace Horo::Network
