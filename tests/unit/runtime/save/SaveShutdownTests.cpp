#include "Horo/Runtime/Save/SaveShutdown.h"
#include "SaveOperationArbiterTestSupport.h"

#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <thread>

using namespace Horo::Runtime::ArbiterTestSupport;

namespace {
    using namespace std::chrono_literals;
    using Time = std::chrono::steady_clock::time_point;
    constexpr Time Deadline = Time::max() - 1h;
    constexpr Time Start = Deadline - 50ms;

    /** @brief Build the host's immutable one-slot policy without filesystem or platform services. */
    CookedSaveProjectPolicy Policy(const bool enabled = true) {
        SaveProjectPolicy policy;
        if (enabled)
            policy.modes[static_cast<std::size_t>(SavePolicyMode::Suspend)] = {.enabled = true,
                                                                               .eligibility = SaveModeEligibility::SuspendTransition,
                                                                               .rotation = {.strategy = SaveRotationStrategy::ReplaceSingle,
                                                                                            .maximumRetainedSlots = 1}};
        return CookedSaveProjectPolicy::Create(policy, SaveRuntimeCapabilities::AllSupported()).Value();
    }

    /** @brief Synthetic host ownership for one suspend-slot publication. */
    struct Host final {
        SaveOperationArbiter arbiter{Arbiter()};
        SaveShutdown shutdown{arbiter};
        SaveShutdownRequest request{.kind = SaveShutdownKind::Quit,
                                    .requirement = SaveShutdownRequirement::Required,
                                    .operation = Request(1).operation,
                                    .address = *Request(1).address,
                                    .deadline = Deadline,
                                    .captureBudget = Duration::FromMilliseconds(5)};

        SaveOperationHandle Begin() {
            const auto admitted = shutdown.Begin(Policy(), request, Start);
            REQUIRE(admitted.HasValue());
            return admitted.Value();
        }

        SaveShutdownSnapshot Poll(const Time now, const SaveShutdownResources resources = {.operation = 1}) {
            const auto result = shutdown.Poll(resources, now);
            REQUIRE(result.HasValue());
            return result.Value();
        }

        void Encode() {
            REQUIRE(arbiter.Advance(1, SaveArbiterState::Capturing).HasValue());
            REQUIRE(arbiter.Advance(1, SaveArbiterState::Encoding).HasValue());
        }
    };
}  // namespace

TEST_CASE("Suspend deadlines shorten capture and never extend the admitted deadline", "[unit][save][shutdown]") {
    Host host;
    host.request.kind = GENERATE(SaveShutdownKind::Suspend, SaveShutdownKind::Background, SaveShutdownKind::Quit);
    host.request.operation.deadline = Deadline - 10ms;
    const auto handle = host.Begin();
    CHECK(handle.Snapshot()->deadline == host.request.operation.deadline);
    CHECK(Snapshot(host.arbiter, 1).mode == SavePolicyMode::Suspend);
    CHECK(host.Poll(Start).captureBudget == Duration::FromMilliseconds(5));
    CHECK(host.Poll(Deadline - 12ms).captureBudget == Duration::FromMilliseconds(2));
    const auto expired = host.Poll(Deadline - 10ms);
    CHECK(expired.deadlineExpired);
    CHECK(expired.captureBudget == Duration{});
    CHECK(expired.disposition == SaveShutdownDisposition::RequiredSaveFailed);
    CHECK(expired.operation.cancellationReason == SaveCancellationReason::Deadline);
    CHECK(expired.operation.commit == SaveOperationCommitOutcome::NotCommitted);
    REQUIRE(expired.operation.terminalError);
    RequireError(*expired.operation.terminalError, SaveErrors::OperationDeadlineExceeded);
    CHECK(host.arbiter.Admit(Request(2)).HasValue());
}

TEST_CASE("Expired quit retains workers and temporary generations until cleanup before cancelling once", "[unit][save][shutdown]") {
    unsigned completions{};
    Host host;
    host.request.requirement = SaveShutdownRequirement::BestEffort;
    const auto handle = host.Begin();
    REQUIRE(handle
                .OnCompletion([&](const SaveOperationSnapshot &) {
        ++completions;
    }).HasValue());
    host.Encode();
    const auto pending = host.Poll(Deadline, {.operation = 1, .workers = 1, .temporaryGenerations = 1, .retainedBytes = 512});
    CHECK(pending.disposition == SaveShutdownDisposition::ShutdownIncomplete);
    CHECK(pending.resources.retainedBytes == 512);
    CHECK(pending.operation.cancellationRequested);
    CHECK(pending.operation.cancellationReason == SaveCancellationReason::Deadline);
    CHECK_FALSE(pending.operation.IsTerminal());
    CHECK(host.Poll(Deadline, {.operation = 1, .temporaryGenerations = 1}).disposition == SaveShutdownDisposition::ShutdownIncomplete);
    CHECK(host.Poll(Deadline, {.operation = 1, .retainedBytes = 1}).disposition == SaveShutdownDisposition::ShutdownIncomplete);
    CHECK(completions == 0);
    const auto settled = host.Poll(Deadline + 1ms);
    CHECK(settled.disposition == SaveShutdownDisposition::BestEffortMissed);
    CHECK(settled.operation.state == SaveOperationState::Cancelled);
    CHECK(host.Poll(Deadline + 2ms).disposition == settled.disposition);
    CHECK(completions == 1);
    CHECK(host.arbiter.Admit(Request(2)).HasError());
}

TEST_CASE("Late publication reports durable or unknown evidence without cancellation", "[unit][save][shutdown]") {
    Host host;
    host.request.kind = GENERATE(SaveShutdownKind::Quit, SaveShutdownKind::Background, SaveShutdownKind::Suspend);
    const auto handle = host.Begin();
    host.Encode();
    REQUIRE(host.arbiter.Advance(1, SaveArbiterState::Committing).HasValue());
    const auto timeout = host.Poll(Deadline);
    CHECK(timeout.disposition == SaveShutdownDisposition::ShutdownIncomplete);
    CHECK_FALSE(timeout.operation.cancellationRequested);
    CHECK_FALSE(handle.Snapshot()->IsTerminal());
    SECTION("Durable publication still requires retirement") {
        REQUIRE(host.arbiter.Complete(1).HasValue());
        CHECK(host.Poll(Deadline, {.operation = 1, .workers = 1}).disposition == SaveShutdownDisposition::ShutdownIncomplete);
        REQUIRE(host.arbiter.Acknowledge(1));
        const auto settled = host.Poll(Deadline + 1ms);
        CHECK(settled.deadlineExpired);
        CHECK(settled.disposition == SaveShutdownDisposition::Committed);
        CHECK(settled.operation.commit == SaveOperationCommitOutcome::Committed);
        CHECK(host.arbiter.Admit(Request(2)).HasError() == (host.request.kind == SaveShutdownKind::Quit));
    }
    SECTION("Unknown is never a successful save") {
        REQUIRE(host.arbiter.Fail(1, MakeError(SaveErrors::CompositionInjectedFailure), SaveOperationCommitOutcome::Unknown).HasValue());
        CHECK(host.Poll(Deadline).disposition == SaveShutdownDisposition::ReconciliationRequired);
    }
}

TEST_CASE("Shutdown admission and polling reject mismatched facts without touching another operation", "[unit][save][shutdown]") {
    Host host;
    CHECK(host.shutdown.Begin(Policy(false), host.request, Start).HasError());
    CHECK(host.shutdown.Begin(Policy(), host.request, Deadline).HasError());
    CHECK_FALSE(host.arbiter.ActiveOperation());
    const auto handle = host.Begin();
    CHECK(host.shutdown.Begin(Policy(), host.request, Start).HasError());
    CHECK(host.shutdown.Poll({.operation = 2}, Deadline).HasError());
    CHECK(host.shutdown.Poll({.operation = 1}, Start - 1ms).HasError());
    bool rejected{};
    std::jthread worker([&] {
        rejected = host.shutdown.Poll({.operation = 1}, Deadline).HasError();
    });
    worker.join();
    CHECK(rejected);
    CHECK_FALSE(handle.Snapshot()->cancellationRequested);
    CHECK(handle.RequestCancellation() == SaveCancellationRequestResult::Requested);
    CHECK(host.Poll(Deadline).operation.cancellationReason == SaveCancellationReason::Caller);
}

TEST_CASE("A pending parent cancellation beats deadline expiry and dispatch cannot reenter the drain", "[unit][save][shutdown]") {
    CancellationSource parent;
    bool reentryRejected{};
    Host host;
    host.request.operation.parentCancellation = parent.Token();
    const auto handle = host.Begin();
    REQUIRE(handle
                .OnCompletion([&](const SaveOperationSnapshot &) {
        const auto nested = host.shutdown.Poll({.operation = 1}, Deadline);
        reentryRejected = nested.HasError() && nested.ErrorValue().code.Value() == SaveErrors::LifecycleReentrant.code.Value();
    }).HasValue());
    CHECK_FALSE(host.arbiter.RequestDeadlineCancellation(1, Start));
    CHECK_FALSE(host.arbiter.RequestDeadlineCancellation(2, Deadline));
    CHECK_FALSE(handle.Snapshot()->cancellationRequested);
    parent.RequestCancellation();
    const auto held = host.Poll(Deadline, {.operation = 1, .workers = 1});
    CHECK(held.operation.cancellationReason == SaveCancellationReason::Parent);
    const auto revision = Snapshot(host.arbiter, 1).revision;
    CHECK(host.Poll(Deadline, {.operation = 1, .workers = 1}).operation.revision == held.operation.revision);
    CHECK(Snapshot(host.arbiter, 1).revision == revision);
    CHECK_FALSE(reentryRejected);
    CHECK(host.Poll(Deadline).operation.cancellationReason == SaveCancellationReason::Parent);
    CHECK(reentryRejected);
    CHECK_FALSE(host.arbiter.RequestDeadlineCancellation(1, Deadline));
}

TEST_CASE("Transition save admission never takes over unrelated active work", "[unit][save][shutdown]") {
    Host host;
    const auto original = Admit(host.arbiter, Request(2));
    REQUIRE(host.arbiter.StartNext());
    const auto busy = host.shutdown.Begin(Policy(), host.request, Start);
    REQUIRE(busy.HasError());
    RequireError(busy.ErrorValue(), SaveErrors::OperationInProgress);
    CHECK(host.arbiter.ActiveOperation() == 2);
    CHECK_FALSE(original.handle.Snapshot()->cancellationRequested);
    CHECK_FALSE(host.arbiter.Snapshot(1));
}

TEST_CASE("Invalid transition policies fail before arbiter admission", "[unit][save][shutdown]") {
    Host host;
    SECTION("unsupported kind") {
        host.request.kind = static_cast<SaveShutdownKind>(255);
    }
    SECTION("unsupported requirement") {
        host.request.requirement = static_cast<SaveShutdownRequirement>(255);
    }
    SECTION("no capture budget") {
        host.request.captureBudget = {};
    }
    SECTION("not a save") {
        host.request.operation.kind = SaveOperationKind::Delete;
    }
    const auto rejected = host.shutdown.Begin(Policy(), host.request, Start);
    REQUIRE(rejected.HasError());
    RequireError(rejected.ErrorValue(), SaveErrors::PolicyInvalid);
    CHECK_FALSE(host.arbiter.Snapshot(1));
}
