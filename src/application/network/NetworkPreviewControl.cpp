#include "NetworkPreviewControl.h"

#include "Horo/Network/NetworkErrors.h"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>

namespace Horo::Application::Internal {
    namespace {
        using namespace Network;
        constexpr std::array Presets{NetworkConditionPresets::Clear, NetworkConditionPresets::Congested, NetworkConditionPresets::Blackout};
        static_assert(Presets.size() == static_cast<std::size_t>(NetworkPreviewAction::Count));

        /** @brief Commands are meaningful only for a currently identified deterministic publication. */
        bool Matches(const NetworkDebuggerProjection &projection, NetworkDiagnosticSource source, std::uint64_t revision) {
            return projection.state == NetworkDebuggerState::Live &&
                   projection.snapshot.provider == NetworkDiagnosticProvider::Deterministic && projection.snapshot.source == source &&
                   projection.snapshot.revision == revision;
        }
    }  // namespace

    /** @copydoc CreateCustomPreviewLink */
    Result<Network::NetworkChaosScenario> CreateCustomPreviewLink(const PlayTopologyPlan &plan, const PlayTopologyCatalog &project,
                                                                  const PlayTopologyUserSettings &user,
                                                                  const PlayTopologyCapabilities &capabilities,
                                                                  const Network::NetworkPreviewConditionGrant &grant,
                                                                  Network::NetworkChaosScenarioDescriptor descriptor) {
        using Link = Result<Network::NetworkChaosScenario>;
        if (const auto valid = ValidatePlayTopologyPlan(plan, project, user, capabilities); valid.HasError())
            return Link::Failure(valid.ErrorValue());
        if (!plan.conditions || descriptor.profile != Network::NetworkChaosProfile::Preview || descriptor.scope != grant.scope ||
            grant.scope.host.Value() != plan.generation || descriptor.topology.size() != 1 ||
            descriptor.topology.front() != grant.connection)
            return Link::Failure(MakeError(Network::NetworkChaosErrors::Disabled));
        const auto &value = *plan.conditions;
        const Network::NetworkConditionPreset preset{value.latencyTicks,          value.jitterTicks,
                                                     value.lossPerTenThousand,    value.duplicatePerTenThousand,
                                                     value.reorderPerTenThousand, value.bandwidthBytesPerTick};
        auto resolved = preset.Replacement(descriptor.transport.scenario);
        if (resolved.HasError())
            return Link::Failure(resolved.ErrorValue());
        descriptor.transport.scenario = resolved.Value();
        return Network::NetworkChaosScenario::Create(descriptor);
    }

    /** @copydoc NetworkPreviewControl::NetworkPreviewControl */
    NetworkPreviewControl::NetworkPreviewControl(const NetworkDebuggerService &service, Network::NetworkChaosScenario &scenario,
                                                 Network::NetworkPreviewConditionGrant grant)
        : service_(service), scenario_(scenario), grant_(grant), owner_(std::this_thread::get_id()) {
        const auto snapshot = service.Query().snapshot;
        const auto &descriptor = scenario.Descriptor();
        status_.source = snapshot.source;
        status_.connection = grant.connection;
        scenarioRevision_ = descriptor.revision;
        status_.enabled = snapshot.attached && snapshot.enabled && snapshot.provider == Network::NetworkDiagnosticProvider::Deterministic &&
                          descriptor.scope.host.Value() == snapshot.source.process &&
                          descriptor.scope.session.Value() == snapshot.source.session && scenario.AcceptsPreviewGrant(grant);
    }

    /** @brief Record under the queue lock, retaining only the most recent outcomes. */
    void NetworkPreviewControl::Record(NetworkPreviewAudit entry) {
        auto &history = status_.audit;
        if (history.size == history.records.size()) {
            std::move(history.records.begin() + 1, history.records.end(), history.records.begin());
            if (history.dropped != std::numeric_limits<std::uint64_t>::max())
                ++history.dropped;
            --history.size;
        }
        history.records[history.size++] = entry;
    }

    /** @copydoc NetworkPreviewControl::Status */
    NetworkPreviewStatus NetworkPreviewControl::Status() const {
        std::scoped_lock lock{mutex_};
        return status_;
    }

    /** @copydoc NetworkPreviewControl::Submit */
    bool NetworkPreviewControl::Submit(Network::NetworkDiagnosticSource source, std::uint64_t revision, NetworkPreviewAction action) {
        std::scoped_lock lock{mutex_};
        if (action >= NetworkPreviewAction::Count)
            return false;
        if (!status_.enabled || request_ || source != status_.source || revision <= lastAccepted_ ||
            !Matches(service_.Query(), source, revision)) {
            Record({revision, action, NetworkPreviewOutcome::Denied});
            return false;
        }
        request_ = NetworkPreviewAudit{revision, action, NetworkPreviewOutcome::Queued};
        lastAccepted_ = revision;
        status_.pending = true;
        Record(*request_);
        return true;
    }

    /** @copydoc NetworkPreviewControl::ApplyPending */
    Result<std::size_t> NetworkPreviewControl::ApplyPending(const Network::NetworkPreviewConditionGrant &grant, std::uint64_t tick,
                                                            std::span<Network::DeterministicTransportEvent> output) {
        using ResultType = Result<std::size_t>;
        if (std::this_thread::get_id() != owner_)
            return ResultType::Failure(MakeError(Network::NetworkErrors::NetworkIoWrongThread));
        std::scoped_lock lock{mutex_};
        if (!request_)
            return ResultType::Failure(MakeError(Network::NetworkChaosErrors::Disabled));
        auto command = *request_;
        request_.reset();
        status_.pending = false;
        command.tick = tick;
        if (!scenario_.AcceptsPreviewGrant(grant_))
            status_.enabled = false;
        if (!status_.enabled || grant.connection != grant_.connection || grant.scope != grant_.scope ||
            !Matches(service_.Query(), status_.source, command.revision)) {
            command.outcome = NetworkPreviewOutcome::Denied;
            Record(command);
            return ResultType::Failure(MakeError(Network::NetworkChaosErrors::StaleScope));
        }
        auto result = scenario_.AdvancePreview(grant,
                                               {grant.scope, grant.connection, scenarioRevision_, tick,
                                                Presets[static_cast<std::size_t>(command.action)]},
                                               output);
        if (result.HasValue())
            scenarioRevision_ = scenario_.Descriptor().revision;
        command.outcome = result.HasValue() ? NetworkPreviewOutcome::Applied : NetworkPreviewOutcome::Failed;
        Record(command);
        return result;
    }

    /** @copydoc NetworkPreviewControl::Revoke */
    void NetworkPreviewControl::Revoke() {
        std::scoped_lock lock{mutex_};
        status_.enabled = false;
        if (request_) {
            Record({request_->revision, request_->action, NetworkPreviewOutcome::Denied});
            request_.reset();
            status_.pending = false;
        }
    }
}  // namespace Horo::Application::Internal
