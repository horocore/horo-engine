#pragma once
/** @file NetworkPreviewControl.h
 * @brief Non-installed owner bridge to a single non-shipping simulated link.
 */
#include "Horo/Application/NetworkDebugger.h"
#include "Horo/Application/PlayTopology.h"
#include "Horo/Network/NetworkChaosScenario.h"

#include <mutex>
#include <optional>
#include <thread>

namespace Horo::Application::Internal {
    /** @brief Create one authorized simulated link with the launch plan's pinned custom preset.
     * @param plan Preflight result with a selected custom preset.
     * @param project Current portable catalog.
     * @param user Current local overrides.
     * @param capabilities Current preview evidence. The generation identifies the host.
     * @param grant Exact owner authorization for this session and link.
     * @param descriptor Owner-supplied seed and limits. A host timeline is allowed only when the preset has none.
     * @return Isolated preview or typed stale, unauthorized or invalid scenario failure. */
    [[nodiscard]] Result<Network::NetworkChaosScenario> CreateCustomPreviewLink(const PlayTopologyPlan &plan,
                                                                                const PlayTopologyCatalog &project,
                                                                                const PlayTopologyUserSettings &user,
                                                                                const PlayTopologyCapabilities &capabilities,
                                                                                const Network::NetworkPreviewConditionGrant &grant,
                                                                                Network::NetworkChaosScenarioDescriptor descriptor);

    /** @brief Construct once per activation on the scenario owner. Dispose before the service and scenario. */
    class NetworkPreviewControl final : public INetworkPreviewControl {
    public:
        /** @brief Bind host-provided authority independently of any incoming command.
         * @param service Borrowed debugger for this preview.
         * @param scenario Borrowed single-link simulated preview. Do not move or replace while bound.
         * @param grant Exact owner grant. An empty grant disables commands. */
        NetworkPreviewControl(const NetworkDebuggerService &service, Network::NetworkChaosScenario &scenario,
                              Network::NetworkPreviewConditionGrant grant);
        /** @copydoc INetworkPreviewControl::Status */
        [[nodiscard]] NetworkPreviewStatus Status() const override;
        /** @copydoc INetworkPreviewControl::Submit */
        [[nodiscard]] bool Submit(Network::NetworkDiagnosticSource source, std::uint64_t revision, NetworkPreviewAction action) override;
        /** @brief Consume one request on the owner thread. Recheck publication freshness and the host's current authority.
         * @param grant Owner's current authorization, independent of the UI or console.
         * @param tick Exact next scenario tick.
         * @param output Borrowed event destination with the scenario's configured capacity.
         * @return Produced event count on success. A stale or denied command does not consume the tick.
         * The host advances normally when no command is queued. */
        [[nodiscard]] Result<std::size_t> ApplyPending(const Network::NetworkPreviewConditionGrant &grant, std::uint64_t tick,
                                                       std::span<Network::DeterministicTransportEvent> output);
        /** @brief Permanently withdraw the capability and cancel outstanding work before detachment. */
        void Revoke();

    private:
        void Record(NetworkPreviewAudit entry);
        const NetworkDebuggerService &service_;
        Network::NetworkChaosScenario &scenario_;
        const Network::NetworkPreviewConditionGrant grant_;
        const std::thread::id owner_;
        mutable std::mutex mutex_;
        NetworkPreviewStatus status_;
        std::optional<NetworkPreviewAudit> request_;
        std::uint64_t scenarioRevision_{};
        std::uint64_t lastAccepted_{};
    };
}  // namespace Horo::Application::Internal
