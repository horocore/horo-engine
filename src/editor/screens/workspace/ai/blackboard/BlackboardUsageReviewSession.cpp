#include "BlackboardUsageReviewSession.h"

#include "Horo/Foundation/JobSystem.h"

#include <utility>

namespace Horo::Editor {
    /** @copydoc BlackboardUsageReviewSession::~BlackboardUsageReviewSession */
    BlackboardUsageReviewSession::~BlackboardUsageReviewSession() {
        Stop();
    }

    /** @copydoc BlackboardUsageReviewSession::Active */
    bool BlackboardUsageReviewSession::Active() const noexcept {
        return work_.has_value();
    }

    /** @copydoc BlackboardUsageReviewSession::Start */
    Result<bool> BlackboardUsageReviewSession::Start(JobSystem &jobs, BlackboardUsageReviewContext context, Capture capture) {
        if (Active())
            return Result<bool>::Success(false);
        auto result = std::make_shared<Review>();
        auto job = jobs.SubmitResult({.priority = JobPriority::Background, .resource = JobResource::Io},
                                     [capture = std::move(capture), result](const CancellationToken &cancellation) {
            auto captured = capture(cancellation);
            if (captured.HasError())
                return Result<void>::Failure(captured.ErrorValue());
            *result = std::move(captured).Value();
            return Result<void>::Success();
        });
        if (job.HasError())
            return Result<bool>::Failure(job.ErrorValue());
        work_.emplace(Work{std::move(job).Value(), std::move(context), std::move(result)});
        return Result<bool>::Success(true);
    }

    /** @copydoc BlackboardUsageReviewSession::TakeCompletion */
    std::optional<BlackboardUsageReviewCompletion> BlackboardUsageReviewSession::TakeCompletion() {
        if (!work_)
            return {};
        auto job = work_->job.Snapshot();
        if (!job || !job->terminalResult)
            return {};
        auto work = std::move(*work_);
        work_.reset();
        return BlackboardUsageReviewCompletion{.context = std::move(work.context),
                                               .terminal = std::move(*job->terminalResult),
                                               .review = job->state == JobState::Succeeded ? std::move(*work.result) : nullptr};
    }

    /** @copydoc BlackboardUsageReviewSession::CancelFor */
    void BlackboardUsageReviewSession::CancelFor(const DocumentInstanceId instance) {
        if (work_ && work_->context.fence.instance == instance)
            static_cast<void>(work_->job.RequestCancel());
    }

    /** @copydoc BlackboardUsageReviewSession::Stop */
    void BlackboardUsageReviewSession::Stop() {
        if (!work_)
            return;
        static_cast<void>(work_->job.RequestCancel());
        static_cast<void>(work_->job.Wait());
        work_.reset();
    }
}  // namespace Horo::Editor
