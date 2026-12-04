#include "Horo/Foundation/JobSystem.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardUsageReviewSession.h"

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <thread>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using CaptureResult = Result<BlackboardUsageReviewSession::Review>;
    using namespace std::chrono_literals;

    BlackboardUsageReviewContext ReviewContext() {
        return {.fence = {.instance = DocumentInstanceId::Create(17).Value(), .revision = 42}};
    }

    /** @brief Polls the owner-lane completion without an unbounded test wait. */
    std::optional<BlackboardUsageReviewCompletion> TakeWhenReady(BlackboardUsageReviewSession &session) {
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        do {
            if (auto completion = session.TakeCompletion())
                return completion;
            std::this_thread::sleep_for(1ms);
        } while (std::chrono::steady_clock::now() < deadline);
        return std::nullopt;
    }

    const ErrorCodeDescriptor CaptureFailed{
        .domain = ErrorDomainId{"test.blackboard.review"},
        .code = ErrorCode{"test.blackboard.review.capture_failed"},
        .defaultSeverity = ErrorSeverity::Error,
        .summary = "The fixture capture failed.",
    };
}  // namespace

TEST_CASE("Blackboard usage review delivers the exact opening once and refuses overlapping work", "[editor][blackboard][jobs]") {
    JobSystem jobs{{.workerCount = 1, .ioWorkerCount = 1}};
    std::atomic<bool> release{};
    BlackboardUsageReviewSession session;
    const auto context = ReviewContext();
    const auto first = session.Start(jobs, context, [&](const CancellationToken &token) {
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (!release.load() && !token.IsCancellationRequested() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(1ms);
        if (token.IsCancellationRequested())
            return CaptureResult::Failure(JobCancelled().ErrorValue());
        return CaptureResult::Success(nullptr);
    });
    REQUIRE(first.HasValue());
    REQUIRE(first.Value());
    REQUIRE(session.Active());
    CHECK_FALSE(session.TakeCompletion().has_value());
    const auto busy = session.Start(jobs, context, [](const CancellationToken &) {
        return CaptureResult::Failure(MakeError(CaptureFailed));
    });
    REQUIRE(busy.HasValue());
    CHECK_FALSE(busy.Value());

    session.CancelFor(DocumentInstanceId::Create(18).Value());
    release.store(true);
    const auto completed = TakeWhenReady(session);
    REQUIRE(completed);
    CHECK(completed->terminal.state == JobState::Succeeded);
    CHECK(completed->context.fence.instance == context.fence.instance);
    CHECK(completed->context.fence.revision == context.fence.revision);
    CHECK_FALSE(session.Active());
    CHECK_FALSE(session.TakeCompletion().has_value());
}

TEST_CASE("Blackboard usage review preserves failure and allows a new submission after cancellation", "[editor][blackboard][jobs]") {
    JobSystem jobs{{.workerCount = 1, .ioWorkerCount = 1}};
    BlackboardUsageReviewSession session;
    const auto context = ReviewContext();
    const auto first = session.Start(jobs, context, [](const CancellationToken &token) {
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (!token.IsCancellationRequested() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(1ms);
        return token.IsCancellationRequested() ? CaptureResult::Failure(JobCancelled().ErrorValue())
                                               : CaptureResult::Failure(MakeError(CaptureFailed));
    });
    REQUIRE(first.HasValue());
    REQUIRE(first.Value());
    session.CancelFor(context.fence.instance);
    const auto cancelled = TakeWhenReady(session);
    REQUIRE(cancelled);
    CHECK(cancelled->terminal.state == JobState::Cancelled);
    CHECK_FALSE(cancelled->review);

    const auto second = session.Start(jobs, context, [](const CancellationToken &) {
        return CaptureResult::Failure(MakeError(CaptureFailed));
    });
    REQUIRE(second.HasValue());
    REQUIRE(second.Value());
    const auto failed = TakeWhenReady(session);
    REQUIRE(failed);
    REQUIRE(failed->terminal.error);
    CHECK(failed->terminal.state == JobState::Failed);
    CHECK(failed->terminal.error->code.Value() == CaptureFailed.code.Value());
}

TEST_CASE("Blackboard usage review retirement joins the capture before releasing project services", "[editor][blackboard][jobs]") {
    JobSystem jobs{{.workerCount = 1, .ioWorkerCount = 1}};
    std::atomic<bool> entered{};
    std::atomic<bool> observedCancellation{};
    {
        BlackboardUsageReviewSession session;
        const auto started = session.Start(jobs, ReviewContext(), [&](const CancellationToken &token) {
            entered.store(true);
            const auto deadline = std::chrono::steady_clock::now() + 5s;
            while (!token.IsCancellationRequested() && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(1ms);
            observedCancellation.store(token.IsCancellationRequested());
            return CaptureResult::Failure(JobCancelled().ErrorValue());
        });
        REQUIRE(started.HasValue());
        REQUIRE(started.Value());
        const auto deadline = std::chrono::steady_clock::now() + 5s;
        while (!entered.load() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(1ms);
        REQUIRE(entered.load());
    }
    CHECK(observedCancellation.load());
}
