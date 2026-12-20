#pragma once

/**
 * @file NetworkMetricTransport.h
 * @brief Optional host-composed transport measurement adapter.
 */

#include "Horo/Network/NetworkDebugger.h"
#include "Horo/Network/NetworkLifecycle.h"
#include "Horo/Network/NetworkMetrics.h"
#include "Horo/Network/NetworkTransport.h"

#include <memory>

namespace Horo::Network {
    /** @brief Host-supplied diagnostic identity of one already authorized, encoded RPC at NetworkFlush. */
    struct NetworkRpcSubmission final {
        NetworkOperationGeneration session;
        std::uint64_t tick{};
        NetworkPeerId sender;
        RpcDirection direction{RpcDirection::Count};
        RpcId id;
        NetworkObjectId object;
        std::uint64_t invocation{};
        RpcTarget target{RpcTarget::Count};
        NetworkPeerId recipient; /**< Exact client recipient, empty for an authority destination. */
    };

    /**
     * @brief Backend-neutral transport decorator that records actual admitted wire traffic.
     * @details The host owns metrics longer than this transport. No backend or sink is selected here.
     *          Transport-category counts are wire totals; protocol-category counts supplied by the
     *          owner are additional semantic observations, not partitions to sum with wire totals.
     */
    class NetworkMetricTransport final : public INetworkTransport {
    public:
        /** @brief Takes a non-null unique backend and borrows an owner-thread metrics accumulator.
         * @param backend Non-null transport owned exclusively by this adapter.
         * @param metrics Collector that outlives this adapter and is used on its owner thread.
         * @param debugger Optional host-owned diagnostics collector that outlives this adapter. */
        NetworkMetricTransport(std::unique_ptr<INetworkTransport> backend, NetworkMetrics &metrics,
                               NetworkDebugger *debugger = nullptr) noexcept;
        /** @copydoc INetworkTransport::Initialize */
        [[nodiscard]] Result<void> Initialize(const NetworkTransportConfig &config) override;
        /** @copydoc INetworkTransport::Listen */
        [[nodiscard]] Result<ListenerHandle> Listen(const NetworkListenRequest &request) override;
        /** @copydoc INetworkTransport::Connect */
        [[nodiscard]] Result<ConnectionHandle> Connect(const NetworkConnectRequest &request) override;
        /** @copydoc INetworkTransport::Send */
        [[nodiscard]] Result<void> Send(ConnectionHandle connection, ChannelId channel, std::span<const std::byte> payload,
                                        DeliveryPolicy delivery) override;
        /**
         * @brief Send once and observe the local submission result without inspecting the payload.
         * @details The host validates the grant, descriptor and envelope before calling. Metadata has no authority
         * over routing. Missing, stale or invalid diagnostics never suppress or retry a send.
         * @param connection Exact transport lifetime.
         * @param channel Admitted command channel.
         * @param payload Complete encoded envelope for one invocation.
         * @param delivery Host-selected delivery policy for this declaration.
         * @param submission Copied metadata from that same invocation.
         * @return Original transport result, independent of diagnostic admission.
         */
        [[nodiscard]] Result<void> SendRpc(ConnectionHandle connection, ChannelId channel, std::span<const std::byte> payload,
                                           DeliveryPolicy delivery, NetworkRpcSubmission submission);
        /** @copydoc INetworkTransport::Close */
        [[nodiscard]] Result<void> Close(ConnectionHandle connection) override;
        /** @copydoc INetworkTransport::CloseListener */
        [[nodiscard]] Result<void> CloseListener(ListenerHandle listener) override;
        /** @copydoc INetworkTransport::PollEvents */
        [[nodiscard]] Result<std::size_t> PollEvents(INetworkTransportEventConsumer &consumer) override;
        /** @copydoc INetworkTransport::Stats */
        [[nodiscard]] NetworkTransportStats Stats() const noexcept override;
        /** @copydoc INetworkTransport::ConnectionStats */
        [[nodiscard]] Result<NetworkConnectionStats> ConnectionStats(ConnectionHandle connection) const override;
        /** @copydoc INetworkTransport::Capabilities */
        [[nodiscard]] TransportCapabilities Capabilities() const noexcept override;
        /** @copydoc INetworkTransport::Shutdown */
        void Shutdown() noexcept override;

    private:
        std::unique_ptr<INetworkTransport> backend_;
        NetworkMetrics &metrics_;
        NetworkDebugger *debugger_{};
        NetworkDiagnosticSource source_{};
    };
}  // namespace Horo::Network
