#pragma once
/**
 * @file ReplicationWorldBudget.h
 * @brief Owner-lane allocation of world replication work before individual recipient scheduling.
 */
#include "Horo/Network/ReplicationInterest.h"

#include <memory>

namespace Horo::Network {
    /** @brief One recipient's pending cost and minimum useful reservation in the same units.
     * A zero minimum requests divisible work. Zero demand retires any unused credit for this lane.
     */
    struct ReplicationWorkDemand final {
        std::uint64_t requested{};
        std::uint64_t minimum{};
    };

    /** @brief Detached cost estimates for one recipient of the current committed authority tick. */
    struct ReplicationPeerDemand final {
        InterestQuery cut;
        ReplicationWorkDemand interestMicros;
        ReplicationWorkDemand captureMicros;
        ReplicationWorkDemand schedulingMicros;
        ReplicationWorkDemand capturedObjects;
    };

    /** @brief Independent hard ceilings. Capture must fit both its work and its object ceiling. */
    struct ReplicationWorkLimits final {
        std::uint64_t interestMicros{};
        std::uint64_t captureMicros{};
        std::uint64_t schedulingMicros{};
        std::uint64_t capturedObjects{};
        constexpr bool operator==(const ReplicationWorkLimits &) const noexcept = default;
    };

    /** @brief One immutable reservation for an exact recipient, generation and tick. */
    class ReplicationWorkShare final {
    public:
        /** @brief Recipient identity. @return Invalid for a default-constructed share. */
        [[nodiscard]] InterestQuery Cut() const noexcept {
            return cut_;
        }

        /** @brief Reserved work. @return Per-lane maxima valid only for this cut. */
        [[nodiscard]] ReplicationWorkLimits Limits() const noexcept {
            return limits_;
        }

        /** @brief Pinned settings. @return Project settings fingerprint used to issue this share. */
        [[nodiscard]] NetworkProjectSettingsFingerprint Settings() const noexcept {
            return settings_;
        }

    private:
        friend class ReplicationWorldBudget;
        InterestQuery cut_;
        ReplicationWorkLimits limits_;
        NetworkProjectSettingsFingerprint settings_;
    };

    /** @brief Unique authority for one world and scheduling generation.
     *
     * Reserve once per committed tick before dispatch. The host enforces interest and capture
     * ceilings and passes each scheduling share to its single recipient ledger. Replace the
     * authority at a tick boundary after travel, profile replacement or recipient identity reuse.
     * Omitted peers lose their credit. No unused work carries across ticks, only capped fairness credit.
     */
    class ReplicationWorldBudget final {
    public:
        /** @brief Allocate bounded scratch once at activation.
         * @param settings Validated immutable project policy.
         * @param session Exact world session.
         * @param authority Authority epoch for all recipients.
         * @param generation Nonzero scheduling generation.
         * @param capacity Admitted maximum peers, at most the project connection limit.
         * @return Exclusive ledger or typed identity, budget or capacity error. */
        [[nodiscard]] static Result<ReplicationWorldBudget> Create(const NetworkProjectSettings &settings, NetworkSessionGeneration session,
                                                                   ReplicationAuthorityEpoch authority, std::uint64_t generation,
                                                                   std::size_t capacity);

        ReplicationWorldBudget(const ReplicationWorldBudget &) = delete;
        ReplicationWorldBudget &operator=(const ReplicationWorldBudget &) = delete;
        ReplicationWorldBudget(ReplicationWorldBudget &&) noexcept;
        ReplicationWorldBudget &operator=(ReplicationWorldBudget &&) = delete;
        ~ReplicationWorldBudget();

        /** @brief Share the world's limits with bounded deficit and rotating residual allocation.
         * @param demands Nonempty current cohort, one per recipient in any order, all at the same tick.
         * @param output Caller storage. On success the prefix is ordered by recipient ID. Failure leaves it unchanged.
         * @return Total reservations. Invalid, stale or oversized cuts do not consume credit or advance the tick. */
        [[nodiscard]] Result<ReplicationWorkLimits> Reserve(std::span<const ReplicationPeerDemand> demands,
                                                            std::span<ReplicationWorkShare> output);

    private:
        struct Impl;
        explicit ReplicationWorldBudget(std::unique_ptr<Impl> state) noexcept;
        std::unique_ptr<Impl> state_;
    };
}  // namespace Horo::Network
