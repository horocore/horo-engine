#include "Horo/Application/NetworkDebugger.h"

#include <tuple>

namespace Horo::Application {
    namespace {
        /** @brief Samples the process steady clock for publication age only. */
        std::uint64_t Now() {
            return static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
        }
    }  // namespace

    /** @copydoc NetworkRpcSelection::Matches */
    bool NetworkRpcSelection::Matches(const NetworkDebuggerProjection &projection) const noexcept {
        const auto &snapshot = projection.snapshot;
        if (projection.state != NetworkDebuggerState::Live || !snapshot.attached || !snapshot.enabled || !source.Valid() ||
            source != snapshot.source || revision == 0 || revision != snapshot.revision)
            return false;
        const auto &history = snapshot.rpcEvents;
        if (history.size > history.records.size() || ordinal <= history.dropped || ordinal - history.dropped > history.size)
            return false;
        if (!event.connection.IsValid() || !event.peerSessionGeneration || !event.tick || !event.sender.IsValid() || !event.id.IsValid() ||
            !event.object.IsValid() || !event.invocation || event.direction >= Network::RpcDirection::Count ||
            event.delivery >= Network::DeliveryPolicy::Count || event.phase >= Network::NetworkRpcPhase::Count ||
            event.outcome >= Network::NetworkRpcOutcome::Count || event.outcome == Network::NetworkRpcOutcome::Invalid)
            return false;
        const auto metadata = [](const Network::NetworkRpcEvent &row) {
            return std::tie(row.connection, row.peerSessionGeneration, row.tick, row.sender, row.direction, row.delivery, row.id,
                            row.object, row.invocation, row.phase, row.outcome);
        };
        return metadata(event) == metadata(history.records[static_cast<std::size_t>(ordinal - history.dropped - 1)]);
    }

    /** @copydoc NetworkDebuggerService::NetworkDebuggerService */
    NetworkDebuggerService::NetworkDebuggerService(const std::chrono::nanoseconds staleAfter)
        : staleAfter_(staleAfter.count() > 0 ? static_cast<std::uint64_t>(staleAfter.count()) : 0), processGeneration_(Now()) {}

    /** @copydoc NetworkDebuggerService::Begin */
    bool NetworkDebuggerService::Begin(const std::uint64_t scene, const std::uint64_t sceneGeneration, const bool enabled,
                                       const Network::NetworkDiagnosticProvider provider) {
        if (nextSession_ == 0)
            return false;
        const bool begun = producer_.Begin({processGeneration_, nextSession_, scene, sceneGeneration}, enabled, provider);
        if (begun)
            ++nextSession_;
        return begun;
    }

    /** @copydoc NetworkDebuggerService::Producer */
    Network::NetworkDebugger &NetworkDebuggerService::Producer() noexcept {
        return producer_;
    }

    /** @copydoc NetworkDebuggerService::Publish */
    bool NetworkDebuggerService::Publish(const Network::NetworkDiagnosticSource &source, const Network::NetworkMetricSnapshot *metrics) {
        return producer_.Publish(source, Now(), metrics);
    }

    /** @copydoc NetworkDebuggerService::Assess */
    NetworkDebuggerState NetworkDebuggerService::Assess(const Network::NetworkDebuggerSnapshot &snapshot, const std::uint64_t now,
                                                        const std::uint64_t staleAfter) noexcept {
        using enum NetworkDebuggerState;
        if (!snapshot.attached || !snapshot.source.Valid())
            return Detached;
        if (!snapshot.enabled)
            return Disabled;
        if (snapshot.publishedNanoseconds == 0 || now < snapshot.publishedNanoseconds || staleAfter == 0 ||
            now - snapshot.publishedNanoseconds > staleAfter || snapshot.metrics.closed)
            return Stale;
        return Live;
    }

    /** @copydoc NetworkDebuggerService::Query */
    NetworkDebuggerProjection NetworkDebuggerService::Query() const {
        auto snapshot = producer_.Snapshot();
        const auto now = Now();
        const auto state = Assess(snapshot, now, staleAfter_);
        const bool fresh = state == NetworkDebuggerState::Live && snapshot.metrics.enabled && snapshot.metricNanoseconds &&
                           now >= snapshot.metricNanoseconds && now - snapshot.metricNanoseconds <= staleAfter_;
        return {snapshot, state, fresh};
    }

    /** @copydoc NetworkDebuggerService::Request */
    bool NetworkDebuggerService::Request(const Network::NetworkDiagnosticSource &source, const std::uint64_t revision,
                                         const Network::NetworkCaptureAction action) {
        if (Query().state != NetworkDebuggerState::Live)
            return false;
        return producer_.Request(source, revision, action);
    }

    /** @copydoc NetworkDebuggerService::RequestObjects */
    bool NetworkDebuggerService::RequestObjects(const Network::NetworkDiagnosticSource &source, std::uint64_t revision, bool next) {
        return Query().state == NetworkDebuggerState::Live && producer_.RequestObjects(source, revision, next);
    }
}  // namespace Horo::Application
