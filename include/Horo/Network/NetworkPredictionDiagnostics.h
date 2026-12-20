#pragma once

/**
 * @file NetworkPredictionDiagnostics.h
 * @brief Owner-side projection of confirmed input and canonical comparison evidence.
 */

#include "Horo/Network/NetworkDebugger.h"
#include "Horo/Network/NetworkInputHistory.h"

namespace Horo::Network {
    /**
     * @brief Diagnostic adapter pinned to one client input grant and debugger activation.
     * @details A state owner calls this after accepting a receipt and comparing its already
     * computed canonical field digests. Recording never drives a simulation decision.
     * The grant is copied at binding. No mutable gameplay or history reference is retained.
     */
    class NetworkPredictionDiagnostics final {
    public:
        /**
         * @brief Binds once on the debugger owner thread.
         * @param debugger Collector that outlives this adapter.
         * @param grant Exact active client stream. Rebind after ownership, session or scene replacement.
         */
        NetworkPredictionDiagnostics(NetworkDebugger &debugger, const NetworkInputGrant &grant) noexcept;

        /**
         * @brief Records an exact mismatch at a confirmed tick, without querying any state owner.
         * @details Retained fields for one stream and tick must agree on the accepted interval and latest missing tick.
         * Different ticks in that stream must share one sequence origin, retire disjoint ranges in tick order
         * and preserve the latest gap until a later tick is missed. Comparisons may arrive out of order.
         * Each field and category pair contributes at most one comparison per tick while retained.
         * @param current Host revalidated client grant at the comparison safe point.
         * @param previousSequence Last cumulatively acknowledged sequence before this receipt, zero initially.
         * @param receipt Accepted result from NetworkInputHistory::Acknowledge for this grant.
         * @param comparison Owner-computed hashes and error at the receipt tick.
         * @return True only if admitted as divergence. Never use this result to gate correction or replay.
         */
        [[nodiscard]] bool Observe(const NetworkInputGrant &current, std::uint64_t previousSequence,
                                   const NetworkInputAcknowledgement &receipt,
                                   const NetworkPredictionComparison &comparison) const noexcept;

    private:
        NetworkDebugger &debugger_;
        NetworkDiagnosticSource source_;
        NetworkInputGrant grant_;
    };
}  // namespace Horo::Network
