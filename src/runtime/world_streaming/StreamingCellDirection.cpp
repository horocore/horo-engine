#include "Horo/WorldStreaming/StreamingCellDirection.h"

#include "Horo/WorldStreaming/StreamingFeatureBudgetReservations.h"
#include "WorldStreamingInternal.h"

#include <algorithm>
#include <new>
#include <utility>

namespace Horo::WorldStreaming {
    namespace {
        /** @brief Keeps owner callback exclusion scoped across success, typed failure and exception unwinding. */
        class CommitScope final {
        public:
            explicit CommitScope(bool &committing) noexcept : committing_(committing), previous_(std::exchange(committing, true)) {}

            ~CommitScope() {
                committing_ = previous_;
            }

            CommitScope(const CommitScope &) = delete;
            CommitScope &operator=(const CommitScope &) = delete;

        private:
            bool &committing_;
            bool previous_;
        };

        /** @brief Checks supported effective residency without selecting a fallback. */
        [[nodiscard]] bool IsKnown(const StreamingDesiredResidency desired) noexcept {
            return desired <= StreamingDesiredResidency::Activated;
        }

        /** @brief Compares complete canonical phase evidence, including the immutable terminal disposition. */
        [[nodiscard]] bool Matches(const StreamingCellOperation &left, const StreamingCellOperation &right) noexcept {
            return left.Handle() == right.Handle() && left.Kind() == right.Kind() && left.State() == right.State() &&
                   left.Outcome() == right.Outcome();
        }

        /** @brief Checks that the adapter still owns the provider revision and operation admitted for this attempt. */
        [[nodiscard]] bool MatchesBinding(const IStreamingCellRetirementParticipant &participant,
                                          const StreamingCellActivationRequirement &requirement,
                                          const StreamingCellOperationHandle &operation) noexcept {
            return participant.Requirement() == requirement && participant.Operation() == operation;
        }

        /** @brief Checks whether the unchanged operation target can satisfy the new demand. */
        [[nodiscard]] bool Reverses(const StreamingCellOperationKind kind, const StreamingDesiredResidency desired) noexcept {
            return (kind == StreamingCellOperationKind::Load && desired == StreamingDesiredResidency::Unloaded) ||
                   (kind == StreamingCellOperationKind::Activate && desired != StreamingDesiredResidency::Activated);
        }

        using Requirements = std::vector<StreamingCellActivationRequirement>;

        /** @brief Requires every lease to retain its original binding before publishing a load or activation. */
        [[nodiscard]] bool BindingsCurrent(const std::vector<std::unique_ptr<IStreamingCellRetirementParticipant>> &participants,
                                           const Requirements &requirements, const StreamingCellOperationHandle &operation) noexcept {
            return std::ranges::equal(participants, requirements, [&](const auto &participant, const auto &requirement) {
                return participant && MatchesBinding(*participant, requirement, operation);
            });
        }

        /** @brief Each publisher must have an exact retirement binding. Readers may also hold non-publishing leases. */
        [[nodiscard]] bool PublishersOwned(const Requirements &leases,
                                           const std::span<const StreamingCellActivationRequirement> publishers) noexcept {
            if (publishers.size() > leases.size())
                return false;
            // Unique leases retain dependency order. Only the transaction is sorted by service identity.
            const auto matches = std::ranges::count_if(leases, [publishers](const auto &lease) {
                return std::ranges::binary_search(publishers, lease);
            });
            return static_cast<std::size_t>(matches) == publishers.size();
        }

        [[nodiscard]] bool MatchesComposition(const WorldStreamingRuntimeComposition &composition, const StreamingRuntimeOwnerToken &owner,
                                              StreamingRuntimeCompositionRevision revision, const StreamingFence &fence) noexcept {
            return composition.Owner() == owner && composition.Revision() == revision && owner.partition == fence.partition &&
                   owner.epoch == fence.epoch;
        }

        [[nodiscard]] bool ProvidersCurrent(const WorldStreamingRuntimeComposition &composition,
                                            std::span<const StreamingCellActivationRequirement> publishers) {
            bool scene = false;
            for (const auto &publisher : publishers) {
                const auto service = composition.Resolve(publisher.participant);
                if (service.HasError() || service.Value().revision != publisher.revision)
                    return false;
                if (service.Value().role == StreamingRuntimeServiceRole::SceneRuntime)
                    scene = true;
                else if (service.Value().role != StreamingRuntimeServiceRole::FeatureAdapter)
                    return false;
            }
            return scene;
        }

        /** @brief Captures each adapter binding before transferring ownership or reserving scheduler capacity. */
        [[nodiscard]] Result<Requirements> CaptureRequirements(
            const StreamingCellDirectionConfig &config,
            const std::vector<std::unique_ptr<IStreamingCellRetirementParticipant>> &participants) {
            if (config.maximumParticipants == 0 || config.maximumParticipants > 1024 || !config.revision.IsValid() ||
                config.operation.State() != StreamingCellOperationState::Queued || config.capacityUnits == 0)
                return Internal::Failure<Requirements>(WorldStreamingErrors::CellDirectionInvalid);
            if (!IsKnown(config.desired))
                return Internal::Failure<Requirements>(WorldStreamingErrors::CellDirectionUnsupported);
            if (Reverses(config.operation.Kind(), config.desired))
                return Internal::Failure<Requirements>(WorldStreamingErrors::CellDirectionInvalid);
            if (participants.size() > config.maximumParticipants)
                return Internal::Failure<Requirements>(WorldStreamingErrors::CellDirectionCapacityExceeded);

            Requirements requirements;
            try {
                requirements.reserve(participants.size());
            } catch (const std::bad_alloc &) {
                return Internal::Failure<Requirements>(WorldStreamingErrors::CellDirectionCapacityExceeded);
            }
            for (const auto &participant : participants) {
                if (!participant || participant->MaximumRetirementNanoseconds() == 0)
                    return Internal::Failure<Requirements>(WorldStreamingErrors::CellDirectionInvalid);
                const auto requirement = participant->Requirement();
                const auto duplicate =
                    std::ranges::find(requirements, requirement.participant, &StreamingCellActivationRequirement::participant);
                if (!requirement.participant.IsValid() || !requirement.revision.IsValid() || duplicate != requirements.end())
                    return Internal::Failure<Requirements>(WorldStreamingErrors::CellDirectionInvalid);
                if (participant->Operation() != config.operation.Handle())
                    return Internal::Failure<Requirements>(WorldStreamingErrors::CellDirectionStale);
                requirements.push_back(requirement);
            }
            return Result<Requirements>::Success(std::move(requirements));
        }
    }  // namespace

    /** @copydoc StreamingCellDirectionOwner::Create */
    Result<StreamingCellDirectionOwner> StreamingCellDirectionOwner::Create(
        StreamingSchedulerAdmissionLedger &scheduler, const StreamingCellDirectionConfig &config,
        std::vector<std::unique_ptr<IStreamingCellRetirementParticipant>> &participants) {
        auto requirements = CaptureRequirements(config, participants);
        if (requirements.HasError())
            return Result<StreamingCellDirectionOwner>::Failure(requirements.ErrorValue());
        auto reservation = scheduler.TryAdmit(config.operation, config.capacityUnits, scheduler.Limits().concurrency.revision);
        if (reservation.HasError())
            return Result<StreamingCellDirectionOwner>::Failure(reservation.ErrorValue());
        const auto admitted = config.operation.Advance(config.operation.Handle(), StreamingCellOperationTransition::Admit).Value();
        return Result<StreamingCellDirectionOwner>::Success(StreamingCellDirectionOwner{&scheduler, nullptr, admitted, reservation.Value(),
                                                                                        config, std::move(participants),
                                                                                        std::move(requirements).Value()});
    }

    /** @copydoc StreamingCellDirectionOwner::Create */
    Result<StreamingCellDirectionOwner> StreamingCellDirectionOwner::Create(
        StreamingFeatureBudgetReservations &budgets, const StreamingCellDirectionConfig &config, const StreamingFeatureBudgetPlan &peak,
        const StreamingFence &currentAttempt, std::vector<std::unique_ptr<IStreamingCellRetirementParticipant>> &participants) {
        auto requirements = CaptureRequirements(config, participants);
        if (requirements.HasError())
            return Result<StreamingCellDirectionOwner>::Failure(requirements.ErrorValue());
        auto reservation = budgets.TryAdmit(budgets.Context(), config.operation, peak, config.capacityUnits, currentAttempt);
        if (reservation.HasError())
            return Result<StreamingCellDirectionOwner>::Failure(std::move(reservation).ErrorValue());
        const auto admitted = config.operation.Advance(config.operation.Handle(), StreamingCellOperationTransition::Admit).Value();
        return Result<StreamingCellDirectionOwner>::Success(
            StreamingCellDirectionOwner{nullptr, &budgets, admitted, reservation.Value().scheduler, config, std::move(participants),
                                        std::move(requirements).Value()});
    }

    /** @copydoc StreamingCellDirectionOwner::Scheduler */
    const StreamingSchedulerAdmissionLedger *StreamingCellDirectionOwner::Scheduler() const noexcept {
        return budgets_ ? &budgets_->Runtime().Scheduler() : scheduler_;
    }

    /** @copydoc StreamingCellDirectionOwner::AdvanceReservation */
    Result<StreamingCellOperation> StreamingCellDirectionOwner::AdvanceReservation(const StreamingCellOperationTransition transition) {
        if (!budgets_)
            return scheduler_->Advance(*reservation_, transition);
        const auto context = budgets_->Context();
        const StreamingFeatureBudgetReservation reservation{context.owner, *reservation_};
        if (transition == StreamingCellOperationTransition::Complete ||
            transition == StreamingCellOperationTransition::AcknowledgeRetirement) {
            auto permit = budgets_->PrepareFinalization(context, reservation, transition);
            if (permit.HasError())
                return Result<StreamingCellOperation>::Failure(std::move(permit).ErrorValue());
            const auto terminal = std::move(permit).Value().Complete();
            reservation_.reset();
            return Result<StreamingCellOperation>::Success(terminal);
        }
        return budgets_->Advance(context, reservation, transition);
    }

    /** @copydoc StreamingCellDirectionOwner::StreamingCellDirectionOwner */
    StreamingCellDirectionOwner::StreamingCellDirectionOwner(StreamingCellDirectionOwner &&other) noexcept
        : scheduler_(std::exchange(other.scheduler_, nullptr)), budgets_(std::exchange(other.budgets_, nullptr)),
          operation_(other.operation_), reservation_(std::exchange(other.reservation_, std::nullopt)), revision_(other.revision_),
          desired_(other.desired_), participants_(std::move(other.participants_)), requirements_(std::move(other.requirements_)),
          nextRetirement_(other.nextRetirement_), retirementStarted_(other.retirementStarted_), demandClosed_(other.demandClosed_),
          terminalConsumed_(other.terminalConsumed_), participantsConsumed_(other.participantsConsumed_) {
        other.demandClosed_ = true;
        other.terminalConsumed_ = true;
        other.participantsConsumed_ = true;
    }

    /** @copydoc StreamingCellDirectionOwner::UpdateDemand */
    Result<void> StreamingCellDirectionOwner::UpdateDemand(const StreamingCellOperationHandle &expected,
                                                           const StreamingCellDemandRevision revision,
                                                           const StreamingCellDemandRevision successor,
                                                           const StreamingDesiredResidency desired) {
        if (committing_)
            return Internal::Failure<void>(WorldStreamingErrors::CellDirectionLifecycleUnavailable);
        if (!expected.IsValid() || !revision.IsValid() || !successor.IsValid())
            return Internal::Failure<void>(WorldStreamingErrors::CellDirectionInvalid);
        if (!IsKnown(desired))
            return Internal::Failure<void>(WorldStreamingErrors::CellDirectionUnsupported);
        if (expected != operation_.Handle() || revision != revision_ || successor <= revision_)
            return Internal::Failure<void>(WorldStreamingErrors::CellDirectionStale);
        if (!Scheduler() || demandClosed_ || operation_.IsTerminal() || Scheduler()->State() != StreamingSchedulerAdmissionState::Accepting)
            return Internal::Failure<void>(WorldStreamingErrors::CellDirectionLifecycleUnavailable);
        if (Reverses(operation_.Kind(), desired)) {
            if (const auto interrupted = BeginInterruption(StreamingCellOperationTransition::Cancel); interrupted.HasError())
                return interrupted;
        }
        revision_ = successor;
        desired_ = desired;
        return Result<void>::Success();
    }

    /** @copydoc StreamingCellDirectionOwner::Advance */
    Result<StreamingCellOperation> StreamingCellDirectionOwner::Advance(const StreamingCellOperation &expected,
                                                                        const StreamingCellOperationTransition transition) {
        if (committing_)
            return Internal::Failure<StreamingCellOperation>(WorldStreamingErrors::CellDirectionLifecycleUnavailable);
        using enum StreamingCellOperationTransition;
        if (!Matches(expected, operation_))
            return Internal::Failure<StreamingCellOperation>(WorldStreamingErrors::CellDirectionStale);
        if (const bool supported = transition == BeginPreparation || transition == BeginActivation || transition == BeginRetirement ||
                                   (transition == Complete && operation_.Kind() == StreamingCellOperationKind::Load);
            !supported)
            return Internal::Failure<StreamingCellOperation>(WorldStreamingErrors::CellDirectionUnsupported);
        if (!Scheduler() || !reservation_ || demandClosed_ || Scheduler()->State() != StreamingSchedulerAdmissionState::Accepting)
            return Internal::Failure<StreamingCellOperation>(WorldStreamingErrors::CellDirectionLifecycleUnavailable);
        if (transition == Complete && operation_.State() == StreamingCellOperationState::Preparing &&
            !BindingsCurrent(participants_, requirements_, operation_.Handle()))
            return Internal::Failure<StreamingCellOperation>(WorldStreamingErrors::CellDirectionStale);
        auto next = AdvanceReservation(transition);
        if (next.HasError())
            return next;
        operation_ = next.Value();
        if (operation_.State() == StreamingCellOperationState::Retiring)
            RevokeParticipants();
        if (const auto released = ReleaseTerminal(); released.HasError())
            return Result<StreamingCellOperation>::Failure(released.ErrorValue());
        return Result<StreamingCellOperation>::Success(operation_);
    }

    /** @copydoc StreamingCellDirectionOwner::PrepareActivation */
    Result<StreamingCellActivationTransaction> StreamingCellDirectionOwner::PrepareActivation(
        const WorldStreamingRuntimeComposition &composition, const StreamingRuntimeOwnerToken &owner,
        StreamingRuntimeCompositionRevision revision, StreamingCellActivationId activation,
        std::span<const StreamingCellActivationRequirement> required,
        std::vector<std::unique_ptr<IStreamingCellActivationReceipt>> receipts) {
        using enum StreamingCellActivationLifecycle;
        const bool active =
            !committing_ && !demandClosed_ && reservation_ && composition.State() == WorldStreamingRuntimeCompositionState::Active;
        const CommitScope scope{committing_};
        const StreamingCellActivationContext context{activation, operation_, requirements_.size(), active ? Active : Cancelling,
                                                     composition.Scheduler().Owner()};
        auto prepared = StreamingCellActivationTransaction::Prepare(context, required, std::move(receipts));
        if (prepared.HasError())
            return prepared;
        auto transaction = std::move(prepared).Value();
        const auto publishers = transaction.Requirements();
        if (Scheduler() != &composition.Scheduler() || !MatchesComposition(composition, owner, revision, operation_.Handle().fence) ||
            !BindingsCurrent(participants_, requirements_, operation_.Handle()) || !PublishersOwned(requirements_, publishers) ||
            !ProvidersCurrent(composition, publishers)) {
            RollbackActivation(transaction);
            return Internal::Failure<StreamingCellActivationTransaction>(WorldStreamingErrors::CellActivationStale);
        }
        return Result<StreamingCellActivationTransaction>::Success(std::move(transaction));
    }

    /** @copydoc StreamingCellDirectionOwner::CommitActivation */
    Result<void> StreamingCellDirectionOwner::CommitActivation(StreamingCellActivationTransaction &transaction,
                                                               const StreamingCellActivationCommitPoint point,
                                                               StreamingOwnerFrameBudget &budget, const std::uint64_t elapsedNanoseconds) {
        if (committing_)
            return Internal::Failure<void>(WorldStreamingErrors::CellDirectionLifecycleUnavailable);
        const CommitScope scope{committing_};
        using enum StreamingCellActivationLifecycle;
        const auto lifecycle = Scheduler() && Scheduler()->State() == StreamingSchedulerAdmissionState::Accepting && !demandClosed_ &&
                                       reservation_ && operation_.State() == StreamingCellOperationState::Activating
                                   ? Active
                                   : Cancelling;
        if (lifecycle != Active) {
            RollbackActivation(transaction);
            return Internal::Failure<void>(WorldStreamingErrors::CellActivationLifecycleUnavailable);
        }
        if (budget.Limits().owner != Scheduler()->Owner())
            return Internal::Failure<void>(WorldStreamingErrors::OwnerFrameStale);
        if (!BindingsCurrent(participants_, requirements_, operation_.Handle()) ||
            !PublishersOwned(requirements_, transaction.Requirements())) {
            RollbackActivation(transaction);
            return Internal::Failure<void>(WorldStreamingErrors::CellDirectionStale);
        }
        std::optional<StreamingFeatureBudgetReservations::FinalizationPermit> finalization;
        if (budgets_) {
            auto permit = budgets_->PrepareFinalization(budgets_->Context(), {budgets_->Context().owner, *reservation_},
                                                        StreamingCellOperationTransition::Complete);
            if (permit.HasError()) {
                RollbackActivation(transaction);
                return Result<void>::Failure(std::move(permit).ErrorValue());
            }
            finalization.emplace(std::move(permit).Value());
        }
        if (const auto committed = transaction.Commit(operation_, point, lifecycle, budget, elapsedNanoseconds); committed.HasError())
            return committed;
        if (finalization) {
            operation_ = std::move(*finalization).Complete();
            reservation_.reset();
            return Result<void>::Success();
        }
        auto next = AdvanceReservation(StreamingCellOperationTransition::Complete);
        if (next.HasError())
            return Result<void>::Failure(next.ErrorValue());
        operation_ = next.Value();
        return ReleaseTerminal();
    }

    /** @copydoc StreamingCellDirectionOwner::RollbackActivation */
    void StreamingCellDirectionOwner::RollbackActivation(StreamingCellActivationTransaction &transaction) noexcept {
        if (budgets_) {
            const CommitScope exclusion{budgets_->finalizing_};
            transaction.Rollback();
        } else {
            transaction.Rollback();
        }
    }

    /** @copydoc StreamingCellDirectionOwner::Interrupt */
    Result<void> StreamingCellDirectionOwner::Interrupt(const StreamingCellOperationHandle &expected,
                                                        const StreamingCellOperationTransition reason) {
        if (committing_)
            return Internal::Failure<void>(WorldStreamingErrors::CellDirectionLifecycleUnavailable);
        using enum StreamingCellOperationTransition;
        if (!expected.IsValid())
            return Internal::Failure<void>(WorldStreamingErrors::CellDirectionInvalid);
        if (expected != operation_.Handle())
            return Internal::Failure<void>(WorldStreamingErrors::CellDirectionStale);
        if (reason != Cancel && reason != Fail && reason != Replace && reason != Shutdown)
            return Internal::Failure<void>(WorldStreamingErrors::CellDirectionUnsupported);
        if (!Scheduler() || operation_.IsTerminal())
            return Internal::Failure<void>(WorldStreamingErrors::CellDirectionLifecycleUnavailable);
        if (const auto interrupted = BeginInterruption(reason); interrupted.HasError())
            return interrupted;
        demandClosed_ = true;
        return Result<void>::Success();
    }

    /** @copydoc StreamingCellDirectionOwner::BeginInterruption */
    Result<void> StreamingCellDirectionOwner::BeginInterruption(const StreamingCellOperationTransition reason) {
        if (operation_.State() == StreamingCellOperationState::Retiring)
            return Result<void>::Success();
        auto next = AdvanceReservation(reason);
        if (next.HasError())
            return Result<void>::Failure(next.ErrorValue());
        operation_ = next.Value();
        RevokeParticipants();
        return Result<void>::Success();
    }

    /** @copydoc StreamingCellDirectionOwner::RevokeParticipants */
    void StreamingCellDirectionOwner::RevokeParticipants() noexcept {
        const CommitScope scope{committing_};
        for (const auto &participant : participants_)
            if (participant)
                participant->RevokeAccess();
    }

    /** @copydoc StreamingCellDirectionOwner::PollNextParticipant */
    Result<bool> StreamingCellDirectionOwner::PollNextParticipant(StreamingOwnerFrameBudget &budget, std::uint64_t elapsedNanoseconds) {
        if (nextRetirement_ == participants_.size())
            return Result<bool>::Success(true);
        auto &participant = participants_[nextRetirement_];
        const auto &expected = requirements_[nextRetirement_];
        if (!MatchesBinding(*participant, expected, operation_.Handle()))
            return Internal::Failure<bool>(WorldStreamingErrors::CellDirectionStale);
        const auto admitted = budget.TryConsume(Scheduler()->Owner(), participant->MaximumRetirementNanoseconds(), elapsedNanoseconds);
        if (admitted.HasError())
            return Result<bool>::Failure(admitted.ErrorValue());
        if (!admitted.Value())
            return Result<bool>::Success(false);
        if (!retirementStarted_) {
            participant->BeginRetirement();
            retirementStarted_ = true;
        }
        auto polled = participant->PollRetirement();
        if (polled.HasError())
            return Result<bool>::Failure(polled.ErrorValue());
        if (!polled.Value())
            return Result<bool>::Success(false);
        if (const auto &ack = *polled.Value(); ack.operation != operation_.Handle() || ack.participant != expected)
            return Internal::Failure<bool>(WorldStreamingErrors::CellDirectionStale);
        participant.reset();
        ++nextRetirement_;
        retirementStarted_ = false;
        return Result<bool>::Success(nextRetirement_ == participants_.size());
    }

    /** @copydoc StreamingCellDirectionOwner::PollRetirement */
    Result<StreamingCellOperation> StreamingCellDirectionOwner::PollRetirement(StreamingOwnerFrameBudget &budget,
                                                                               const std::uint64_t elapsedNanoseconds) {
        if (committing_)
            return Internal::Failure<StreamingCellOperation>(WorldStreamingErrors::CellDirectionLifecycleUnavailable);
        if (!Scheduler() || operation_.State() != StreamingCellOperationState::Retiring)
            return Internal::Failure<StreamingCellOperation>(WorldStreamingErrors::CellDirectionLifecycleUnavailable);
        if (budget.Limits().owner != Scheduler()->Owner())
            return Internal::Failure<StreamingCellOperation>(WorldStreamingErrors::OwnerFrameStale);
        const CommitScope scope{committing_};
        const auto drained = PollNextParticipant(budget, elapsedNanoseconds);
        if (drained.HasError())
            return Result<StreamingCellOperation>::Failure(drained.ErrorValue());
        if (!drained.Value())
            return Result<StreamingCellOperation>::Success(operation_);
        auto next = AdvanceReservation(StreamingCellOperationTransition::AcknowledgeRetirement);
        if (next.HasError())
            return next;
        operation_ = next.Value();
        if (const auto released = ReleaseTerminal(); released.HasError())
            return Result<StreamingCellOperation>::Failure(released.ErrorValue());
        participants_.clear();
        return Result<StreamingCellOperation>::Success(operation_);
    }

    /** @copydoc StreamingCellDirectionOwner::ReleaseTerminal */
    Result<void> StreamingCellDirectionOwner::ReleaseTerminal() {
        if (!operation_.IsTerminal() || !reservation_)
            return Result<void>::Success();
        const auto released = budgets_ ? budgets_->Release(budgets_->Context(), {budgets_->Context().owner, *reservation_})
                                       : scheduler_->Release(*reservation_);
        if (released.HasError())
            return released;
        reservation_.reset();
        return Result<void>::Success();
    }

    /** @copydoc StreamingCellDirectionOwner::TakeSucceededParticipants */
    Result<std::vector<std::unique_ptr<IStreamingCellRetirementParticipant>>> StreamingCellDirectionOwner::TakeSucceededParticipants() {
        using Participants = std::vector<std::unique_ptr<IStreamingCellRetirementParticipant>>;
        if (committing_ || !Scheduler() || !operation_.IsTerminal() || reservation_ ||
            operation_.Kind() == StreamingCellOperationKind::Retire || operation_.Outcome() != StreamingCellOperationOutcome::Succeeded ||
            participantsConsumed_)
            return Internal::Failure<Participants>(WorldStreamingErrors::CellDirectionLifecycleUnavailable);
        participantsConsumed_ = true;
        return Result<Participants>::Success(std::move(participants_));
    }

    /** @copydoc StreamingCellDirectionOwner::TakeTerminalResult */
    Result<StreamingCellOperation> StreamingCellDirectionOwner::TakeTerminalResult() {
        if (committing_ || !Scheduler() || !operation_.IsTerminal() || reservation_ || terminalConsumed_)
            return Internal::Failure<StreamingCellOperation>(WorldStreamingErrors::CellDirectionLifecycleUnavailable);
        terminalConsumed_ = true;
        return Result<StreamingCellOperation>::Success(operation_);
    }

    /** @copydoc StreamingCellDirectionOwner::Operation */
    const StreamingCellOperation &StreamingCellDirectionOwner::Operation() const noexcept {
        return operation_;
    }

    /** @copydoc StreamingCellDirectionOwner::Revision */
    StreamingCellDemandRevision StreamingCellDirectionOwner::Revision() const noexcept {
        return revision_;
    }

    /** @copydoc StreamingCellDirectionOwner::Desired */
    StreamingDesiredResidency StreamingCellDirectionOwner::Desired() const noexcept {
        return desired_;
    }

    /** @copydoc StreamingCellDirectionOwner::RequiresFreshAttempt */
    bool StreamingCellDirectionOwner::RequiresFreshAttempt() const noexcept {
        return Scheduler() && Scheduler()->State() == StreamingSchedulerAdmissionState::Accepting && !demandClosed_ &&
               operation_.IsTerminal() &&
               (operation_.Kind() == StreamingCellOperationKind::Retire ||
                operation_.Outcome() != StreamingCellOperationOutcome::Succeeded) &&
               desired_ != StreamingDesiredResidency::Unloaded;
    }

    StreamingCellDirectionOwner::StreamingCellDirectionOwner(StreamingSchedulerAdmissionLedger *scheduler,
                                                             StreamingFeatureBudgetReservations *budgets, StreamingCellOperation operation,
                                                             StreamingSchedulerReservation reservation,
                                                             const StreamingCellDirectionConfig &config,
                                                             std::vector<std::unique_ptr<IStreamingCellRetirementParticipant>> participants,
                                                             std::vector<StreamingCellActivationRequirement> requirements) noexcept
        : scheduler_(scheduler), budgets_(budgets), operation_(std::move(operation)), reservation_(reservation), revision_(config.revision),
          desired_(config.desired), participants_(std::move(participants)), requirements_(std::move(requirements)) {}
}  // namespace Horo::WorldStreaming
