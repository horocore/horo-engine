#pragma once

/**
 * @file ReplicationScheduler.h
 * @brief Deterministic authority scheduling for one recipient and profile generation.
 */

#include "Horo/Network/NetworkDebugger.h"
#include "Horo/Network/ReplicationInterest.h"

#include <memory>
#include <optional>
#include <vector>

namespace Horo::Network {
    class ReplicationWorkShare;

    /** @brief Required replication lifecycle always precedes replaceable state. Transport control remains separately reserved. */
    enum class ReplicationTraffic : std::uint8_t {
        Control,
        Spawn,
        State,
        Cosmetic
    };

    /** @brief Host reservation for one recipient, after subtracting other traffic and sharing the world work budget. */
    struct ReplicationAllowance final {
        std::uint32_t messages{};
        std::uint64_t bytes{};
        std::uint32_t fields{};
        std::uint64_t workMicros{};
        bool operator==(const ReplicationAllowance &) const noexcept = default;
    };

    /** @brief Positive relative byte shares for two competing replaceable classes on a single recipient. */
    struct ReplicationClassWeights final {
        std::uint16_t state{};
        std::uint16_t cosmetic{};
    };

    /** @brief One authorized, relevant, coalesced object record. Costs are hard upper bounds for the encoder. */
    struct ReplicationCandidate final {
        NetworkObjectId object;
        ReplicationTraffic traffic{};
        std::uint64_t eligibleSince{}; /**< First continuous eligible tick, reset on delivery or revocation. */
        std::uint8_t priority{};       /**< Larger values win among equally aged records. */
        std::uint8_t relevance{};
        std::uint64_t bytes{};
        std::uint32_t fields{};
        std::uint64_t workMicros{};
    };

    /** @brief Oversized records require resync or different packaging. Deferred records remain pending at the source. */
    enum class ReplicationSelection : std::uint8_t {
        Deferred,
        Selected,
        Oversized
    };

    /** @brief Strongest host action for this cut. Disconnect retires the ledger after required work cannot progress. */
    enum class ReplicationRecovery : std::uint8_t {
        None,
        Coalesce,
        Resync,
        Disconnect
    };

    /** @brief One decision in deterministic dispatch order. */
    struct ReplicationDecision final {
        NetworkObjectId object;
        std::size_t sourceIndex{};
        ReplicationSelection status{};
        std::uint32_t age{}; /**< Continuous eligibility in ticks, capped at the configured service deadline. */
        ReplicationRecovery recovery{};
        InterestQuery cut{};           /**< Exact scheduling scope and tick. A selection cannot be reused across cuts. */
        std::uint32_t dispatchOrder{}; /**< Zero-based decision order within this cut, including deferrals. */
        NetworkBudgetOutcome reason{}; /**< First binding limit or selection, before transport handoff. */
        ReplicationTraffic traffic{};  /**< Scheduled class. Only state-bearing handoffs can satisfy a pending state update. */
        std::uint64_t eligibleSince{}; /**< Exact first eligible tick, retained even after age saturates. */
    };

    /** @brief Accepted cost and bounded overload evidence for one committed cut. */
    struct ReplicationSchedule final {
        std::uint32_t selected{};
        std::uint32_t deferred{};
        std::uint32_t oversized{};
        std::uint64_t bytes{};
        std::uint32_t fields{};
        std::uint64_t workMicros{};
        std::uint64_t tokensRemaining{};
        std::uint32_t missedDeadlines{}; /**< Still unserved at the deadline, including unserviceable records. */
        ReplicationRecovery recovery{};
        std::int64_t cosmeticDeficit{}; /**< Positive favors cosmetic, negative favors state. Zero outside weighted contention. */
    };

    /** @brief Owner-lane ledger. Recreate on reconnect, scene replacement or profile revision. No payloads are retained. */
    class ReplicationScheduler final {
    public:
        /**
         * @brief Open one recipient ledger, initially funded up to the project burst limit.
         * @param settings Validated immutable settings.
         * @param first First admitted world and recipient cut.
         * @param allowance Negotiated per-tick caps, clamped to project limits.
         * @param weights Optional host policy. Both shares must be positive. Absent selects strict class priority with age promotion.
         * Required records precede both classes. Overdue heads precede younger work. Otherwise the class behind its weighted
         * byte share goes first, with state winning exact ties. The signed balance is state bytes times cosmetic weight
         * minus cosmetic bytes times state weight. Each side caps at one byte allowance times the opposite weight.
         * No credit accrues over skipped ticks. A cut without both replaceable classes clears the balance.
         * @return Fresh ledger or a typed invalid budget error.
         */
        [[nodiscard]] static Result<ReplicationScheduler> Create(const NetworkProjectSettings &settings, InterestQuery first,
                                                                 ReplicationAllowance allowance,
                                                                 std::optional<ReplicationClassWeights> weights = std::nullopt);
        ReplicationScheduler(const ReplicationScheduler &) = delete;
        ReplicationScheduler &operator=(const ReplicationScheduler &) = delete;
        ReplicationScheduler(ReplicationScheduler &&other) noexcept;
        ReplicationScheduler &operator=(ReplicationScheduler &&) = delete;

        /**
         * @brief Reserve once per increasing tick. Input validation precedes any debit or output mutation.
         * @param cut Exact pinned peer, session, generation and committed tick.
         * @param records Authorized records in strictly increasing slot order, one generation per slot.
         * @param output One decision per input bound to this cut. Only selected records may proceed to encoding.
         * @param probe Optional owner-thread selection. Collection failure never changes the decision.
         * @return Aggregate charges, or a stale cut, malformed input or capacity failure.
         */
        [[nodiscard]] Result<ReplicationSchedule> Schedule(InterestQuery cut, std::span<const ReplicationCandidate> records,
                                                           std::span<ReplicationDecision> output,
                                                           const NetworkObjectProbe *probe = nullptr);

        /**
         * @brief Apply one world reservation in addition to negotiated peer caps without resetting accumulated tokens or debt.
         * @param cut Exact committed recipient tick, checked against both the ledger and the reservation.
         * @param share World allocation for the same project settings and cut.
         * @param records Authorized records in strictly increasing slot order.
         * @param output One decision per input. A temporary work shortfall defers otherwise serviceable records.
         * @param probe Optional owner-thread selection.
         * @return Aggregate charges or typed rejection before ledger mutation.
         */
        [[nodiscard]] Result<ReplicationSchedule> ScheduleReserved(InterestQuery cut, const ReplicationWorkShare &share,
                                                                   std::span<const ReplicationCandidate> records,
                                                                   std::span<ReplicationDecision> output,
                                                                   const NetworkObjectProbe *probe = nullptr);

    private:
        /** @brief Check ledger lifetime and monotonic tick before charging any work. */
        [[nodiscard]] bool AcceptsCut(InterestQuery cut) const noexcept;
        Result<ReplicationSchedule> Select(InterestQuery cut, std::span<const ReplicationCandidate> records,
                                           std::span<ReplicationDecision> output, const NetworkObjectProbe *probe,
                                           std::uint64_t workMicros);
        NetworkProjectSettingsFingerprint settings_;
        ReplicationScheduler(const NetworkProjectProfileV1 &profile, InterestQuery first, ReplicationAllowance allowance) noexcept;
        void Accrue(std::uint64_t elapsed) noexcept;
        NetworkProjectProfileV1 profile_;
        InterestQuery cut_;
        ReplicationAllowance allowance_;
        std::optional<ReplicationClassWeights> weights_;
        std::int64_t cosmeticDeficit_{};
        std::uint64_t tokens_{};
        std::uint64_t remainder_{};
        bool started_{};
        bool retired_{};
    };

    /** @brief Optional live evidence for suppressing unchanged, replaceable full snapshots between periodic refreshes.
     * @details Supply the exact current role and simulation cut. Advance the semantic revision on any change to the
     * recipient's visible state. Neither a capture attempt nor the committed tick itself is a dirty revision.
     * Required reliable work must use its own delivery lane.
     */
    struct ReplicationUpdateActivity final {
        NetworkObjectId object;
        ReplicationRoleRevision role;
        std::uint64_t committedTick{};
        std::uint64_t publicationRevision{};
        NetworkTickCount refreshInterval; /**< Positive and no greater than the project's starvation bound. */
    };

    /** @brief Last accepted full-state cut, including all deferrals and service deadline misses. */
    struct ReplicationUpdateReport final {
        InterestQuery cut;
        ReplicationSchedule schedule;
        std::uint32_t quiet{};               /**< Unchanged records omitted from this scheduling cut. */
        std::uint32_t woken{};               /**< Newly eligible dirty records after a prior handoff. */
        std::uint32_t refreshes{};           /**< Unchanged records becoming eligible again without remote confirmation. */
        std::uint32_t intervalChanges{};     /**< Changes to the refresh interval on a continuous watch. */
        std::uint32_t overdueHandoffs{};     /**< Still eligible past the deadline without confirmation of the preceding selection. */
        NetworkObjectId oldestUnconfirmed{}; /**< Oldest such occurrence, or invalid when all handoffs are current. */

        /** @brief Include overdue local handoffs in the recovery policy. @return Required response for the full-state lane. */
        [[nodiscard]] ReplicationRecovery Recovery() const noexcept {
            if (overdueHandoffs && schedule.recovery < ReplicationRecovery::Resync)
                return ReplicationRecovery::Resync;
            return schedule.recovery;
        }
    };

    /** @brief Optional owner-thread observation of one oldest deferral per admitted cut. */
    struct ReplicationUpdateProbe final {
        std::shared_ptr<NetworkDebugger> debugger; /**< Retains the producer through synchronous capture. */
        NetworkDiagnosticSource source;            /**< Exact activation. Stale evidence is discarded by the producer. */
    };

    /** @brief One recipient's continuous full-state transmission history. Owned by the binding, never by gameplay. */
    class ReplicationUpdateWindow final {
    public:
        /**
         * @brief Debit the lane and coalesce public full updates without retaining encoded data.
         * @param settings Immutable admitted project profile.
         * @param cut Exact world, recipient, descriptor generation and committed simulation tick.
         * @param allowance Fixed per-connection allocation after control and lifecycle reservations.
         * @param eligible Authorized records sorted by slot. Eligibility age is maintained here.
         * @param probe Optional bounded observation. A rejected or repeated cut produces no observation.
         * @param activity Empty for the ordinary per-tick route. Otherwise one current watch for each eligible row in order.
         * Suppression starts only after local handoff. A change or refresh deadline reopens eligibility until the next handoff.
         * @return Selected input indices in canonical object order. Repeating a commit produces no work.
         */
        [[nodiscard]] Result<std::vector<std::size_t>> Select(const NetworkProjectSettings &settings, InterestQuery cut,
                                                              ReplicationAllowance allowance,
                                                              std::span<const ReplicationCandidate> eligible,
                                                              const ReplicationUpdateProbe &probe = {},
                                                              std::span<const ReplicationUpdateActivity> activity = {});

        /** @brief Scheduling reservations and outstanding local handoffs. @return Last accepted cut or a zero tick before first admission.
         */
        [[nodiscard]] ReplicationUpdateReport LastReport() const noexcept {
            return report_;
        }

        /** @brief Reset age only for an exact, selected update accepted by the transport.
         * @param tick Committed tick of the emitted full state.
         * @param object Occurrence whose frame was accepted.
         * @return True only for the first matching handoff. */
        [[nodiscard]] bool Confirm(std::uint64_t tick, NetworkObjectId object) noexcept;

        /** @brief Remove one revoked projection's age without restoring any connection tokens.
         * @param object Occurrence whose previous ownership grant has ended. */
        void Revoke(NetworkObjectId object) noexcept;

    private:
        NetworkProjectSettingsFingerprint settings_;
        ReplicationUpdateReport report_{};
        ReplicationAllowance allowance_;
        std::unique_ptr<ReplicationScheduler> scheduler_;

        struct Pending final {
            NetworkObjectId object;
            std::uint64_t since{};
            std::uint64_t lastHandoff{};
            ReplicationRoleRevision role{};
            std::uint64_t revision{};
            NetworkTickCount interval{};
            bool selected{};

            /** @brief Count prior reservations still awaiting local acceptance beyond the service deadline. */
            void ObserveHandoff(ReplicationUpdateReport &report, std::uint32_t deadline, std::uint64_t &oldestSince) const noexcept;

            /** @brief Prepare a detached row for the next cut. A zero age origin excludes a quiet record. */
            [[nodiscard]] bool Advance(const ReplicationUpdateActivity &activity, ReplicationUpdateReport &report) noexcept;
        };

        std::vector<Pending> pending_;
    };
}  // namespace Horo::Network
