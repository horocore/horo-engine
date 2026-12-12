#include "Horo/Runtime/Save/SaveShutdown.h"

#include "Horo/Runtime/Save/SaveErrors.h"

#include <algorithm>
#include <utility>

namespace Horo::Runtime {
    namespace {
        using Time = std::chrono::steady_clock::time_point;

        /** @brief Prevent terminal callbacks from recursively draining the same transition. */
        struct PollScope final {
            bool &polling;

            explicit PollScope(bool &active) noexcept : polling(active) {
                polling = true;
            }

            ~PollScope() {
                polling = false;
            }

            PollScope(const PollScope &) = delete;
            PollScope &operator=(const PollScope &) = delete;
        };

        /** @brief Restrict synchronous work to the remaining window without overflowing extreme clock values. */
        [[nodiscard]] Duration RemainingCapture(const Duration budget, const Time now, const Time deadline) noexcept {
            const auto maximum = std::chrono::nanoseconds(budget.ToNanoseconds());
            if (now <= Time::max() - maximum && now + maximum <= deadline)
                return budget;
            return Duration::FromNanoseconds(std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - now).count());
        }

        /** @brief Require positive retirement evidence for every resource owned by this host transition. */
        [[nodiscard]] bool Drained(const SaveShutdownResources &resources) noexcept {
            return resources.workers == 0 && resources.temporaryGenerations == 0 && resources.retainedBytes == 0;
        }

        /** @brief Signal expiry immediately, but retain worker-owned work until the host confirms retirement. */
        [[nodiscard]] Result<SaveOperationSnapshot> Observe(SaveOperationArbiter &arbiter, const SaveOperationHandle &handle,
                                                            const SaveShutdownResources &resources, const Time now) {
            auto operation = *handle.Snapshot();
            if (operation.IsTerminal())
                return Result<SaveOperationSnapshot>::Success(std::move(operation));
            if (now >= *operation.deadline && arbiter.RequestDeadlineCancellation(resources.operation, now))
                operation = *handle.Snapshot();
            if (operation.cancellationRequested && Drained(resources)) {
                if (auto observed = arbiter.PollCancellation(resources.operation); observed.HasError())
                    return Result<SaveOperationSnapshot>::Failure(std::move(observed).ErrorValue());
                operation = *handle.Snapshot();
            }
            return Result<SaveOperationSnapshot>::Success(std::move(operation));
        }

        /** @brief Keep uncertain publication distinct from a known missed save, even for best effort. */
        [[nodiscard]] SaveShutdownDisposition Decision(const SaveOperationSnapshot &operation, const SaveShutdownRequirement requirement) {
            using enum SaveShutdownDisposition;
            if (operation.commit == SaveOperationCommitOutcome::Unknown)
                return ReconciliationRequired;
            if (operation.state == SaveOperationState::Completed && operation.commit == SaveOperationCommitOutcome::Committed)
                return Committed;
            return requirement == SaveShutdownRequirement::Required ? RequiredSaveFailed : BestEffortMissed;
        }
    }  // namespace

    /** @copydoc SaveShutdown::SaveShutdown */
    SaveShutdown::SaveShutdown(SaveOperationArbiter &arbiter) noexcept : arbiter_(arbiter), owner_(std::this_thread::get_id()) {}

    /** @copydoc SaveShutdown::Begin */
    Result<SaveOperationHandle> SaveShutdown::Begin(const CookedSaveProjectPolicy &policy, SaveShutdownRequest request, const Time now) {
        using Return = Result<SaveOperationHandle>;
        if (owner_ != std::this_thread::get_id())
            return Return::Failure(MakeError(SaveErrors::ThreadAffinityViolation));
        if (operation_.IsValid() || arbiter_.ActiveOperation() || arbiter_.QueuedCount() != 0)
            return Return::Failure(MakeError(SaveErrors::OperationInProgress));
        if (!policy.IsEnabled(SavePolicyMode::Suspend) || request.kind > SaveShutdownKind::Quit ||
            request.requirement > SaveShutdownRequirement::Required || request.operation.kind != SaveOperationKind::Save ||
            request.captureBudget <= Duration{} || request.captureBudget > Duration::FromMilliseconds(60'000))
            return Return::Failure(MakeError(SaveErrors::PolicyInvalid));
        const auto deadline = std::min(request.deadline, request.operation.deadline.value_or(request.deadline));
        if (now >= deadline)
            return Return::Failure(MakeError(SaveErrors::OperationDeadlineExceeded));

        request.operation.deadline = deadline;
        auto admitted = arbiter_.Admit({.operation = std::move(request.operation),
                                        .mode = SavePolicyMode::Suspend,
                                        .address = std::move(request.address),
                                        .priority = SaveArbiterPriority::UserBlocking,
                                        .conflict = SaveArbiterConflictPolicy::Reject});
        if (admitted.HasError())
            return Return::Failure(std::move(admitted).ErrorValue());
        operation_ = std::move(admitted).Value().handle;
        kind_ = request.kind;
        requirement_ = request.requirement;
        captureBudget_ = request.captureBudget;
        lastPoll_ = now;
        const auto selected = arbiter_.StartNext();
        if (!selected || selected->operation.operation != operation_.Id())
            return Return::Failure(MakeError(SaveErrors::ArbiterInvalid));
        if (auto advanced = arbiter_.Advance(operation_.Id(), SaveArbiterState::WaitingForSafePoint); advanced.HasError())
            return Return::Failure(std::move(advanced).ErrorValue());
        return Return::Success(operation_);
    }

    /** @copydoc SaveShutdown::Poll */
    Result<SaveShutdownSnapshot> SaveShutdown::Poll(const SaveShutdownResources resources, const Time now) {
        using Return = Result<SaveShutdownSnapshot>;
        using enum SaveShutdownDisposition;
        if (owner_ != std::this_thread::get_id())
            return Return::Failure(MakeError(SaveErrors::ThreadAffinityViolation));
        if (polling_)
            return Return::Failure(MakeError(SaveErrors::LifecycleReentrant));
        if (!operation_.IsValid() || resources.operation != operation_.Id() || now < lastPoll_ || (settled_ && !Drained(resources)))
            return Return::Failure(MakeError(SaveErrors::LifecycleInvalid));
        lastPoll_ = now;
        if (settled_)
            return Return::Success(*settled_);

        const PollScope scope(polling_);
        auto observed = Observe(arbiter_, operation_, resources, now);
        if (observed.HasError())
            return Return::Failure(std::move(observed).ErrorValue());
        const auto deadline = *observed.Value().deadline;
        const bool expired = now >= deadline;
        SaveShutdownSnapshot result{.operation = std::move(observed).Value(), .resources = resources, .deadlineExpired = expired};
        if (!result.operation.IsTerminal() || !Drained(resources) || arbiter_.ActiveOperation()) {
            result.disposition = expired ? ShutdownIncomplete : Pending;
            if (!expired && !result.operation.IsTerminal() && !result.operation.cancellationRequested &&
                result.operation.stage == SaveOperationStage::Queued)
                result.captureBudget = RemainingCapture(captureBudget_, now, deadline);
            return Return::Success(std::move(result));
        }

        result.disposition = Decision(result.operation, requirement_);
        if (kind_ == SaveShutdownKind::Quit && (result.disposition == Committed || result.disposition == BestEffortMissed)) {
            if (auto closed = arbiter_.BeginShutdown(); closed.HasError())
                return Return::Failure(std::move(closed).ErrorValue());
        }
        settled_ = result;
        return Return::Success(std::move(result));
    }
}  // namespace Horo::Runtime
