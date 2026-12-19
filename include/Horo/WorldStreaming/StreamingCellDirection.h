#pragma once

/**
 * @file StreamingCellDirection.h
 * @brief Revisioned demand reversal and owned asynchronous retirement for one cell operation.
 */

#include "Horo/WorldStreaming/StreamingCellActivation.h"
#include "Horo/WorldStreaming/StreamingDesiredState.h"

#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Horo::WorldStreaming {
    class StreamingFeatureBudgetReservations;
    class StreamingFeatureBudgetPlan;

    namespace Detail {
        /** @brief Distinct identity for an authority-issued effective-demand revision. */
        struct StreamingCellDemandRevisionTag;
    }  // namespace Detail

    /** @brief Non-zero effective-demand revision; the authority never wraps or reuses revisions. */
    using StreamingCellDemandRevision =
        Foundation::Detail::NonZeroId64<Detail::StreamingCellDemandRevisionTag, WorldStreamingErrors::IdentityInvalid>;

    /** @brief Exact evidence that one started participant no longer retains attempt resources or readers. */
    struct StreamingCellRetirementAcknowledgement final {
        StreamingCellActivationRequirement participant;
        StreamingCellOperationHandle operation;
    };

    /**
     * @brief Owned retirement adapter for one asset, Scene, provider, job, or lease participant.
     * @details This is a receipt/controller for an already composed attempt, not another feature-provider hierarchy.
     *          Identity and revision are immutable. All calls run on StreamingAuthorityRole and must be bounded and non-blocking;
     *          adapters enqueue native-affinity work. Domain owners retain in-flight resources until real retirement, including on
     *          adapter destruction. The host supplies the validated dependency order and keeps domain services alive through drain.
     */
    class IStreamingCellRetirementParticipant {
    public:
        /** @brief Releases the adapter; domain owners still retain any in-flight work until acknowledged retirement. */
        virtual ~IStreamingCellRetirementParticipant() = default;
        /** @brief Returns immutable participant identity/revision. @return Exact attempt binding. */
        [[nodiscard]] virtual StreamingCellActivationRequirement Requirement() const noexcept = 0;
        /** @brief Returns immutable attempt fence. @return Exact operation identity. */
        [[nodiscard]] virtual StreamingCellOperationHandle Operation() const noexcept = 0;
        /** @brief Returns a positive immutable upper bound for one cleanup step. @return Nanoseconds for BeginRetirement plus
         *          one PollRetirement and, on acknowledgement, adapter destruction and scheduler finalization. Heavy cleanup must be
         * resumable inside PollRetirement or asynchronously scheduled on its native owner, never deferred to the adapter destructor. */
        [[nodiscard]] virtual std::uint64_t MaximumRetirementNanoseconds() const noexcept = 0;
        /** @brief Revokes new access and publication immediately; does not claim cleanup. */
        virtual void RevokeAccess() noexcept = 0;
        /** @brief Starts idempotent asynchronous cleanup once its dependency predecessors have retired. */
        virtual void BeginRetirement() noexcept = 0;
        /**
         * @brief Polls actual resource retirement without waiting.
         * @return Empty while pending, exact acknowledgement after all jobs/readers/resources retire, or a preserved domain error.
         * @details An error is diagnostic only; it never proves retirement. A later poll may retry observation.
         */
        [[nodiscard]] virtual Result<std::optional<StreamingCellRetirementAcknowledgement>> PollRetirement() = 0;
    };

    /** @brief Bounded, exact construction facts for one admitted direction owner. */
    struct StreamingCellDirectionConfig final {
        StreamingCellOperation operation; /**< Queued operation; normal target cannot change within this identity. */
        StreamingCellDemandRevision revision;
        StreamingDesiredResidency desired{};
        std::size_t maximumParticipants{}; /**< Mandatory positive ceiling, at most 1024. */
        std::uint64_t capacityUnits{};     /**< Required scheduler charge. */
    };

    /**
     * @brief Unique owner that fences publication and drains every participant on demand reversal.
     * @details The borrowed scheduler or aggregate authority must outlive this owner and must not move or mutate this owner's
     *          reservation externally. Aggregate users use the aggregate overload, never independently admit again.
     *          The host must drain interrupted work or transfer this owner before destruction; dropping it is not an acknowledgement.
     *          Successful participant ownership must transfer to the resident/active owner. No new residency authority is introduced.
     */
    class StreamingCellDirectionOwner final {
    public:
        StreamingCellDirectionOwner(const StreamingCellDirectionOwner &) = delete;
        StreamingCellDirectionOwner &operator=(const StreamingCellDirectionOwner &) = delete;
        /** @brief Transfers the unique reservation and participant lifetime. @param other Owner to transfer. */
        StreamingCellDirectionOwner(StreamingCellDirectionOwner &&other) noexcept;
        StreamingCellDirectionOwner &operator=(StreamingCellDirectionOwner &&) = delete;

        /**
         * @brief Validates the complete participant set before atomically admitting the operation.
         * @param scheduler Authority-owned scheduler borrowed through terminal release.
         * @param config Exact queued operation, initial demand revision and mandatory limits.
         * @param participants Complete set in validated retirement dependency order; consumed only on success.
         * @pre Controllers are composed before admission. Domain work starts only after successful admission and its matching forward
         *      stage boundary; a controller with no started work acknowledges retirement without inventing resources.
         * @return Unique admitted owner or typed invalid, unsupported, stale, conflict, capacity or lifecycle failure.
         * @post Failure preserves participant ownership and scheduler charges.
         */
        [[nodiscard]] static Result<StreamingCellDirectionOwner> Create(
            StreamingSchedulerAdmissionLedger &scheduler, const StreamingCellDirectionConfig &config,
            std::vector<std::unique_ptr<IStreamingCellRetirementParticipant>> &participants);

        /** @brief Atomically admits one direction operation and its peaks through the sole aggregate authority.
         * @param budgets Authority borrowed until terminal release; must not move while this owner is retained.
         * @param config Exact queued operation, demand revision and mandatory ceilings.
         * @param peak Complete feature peaks required before work starts.
         * @param currentAttempt Current canonical cell fence supplied independently by the partition authority.
         * @param participants Complete retirement order; consumed only on successful admission.
         * @return Unique owner or typed failure preserving participants and both ledgers.
         * @details All lifecycle mutation and release route through budgets. Completion releases unrealized peaks only;
         * shared allocations remain charged through final consumer release and actual cache retirement acknowledgement.
         */
        [[nodiscard]] static Result<StreamingCellDirectionOwner> Create(
            StreamingFeatureBudgetReservations &budgets, const StreamingCellDirectionConfig &config, const StreamingFeatureBudgetPlan &peak,
            const StreamingFence &currentAttempt, std::vector<std::unique_ptr<IStreamingCellRetirementParticipant>> &participants);

        /**
         * @brief Applies a strictly newer effective demand at an owner stage boundary.
         * @param expected Exact operation/fence. @param revision Exact currently retained demand revision.
         * @param successor Strictly greater authority-issued revision. @param desired Supported new effective residency.
         * @return Success or typed stale, invalid, unsupported or lifecycle failure without mutation.
         * @details Load-to-Unloaded and Activate-to-Loaded/Unloaded revoke publication and enter retirement. Returning demand while
         *          Retiring records intent only: cleanup never reverses and a fresh generation must be admitted after acknowledgement.
         */
        [[nodiscard]] Result<void> UpdateDemand(const StreamingCellOperationHandle &expected, StreamingCellDemandRevision revision,
                                                StreamingCellDemandRevision successor, StreamingDesiredResidency desired);
        /**
         * @brief Applies forward progress from an exact current operation snapshot.
         * @param expected Exact current handle, phase, kind and outcome. @param transition BeginPreparation, BeginActivation,
         *          BeginRetirement or Load Complete; interruption and retirement acknowledgement use the dedicated methods.
         * @return Canonical successor or typed stale/unsupported/transition failure. Late completions cannot publish after reversal.
         */
        [[nodiscard]] Result<StreamingCellOperation> Advance(const StreamingCellOperation &expected,
                                                             StreamingCellOperationTransition transition);
        /**
         * @brief Stage the Scene and feature providers of the admitted composition before publishing a cell.
         * @param composition Authority whose scheduler owns the attempt and keeps service replacement fenced.
         * @param owner Mounted partition lifetime captured during preparation.
         * @param revision Captured service composition revision. @param activation Unique transaction identity.
         * @param required Complete Scene and required feature bindings, excluding retirement-only readers.
         * @param receipts Owned prepared resources. Every rejection rolls them back.
         * @return A transaction for CommitActivation or a typed lifecycle, binding or admission error.
         */
        [[nodiscard]] Result<StreamingCellActivationTransaction> PrepareActivation(
            const WorldStreamingRuntimeComposition &composition, const StreamingRuntimeOwnerToken &owner,
            StreamingRuntimeCompositionRevision revision, StreamingCellActivationId activation,
            std::span<const StreamingCellActivationRequirement> required,
            std::vector<std::unique_ptr<IStreamingCellActivationReceipt>> receipts);

        /**
         * @brief Publishes an activation using the current canonical snapshot, then completes the operation once.
         * @param transaction Complete prepared activation receipts, each backed by a matching retirement participant. @param point Current
         * host safe point.
         * @param budget Unique shared owner-frame budget. @param elapsedNanoseconds Monotonic elapsed owner-service time.
         * @return Success or the preserved activation/scheduler error. Frame deferral retains the attempt and its scheduler charge;
         *          interrupted attempts revoke/transfer prepared resources to retirement.
         * @details Aggregate finalization is admitted before receipt publication and consumes one revision for terminal plus release.
         *          Reentrant owner/aggregate mutations are rejected through commit and rollback; both owners must remain stationary.
         */
        [[nodiscard]] Result<void> CommitActivation(StreamingCellActivationTransaction &transaction,
                                                    StreamingCellActivationCommitPoint point, StreamingOwnerFrameBudget &budget,
                                                    std::uint64_t elapsedNanoseconds);
        /**
         * @brief Closes further demand updates and requests cancellation, failure, replacement or shutdown.
         * @param expected Exact operation/fence. @param reason Cancel, Fail, Replace or Shutdown.
         * @return Success or typed invalid/stale/unsupported failure. Repeats retain the first retirement disposition.
         */
        [[nodiscard]] Result<void> Interrupt(const StreamingCellOperationHandle &expected, StreamingCellOperationTransition reason);
        /**
         * @brief Polls retirement in the host-validated dependency order and releases the exact scheduler charge only after all ack.
         * @param budget Unique shared budget also used by activation and every other retiring attempt.
         * @param elapsedNanoseconds Monotonic elapsed owner-service time sampled immediately before this call.
         * @return Current operation snapshot or a preserved poll/stale acknowledgement error; errors retain every pending owner/charge.
         * @details Starts at most one bounded participant step per call. Pending/error steps consume their charge; frame deferral
         *          invokes no callbacks. Acknowledged adapters are destroyed inside that step, so finalization does not batch destruction.
         *          Dependency order, partial progress and reservations survive subsequent frames, moves, cancellation and shutdown.
         */
        [[nodiscard]] Result<StreamingCellOperation> PollRetirement(StreamingOwnerFrameBudget &budget, std::uint64_t elapsedNanoseconds);
        /**
         * @brief Transfers successful resources to their resident/active owner.
         * @return Complete participant ownership, or typed lifecycle failure before successful terminal completion.
         */
        [[nodiscard]] Result<std::vector<std::unique_ptr<IStreamingCellRetirementParticipant>>> TakeSucceededParticipants();
        /**
         * @brief Consumes the immutable terminal result exactly once after scheduler release.
         * @return Terminal operation, or typed lifecycle failure while pending or after consumption.
         */
        [[nodiscard]] Result<StreamingCellOperation> TakeTerminalResult();
        /** @brief Returns the canonical snapshot last accepted by the scheduler. @return Owned current operation view. */
        [[nodiscard]] const StreamingCellOperation &Operation() const noexcept;
        /** @brief Returns the latest accepted demand revision. @return Exact demand revision. */
        [[nodiscard]] StreamingCellDemandRevision Revision() const noexcept;
        /** @brief Returns retained demand. @return Effective residency, independent of cleanup disposition. */
        [[nodiscard]] StreamingDesiredResidency Desired() const noexcept;
        /** @brief Reports demand requiring fresh admission after completed reversal. @return True only after interrupted retirement. */
        [[nodiscard]] bool RequiresFreshAttempt() const noexcept;

    private:
        StreamingCellDirectionOwner(StreamingSchedulerAdmissionLedger *scheduler, StreamingFeatureBudgetReservations *budgets,
                                    StreamingCellOperation operation, StreamingSchedulerReservation reservation,
                                    const StreamingCellDirectionConfig &config,
                                    std::vector<std::unique_ptr<IStreamingCellRetirementParticipant>> participants,
                                    std::vector<StreamingCellActivationRequirement> requirements) noexcept;
        /** @brief Inspects the selected scheduler without exposing mutable aggregate children. */
        [[nodiscard]] const StreamingSchedulerAdmissionLedger *Scheduler() const noexcept;
        /** @brief Routes mutation through the sole selected reservation authority. */
        [[nodiscard]] Result<StreamingCellOperation> AdvanceReservation(StreamingCellOperationTransition transition);
        /** @brief Retains the first cleanup disposition and fences publication before adapter calls. */
        [[nodiscard]] Result<void> BeginInterruption(StreamingCellOperationTransition reason);
        /** @brief Revokes every participant before ordered cleanup begins. */
        void RevokeParticipants() noexcept;
        /** @brief Poll at most one retirement adapter. Success with false leaves the dependency barrier pending. */
        [[nodiscard]] Result<bool> PollNextParticipant(StreamingOwnerFrameBudget &budget, std::uint64_t elapsedNanoseconds);
        /** @brief Releases canonical terminal capacity exactly once. @return Success or the scheduler error. */
        [[nodiscard]] Result<void> ReleaseTerminal();
        /** @brief Excludes aggregate mutation during a rejected activation's receipt rollback without consuming a revision. */
        void RollbackActivation(StreamingCellActivationTransaction &transaction) noexcept;

        StreamingSchedulerAdmissionLedger *scheduler_{};
        StreamingFeatureBudgetReservations *budgets_{};
        StreamingCellOperation operation_;
        std::optional<StreamingSchedulerReservation> reservation_;
        StreamingCellDemandRevision revision_;
        StreamingDesiredResidency desired_{};
        std::vector<std::unique_ptr<IStreamingCellRetirementParticipant>> participants_;
        std::vector<StreamingCellActivationRequirement> requirements_; /**< Admission bindings in retirement order. */
        std::size_t nextRetirement_{};
        bool retirementStarted_{};
        bool demandClosed_{};
        bool terminalConsumed_{};
        bool participantsConsumed_{};
        bool committing_{}; /**< Authority-thread-only callback exclusion; never a second operation authority. */
    };
}  // namespace Horo::WorldStreaming
