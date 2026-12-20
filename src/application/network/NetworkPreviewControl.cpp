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
        static_assert(Presets.size() == static_cast<std::size_t>(NetworkPreviewAction::LagSpike));
        static_assert(Presets.size() + 2 == static_cast<std::size_t>(NetworkPreviewAction::Count));

        static_assert(static_cast<std::size_t>(PlayConditionAction::Restore) == Presets.size());

        /** @brief Resolve portable actions into fixed replay storage, retaining only owner-provided seed and generations. */
        Result<void> CompileTimeline(std::span<const PlayConditionStep> steps, const NetworkConditionPreset &original,
                                     ConnectionHandle link, TransportImpairmentScenarioV1 impairment, std::span<NetworkChaosAction> out) {
            for (const auto &step : steps) {
                auto &entry = out.front();
                out = out.subspan(1);
                entry.tick = step.tick;
                using enum PlayConditionAction;
                switch (step.action) {
                    case Clear:
                    case Congested:
                    case Blackout:
                    case Restore: {
                        const auto &condition = step.action == Restore ? original : Presets[static_cast<std::size_t>(step.action)];
                        const auto next = condition.Replacement(impairment);
                        if (next.HasError())
                            return Result<void>::Failure(next.ErrorValue());
                        entry.kind = NetworkChaosActionKind::Impairment;
                        entry.impairment = impairment = next.Value();
                        break;
                    }
                    case Stall:
                    case Resume:
                        entry.kind = step.action == Stall ? NetworkChaosActionKind::Stall : NetworkChaosActionKind::Resume;
                        break;
                    case Disconnect:
                    case Restart:
                        entry.connection = link;
                        entry.kind = step.action == Disconnect ? NetworkChaosActionKind::Disconnect : NetworkChaosActionKind::Restart;
                        if (step.action == Restart) {
                            const auto next = link.NextGeneration();
                            if (next.HasError())
                                return Result<void>::Failure(next.ErrorValue());
                            link = next.Value();
                        }
                        break;
                    case Count:
                        return Result<void>::Failure(MakeError(NetworkChaosErrors::Invalid));
                }
            }
            return Result<void>::Success();
        }

        /** @brief Translate an authorized debugger action into the exact revision-bound transport command. */
        NetworkPreviewConditionCommand PreviewChange(const NetworkPreviewConditionGrant &grant, std::uint64_t revision, std::uint64_t tick,
                                                     NetworkPreviewAction action) {
            NetworkPreviewConditionCommand change{grant.scope, grant.connection, revision, tick};
            const auto preset = static_cast<std::size_t>(action);
            if (preset < Presets.size())
                change.preset = Presets[preset];
            change.lagSpike = action == NetworkPreviewAction::LagSpike;
            change.pauseTraffic = action == NetworkPreviewAction::PauseTraffic;
            return change;
        }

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
        std::array<Network::NetworkChaosAction, MaximumPlayConditionSteps> timeline{};
        if (!value.timeline.empty()) {
            if (!descriptor.timeline.empty() || value.timeline.size() > timeline.size())
                return Link::Failure(MakeError(Network::NetworkChaosErrors::Invalid));
            const auto compiled = CompileTimeline(value.timeline, preset, grant.connection, resolved.Value(), timeline);
            if (compiled.HasError())
                return Link::Failure(compiled.ErrorValue());
            descriptor.timeline = std::span{timeline}.first(value.timeline.size());
        }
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
        // A separate owner edit can supersede this binding without changing the connection generation.
        if (!scenario_.AcceptsPreviewGrant(grant_) || scenario_.Descriptor().revision != scenarioRevision_)
            status_.enabled = false;
        if (!status_.enabled || grant.connection != grant_.connection || grant.scope != grant_.scope ||
            !Matches(service_.Query(), status_.source, command.revision)) {
            command.outcome = NetworkPreviewOutcome::Denied;
            Record(command);
            return ResultType::Failure(MakeError(Network::NetworkChaosErrors::StaleScope));
        }
        const auto change = PreviewChange(grant, scenarioRevision_, tick, command.action);
        auto result = scenario_.AdvancePreview(grant, change, output);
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
