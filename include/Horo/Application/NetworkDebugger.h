#pragma once
/** @file NetworkDebugger.h
 * @brief Application query and command boundary for runtime network diagnostics.
 */
#include "Horo/Network/NetworkDebugger.h"

#include <chrono>

namespace Horo::Application {
    /** @brief Presentation provenance; only Live admits capture commands. */
    enum class NetworkDebuggerState : std::uint8_t {
        Detached,
        Disabled,
        Stale,
        Live
    };

    /** @brief Immutable evidence plus application-assessed source freshness. */
    struct NetworkDebuggerProjection final {
        Network::NetworkDebuggerSnapshot snapshot;
        NetworkDebuggerState state{NetworkDebuggerState::Detached};
        bool metricsFresh{}; /**< Metric age and revision are independent of connection and capture updates. */
    };

    /** @brief Closed link simulation actions. No general transport or player mutation capability. */
    enum class NetworkPreviewAction : std::uint8_t {
        Clear,
        Congested,
        Blackout,
        LagSpike,     /**< Add latency for a fixed interval and restore the exact previous link policy. */
        PauseTraffic, /**< Hold bounded event delivery for three ticks, then resume automatically. */
        Count
    };
    /** @brief A queued request has no effect until checked by the owner at the network safe point. */
    enum class NetworkPreviewOutcome : std::uint8_t {
        Denied,
        Queued,
        Applied,
        Failed
    };

    /** @brief Redacted local audit record. Revision identifies the immutable publication acted upon. */
    struct NetworkPreviewAudit final {
        std::uint64_t revision{};
        NetworkPreviewAction action{};
        NetworkPreviewOutcome outcome{};
        std::uint64_t tick{};
    };

    /** @brief Fixed metadata for one explicitly selected isolated preview. */
    struct NetworkPreviewStatus final {
        Network::NetworkDiagnosticSource source;
        Network::ConnectionHandle connection;
        bool enabled{};
        bool pending{};
        Network::NetworkDiagnosticHistory<NetworkPreviewAudit, 16> audit;
    };

    /** @brief Optional application capability shared by host-authorized preview surfaces. Absent by default. */
    class INetworkPreviewControl {
    public:
        virtual ~INetworkPreviewControl() = default;
        /** @brief Copy the authorization and bounded audit for one preview only. @return Immutable status. */
        [[nodiscard]] virtual NetworkPreviewStatus Status() const = 0;
        /** @brief Submit one preset against exact current evidence. Does not advance a transport.
         * @param source Pinned process, session and scene activation.
         * @param revision Pinned debugger publication.
         * @param action Closed preset selection.
         * @return True only if admitted to the owner queue. */
        [[nodiscard]] virtual bool Submit(Network::NetworkDiagnosticSource source, std::uint64_t revision, NetworkPreviewAction action) = 0;
    };

    /** @brief Optional editor host selection. Implementations re-resolve the exact occurrence before navigation. */
    class INetworkObjectNavigation {
    public:
        virtual ~INetworkObjectNavigation() = default;
        /** @brief Reveal an entity or its authored source without editing simulation data.
         * @param source Exact display lifetime. @param revision Displayed publication.
         * @param session World generation. @param object Stable occurrence. @param authored Select authored source when true.
         * @return Whether the host accepted the exact current selection. */
        [[nodiscard]] virtual bool Reveal(Network::NetworkDiagnosticSource source, std::uint64_t revision,
                                          Network::NetworkSessionGeneration session, Network::NetworkObjectId object, bool authored) = 0;
    };

    /** @brief Redacted RPC occurrence pinned to one publication and its one-based history ordinal. */
    struct NetworkRpcSelection final {
        Network::NetworkDiagnosticSource source;
        std::uint64_t revision{};
        std::uint64_t ordinal{};
        Network::NetworkRpcEvent event;

        /** @brief Match all redacted metadata at the original ordinal in an exact live publication.
         * @param projection Current application query result. @return False for malformed, unavailable or superseded evidence. */
        [[nodiscard]] bool Matches(const NetworkDebuggerProjection &projection) const noexcept;
    };

    /** @brief Optional editor host capability. Only the host can resolve an approved RPC declaration to source. */
    class INetworkRpcNavigation {
    public:
        virtual ~INetworkRpcNavigation() = default;
        /** @brief Revalidate current evidence and authorization, then resolve the exact RpcId in the active host registry.
         * @param selection Borrowed immutable selection. Never infer a source from the peer, object or a path in payload data.
         * @return False for stale evidence, denied access, unknown declarations or unavailable source mappings. */
        [[nodiscard]] virtual bool Reveal(const NetworkRpcSelection &selection) = 0;
    };

    /** @brief Read-only capability injected into the Net pane. */
    class INetworkDebuggerQuery {
    public:
        virtual ~INetworkDebuggerQuery() = default;
        /** @brief Returns current coherent evidence and provenance. @return Value projection, never mutable runtime state. */
        [[nodiscard]] virtual NetworkDebuggerProjection Query() const = 0;
    };

    /** @brief Typed application operations; no transport/runtime mutation is exposed to presentation. */
    class INetworkDebuggerControl {
    public:
        virtual ~INetworkDebuggerControl() = default;
        /** @brief Queues a bounded action only against current live evidence.
         * @param source Expected process/session/scene identity borrowed for this call; queued commands copy it. @param revision Expected
         * immutable revision.
         * @param action Capture operation. @return True when queued; false for stale/disabled/detached evidence or backpressure. */
        [[nodiscard]] virtual bool Request(const Network::NetworkDiagnosticSource &source, std::uint64_t revision,
                                           Network::NetworkCaptureAction action) = 0;

        /** @brief Request an adjacent object page if supported.
         * @param source Displayed lifetime. @param revision Displayed publication. @param next Forward when true.
         * @return True when accepted. Capture-only controls decline by default. */
        [[nodiscard]] virtual bool RequestObjects(const Network::NetworkDiagnosticSource &, std::uint64_t, bool) {
            return false;
        }
    };

    /** @brief Host-owned application bridge; producer lifetime is owned here and outlives composed adapters.
     * Source activation/publication/detachment occur on the host network owner thread. Query and Request
     * may run on the editor thread. Freshness uses monotonic time, never simulation ticks or wall time.
     */
    class NetworkDebuggerService final : public INetworkDebuggerQuery, public INetworkDebuggerControl {
    public:
        /** @brief Selects a finite freshness timeout. @param staleAfter Positive timeout; non-positive input fails closed as stale. */
        explicit NetworkDebuggerService(std::chrono::nanoseconds staleAfter = std::chrono::seconds{2});
        /** @brief Starts an exact scene activation; this host issues a fresh session identity.
         * @param scene Runtime scene identity. @param sceneGeneration Scene activation epoch.
         * @param enabled Actual network instrumentation election. @param provider Actual selected provider kind. @return Whether activation
         * succeeds. */
        [[nodiscard]] bool Begin(std::uint64_t scene, std::uint64_t sceneGeneration, bool enabled,
                                 Network::NetworkDiagnosticProvider provider = Network::NetworkDiagnosticProvider::Other);
        /** @brief Borrows the producer for explicit host composition. @return Collector owned by this service. */
        [[nodiscard]] Network::NetworkDebugger &Producer() noexcept;
        /** @brief Publishes with the process monotonic clock. @param source Exact active identity.
         * @param metrics Optional coherent owner metrics. @return Whether publication succeeds. */
        [[nodiscard]] bool Publish(const Network::NetworkDiagnosticSource &source, const Network::NetworkMetricSnapshot *metrics = nullptr);
        /** @copydoc INetworkDebuggerQuery::Query */
        [[nodiscard]] NetworkDebuggerProjection Query() const override;
        /** @copydoc INetworkDebuggerControl::Request */
        [[nodiscard]] bool Request(const Network::NetworkDiagnosticSource &source, std::uint64_t revision,
                                   Network::NetworkCaptureAction action) override;
        /** @copydoc INetworkDebuggerControl::RequestObjects */
        [[nodiscard]] bool RequestObjects(const Network::NetworkDiagnosticSource &source, std::uint64_t revision, bool next) override;
        /** @brief Assesses immutable evidence using supplied monotonic time, for host adapters and deterministic tests.
         * @param snapshot Coherent producer evidence. @param nowNanoseconds Current process monotonic time.
         * @param staleAfterNanoseconds Positive maximum publication age. @return Explicit provenance state. */
        [[nodiscard]] static NetworkDebuggerState Assess(const Network::NetworkDebuggerSnapshot &snapshot, std::uint64_t nowNanoseconds,
                                                         std::uint64_t staleAfterNanoseconds) noexcept;

    private:
        Network::NetworkDebugger producer_;
        std::uint64_t staleAfter_{};
        std::uint64_t processGeneration_{};
        std::uint64_t nextSession_{1};
    };
}  // namespace Horo::Application
