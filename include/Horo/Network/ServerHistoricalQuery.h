#pragma once

/** @file ServerHistoricalQuery.h
 * @brief Opt-in authority-side exact-tick queries for one approved scalar field.
 */

#include "Horo/Network/NetworkInputHistory.h"
#include "Horo/Network/ReplicationStateCapture.h"

#include <variant>
#include <vector>

namespace Horo::Network {
    /** @brief Detached value only. Variable-size fields and native object references are unsupported. */
    using HistoricalScalar = std::variant<bool, std::int64_t, std::uint64_t, double>;

    /**
     * @brief Optional single-owner history of one field on the input owner's authoritative occurrence.
     * @details The trusted host chooses the field and source. No remote caller may select a field or receive
     * unrestricted query access. Destroy the history before a correction, admission change or source replacement.
     * Retain once per committed tick after Consume. Query only on the owner thread before the next decision.
     */
    class ServerHistoricalQuery final {
    public:
        ServerHistoricalQuery(const ServerHistoricalQuery &) = delete;
        ServerHistoricalQuery &operator=(const ServerHistoricalQuery &) = delete;

        /**
         * @brief Reserves a fixed ring on a live role-bound authority input stream.
         * @param input Exact server ledger, weakly observed for revocation.
         * @param current Host-authenticated current grant, never packet-supplied.
         * @param field Explicitly permitted scalar field on the granted object.
         * @param window Tick span including the present, bounded by the negotiated input window.
         * @return Sole query owner or a typed permission, budget or capacity error.
         */
        [[nodiscard]] static Result<std::unique_ptr<ServerHistoricalQuery>> Create(const NetworkInputHistory &input,
                                                                                   const NetworkInputGrant &current, FieldId field,
                                                                                   std::size_t window);

        /**
         * @brief Copies the selected value from an exact authority commit, including neutral-input ticks.
         * @param input Same role-bound server ledger.
         * @param current Fresh host admission evidence.
         * @param capture Current canonical capture coordinator, fixed on first successful retention.
         * @return Success or a typed error without storing a partial sample.
         */
        [[nodiscard]] Result<void> Retain(const NetworkInputHistory &input, const NetworkInputGrant &current,
                                          const ReplicationStateCapture &capture);

        /**
         * @brief Reads an exact preceding tick only during a non-missing authority decision.
         * @param input Same role-bound server ledger after Consume.
         * @param current Fresh host admission evidence.
         * @param tick Requested committed tick, never rounded, interpolated or clamped.
         * @return Detached scalar or a typed permission, stale or unavailable-tick error.
         */
        [[nodiscard]] Result<HistoricalScalar> Read(const NetworkInputHistory &input, const NetworkInputGrant &current,
                                                    Input::SimulationTick tick) const;

    private:
        struct Sample final {
            Input::SimulationTick tick{};
            HistoricalScalar value{};
        };

        ServerHistoricalQuery(const NetworkInputHistory &input, FieldId field, std::size_t window);
        [[nodiscard]] Result<void> Check(const NetworkInputHistory &input, const NetworkInputGrant &current) const;

        std::weak_ptr<const Input::GameplayInputFrame[]> ring_;
        FieldId field_;
        std::vector<Sample> samples_;
        const ReplicationStateCapture *source_{}; /**< Identity only, never dereferenced. */
        std::weak_ptr<const ReplicationCapturedState> latest_;
        Input::SimulationTick retained_{};
    };
}  // namespace Horo::Network
