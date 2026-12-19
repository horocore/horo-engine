#include "Horo/Network/NetworkPredictionDiagnostics.h"

namespace Horo::Network {
    /** @copydoc NetworkPredictionDiagnostics::NetworkPredictionDiagnostics */
    NetworkPredictionDiagnostics::NetworkPredictionDiagnostics(NetworkDebugger &debugger, const NetworkInputGrant &grant) noexcept
        : debugger_(debugger), source_(debugger.Source()), grant_(grant) {}

    /** @copydoc NetworkPredictionDiagnostics::Observe */
    bool NetworkPredictionDiagnostics::Observe(const NetworkInputGrant &current, const std::uint64_t previousSequence,
                                               const NetworkInputAcknowledgement &receipt,
                                               const NetworkPredictionComparison &comparison) const noexcept {
        const auto &role = grant_.binding;
        if (current != grant_ || comparison.tick != receipt.throughTick || !receipt.AcceptedFor(grant_, previousSequence))
            return false;
        return debugger_.Observe(source_, NetworkPredictionDivergence{comparison, role.session, role.object, role.revision, role.schema,
                                                                      role.schemaVersion, grant_.stream.Value(), previousSequence + 1,
                                                                      receipt.sequence, receipt.latestMissingTick,
                                                                      role.localPeer.value_or(NetworkPeerId{})});
    }
}  // namespace Horo::Network
