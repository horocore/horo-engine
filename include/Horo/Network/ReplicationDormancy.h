#pragma once

/**
 * @file ReplicationDormancy.h
 * @brief Bounded per-recipient wake and update eligibility for committed replica state.
 */

#include "Horo/Network/ReplicationScheduler.h"

#include <optional>

namespace Horo::Network {
    /** @brief Minimum send separations and quiet period in network ticks, independent of display frequency. */
    struct ReplicationDormancyPolicy final {
        NetworkTickCount activeInterval;  /**< Nearby objects and the autonomous owner's own objects. */
        NetworkTickCount distantInterval; /**< At least activeInterval, at most the profile starvation bound. */
        NetworkTickCount sleepAfter;      /**< Quiet ticks after the last accepted send before suspending capture. */
    };

    /** @brief Recipient routing result after access, spatial hysteresis and interest transitions. */
    enum class ReplicationProximity : std::uint8_t {
        Irrelevant,
        Near,
        Distant
    };

    /** @brief Cheap owner-supplied dirty evidence. No component data or baseline pins are retained. */
    struct ReplicationActivity final {
        ReplicationRoleBinding authority;     /**< Exact published authority role and autonomous owner. */
        std::uint64_t descriptorGeneration{}; /**< Monotonic negotiated schema generation. */
        std::uint64_t publicationRevision{};  /**< Positive semantic revision, increasing on each visible change. */
        ReplicationProximity proximity{};
        bool required{}; /**< A changed field requires prompt delivery, even under reduced update frequency. */

        bool operator==(const ReplicationActivity &) const noexcept = default;
    };

    /** @brief Observable cadence. Dormant objects retain only the dirty and lifecycle watch. */
    enum class ReplicationFrequency : std::uint8_t {
        Irrelevant,
        Active,
        Reduced,
        Dormant
    };

    /** @brief Edge-triggered wake evidence suitable for aggregation without per-object logging. */
    enum class ReplicationWake : std::uint8_t {
        None,
        Entry,
        Ownership,
        Descriptor,
        Required,
        Changed
    };

    /** @brief Routing evidence only. A successful evaluation does not reserve bandwidth or authorize fields. */
    struct ReplicationDormancyDecision final {
        ReplicationFrequency previous{};
        ReplicationFrequency frequency{};
        ReplicationWake wake{};
        std::optional<std::uint64_t> eligibleSince; /**< Submit a ReplicationCandidate with this age only when present. */
        bool required{};                            /**< Preserve required delivery until the queue owns the complete current projection. */
        bool fullState{};                           /**< A previous baseline is unusable, even if the current field values are unchanged. */
    };

    /**
     * @brief Single owner-lane ledger for one object and one recipient. No polling of Scene or Gameplay state.
     *
     * Evaluate cheap activity evidence even while dormant. Capture and encode only eligible state, preserving
     * the scheduler's normal budgets and field permissions. The host retains dirty fields until successful
     * queue handoff, including earlier required changes in any coalesced projection. Control, spawn, despawn
     * and permission revocation bypass this optional state cadence. Retire on Scene or profile replacement,
     * disconnect or despawn. The host bounds the number of ledgers by its recipient and object limits.
     */
    class ReplicationDormancy final {
    public:
        /**
         * @brief Pins one recipient and exact object occurrence.
         * @param settings Validated network project profile.
         * @param first First eligible world cut.
         * @param object Active occurrence under the current authority.
         * @param policy Finite host intervals.
         * @return Fresh ledger or a typed scope or budget failure.
         */
        [[nodiscard]] static Result<ReplicationDormancy> Create(const NetworkProjectSettings &settings, InterestQuery first,
                                                                NetworkObjectId object, ReplicationDormancyPolicy policy);

        ReplicationDormancy(const ReplicationDormancy &) = delete;
        ReplicationDormancy &operator=(const ReplicationDormancy &) = delete;
        ReplicationDormancy(ReplicationDormancy &&other) noexcept;
        ReplicationDormancy &operator=(ReplicationDormancy &&) = delete;

        /**
         * @brief Advances once per increasing tick, retaining continuous eligibility across deferral and coalescing.
         * @param cut Exact current world generation and recipient.
         * @param activity Published role, descriptor, relevance and dirtiness at this cut.
         * @return Transition and eligibility evidence or typed rejection without mutation.
         */
        [[nodiscard]] Result<ReplicationDormancyDecision> Evaluate(InterestQuery cut, const ReplicationActivity &activity);

        /**
         * @brief Retires a pending projection only after the selected send has entered its required delivery queue.
         * @param cut Same tick and scope as the last evaluation.
         * @param activity Exact current publication, revalidated at the send boundary.
         * @param decision Selected State or Spawn carrying the current projection for this exact object, recipient and cut.
         * @return Success once, or a stale, unselected or unrelated delivery rejection retaining all pending evidence.
         */
        [[nodiscard]] Result<void> CommitSent(InterestQuery cut, const ReplicationActivity &activity, const ReplicationDecision &decision);

        /** @brief Permanently invalidates outstanding decisions and rejects further work. */
        void Shutdown() noexcept;

    private:
        ReplicationDormancy(InterestQuery first, NetworkObjectId object, ReplicationDormancyPolicy policy) noexcept;
        [[nodiscard]] bool Current(InterestQuery cut, const ReplicationActivity &activity) const noexcept;
        [[nodiscard]] ReplicationWake WakeReason(const ReplicationActivity &activity) const noexcept;

        void UpdateEligible(const ReplicationActivity &activity, std::uint64_t tick) noexcept;

        InterestQuery cut_;
        ReplicationDormancyPolicy policy_;
        ReplicationActivity last_;
        ReplicationDormancyDecision state_;
        std::uint64_t sentTick_{};
        bool pending_{};
    };
}  // namespace Horo::Network
