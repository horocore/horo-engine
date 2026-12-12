#include "Horo/Network/NetworkPredictionDiagnostics.h"

namespace Horo::Network {
    namespace {
        /** @brief Cross-checks the exact retired interval and gap semantics without borrowing the live ledger. */
        bool ValidReceipt(const NetworkInputAcknowledgement &receipt, const std::uint64_t previous,
                          const Input::SimulationTick firstTick) noexcept {
            if (!firstTick || receipt.throughTick < firstTick || receipt.sequence != receipt.throughTick - firstTick + 1 ||
                receipt.sequence <= previous || receipt.sequence - previous > MaximumNetworkInputWindow)
                return false;
            if (receipt.latestMissingTick && (receipt.latestMissingTick < firstTick || receipt.latestMissingTick > receipt.throughTick))
                return false;
            return receipt.correctionRequired == (receipt.latestMissingTick >= firstTick + previous);
        }
    }  // namespace

    /** @copydoc NetworkPredictionDiagnostics::NetworkPredictionDiagnostics */
    NetworkPredictionDiagnostics::NetworkPredictionDiagnostics(NetworkDebugger &debugger, const NetworkInputGrant &grant) noexcept
        : debugger_(debugger), source_(debugger.Source()), grant_(grant) {}

    /** @copydoc NetworkPredictionDiagnostics::Observe */
    bool NetworkPredictionDiagnostics::Observe(const NetworkInputGrant &current, const std::uint64_t previousSequence,
                                               const NetworkInputAcknowledgement &receipt,
                                               const NetworkPredictionComparison &comparison) const noexcept {
        const auto &role = grant_.binding;
        if (current != grant_ || role.role != ReplicationExecutionRole::AutonomousClient || !role.IsValid() ||
            !grant_.connection.IsValid() || !grant_.admission.IsValid() || !grant_.remote.IsValid() || !grant_.schema.IsValid())
            return false;
        if (comparison.tick != receipt.throughTick || !ValidReceipt(receipt, previousSequence, grant_.firstTick))
            return false;
        return debugger_.Observe(source_, NetworkPredictionDivergence{comparison, role.session, role.object, role.revision, role.schema,
                                                                      role.schemaVersion, grant_.stream.Value(), previousSequence + 1,
                                                                      receipt.sequence, receipt.latestMissingTick});
    }
}  // namespace Horo::Network
