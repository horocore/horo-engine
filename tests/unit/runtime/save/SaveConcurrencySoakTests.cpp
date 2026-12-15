#include "SaveOperationArbiterTestSupport.h"
#include "support/AllocationProbe.h"

#include <array>
#include <barrier>
#include <limits>
#include <thread>
#include <utility>

using namespace Horo::Runtime::ArbiterTestSupport;

TEST_CASE("A completion observer cannot erase the active producer or overwrite its successor", "[unit][save][soak]") {
    auto arbiter = Arbiter(2);
    const auto first = Admit(arbiter, Request(1, SaveOperationKind::Delete));
    const auto next = Admit(arbiter, Request(2));
    REQUIRE(arbiter.StartNext());
    REQUIRE(arbiter.Advance(1, SaveArbiterState::Committing).HasValue());

    bool visible{};
    bool erased{};
    bool stopped{};
    REQUIRE(first.handle
                .OnCompletion([&](const SaveOperationSnapshot &terminal) {
        visible = arbiter.Snapshot(terminal.operation)->operation.IsTerminal();
        erased = arbiter.Acknowledge(terminal.operation);
        stopped = arbiter.BeginShutdown().HasValue();
    }).HasValue());
    REQUIRE(arbiter.Complete(1).HasValue());
    CHECK(visible);
    CHECK_FALSE(erased);
    CHECK_FALSE(stopped);
    CHECK(arbiter.QueuedCount() == 1);
    CHECK(arbiter.Acknowledge(1));
    REQUIRE(arbiter.StartNext());
    CHECK(arbiter.ActiveOperation() == next.handle.Id());
}

namespace {
    /** @brief One persistent requester. The two barrier phases publish the handle, then its cancellation result. */
    class CancellationWorker final {
    public:
        CancellationWorker()
            : worker_([this](std::stop_token stop) {
                  for (;;) {
                      phase_.arrive_and_wait();
                      if (stop.stop_requested())
                          return;
                      result_ = handle_.RequestCancellation();
                      phase_.arrive_and_wait();
                  }
              }) {}

        ~CancellationWorker() {
            worker_.request_stop();
            phase_.arrive_and_drop();
        }

        CancellationWorker(const CancellationWorker &) = delete;
        CancellationWorker &operator=(const CancellationWorker &) = delete;

        SaveCancellationRequestResult Race(SaveOperationArbiter &arbiter, SaveOperationHandle handle, const SaveArbiterState gate,
                                           const bool shutdown) {
            handle_ = std::move(handle);
            phase_.arrive_and_wait();
            const auto advanced = shutdown ? arbiter.BeginShutdown() : arbiter.Advance(handle_.Id(), gate);
            phase_.arrive_and_wait();
            REQUIRE(advanced.HasValue());
            return result_;
        }

    private:
        std::barrier<> phase_{2};
        SaveOperationHandle handle_;
        SaveCancellationRequestResult result_{};
        std::jthread worker_;
    };

    /** @brief Advance alternating manual loads and autosaves to the last cancellable phase. */
    SaveOperationHandle Prepare(SaveOperationArbiter &arbiter, const OperationId id, const bool load) {
        const auto request = load ? Request(id, SaveOperationKind::Load, 2, SaveArbiterPriority::UserBlocking,
                                            SaveArbiterConflictPolicy::Reject, SavePolicyMode::Load)
                                  : Request(id, SaveOperationKind::Save, 1, SaveArbiterPriority::Background,
                                            SaveArbiterConflictPolicy::Reject, SavePolicyMode::Auto);
        auto admission = Admit(arbiter, request);
        REQUIRE(arbiter.QueuedCount() == 1);
        REQUIRE(arbiter.StartNext());
        if (load)
            REQUIRE(arbiter.Advance(id, SaveArbiterState::Loading).HasValue());
        REQUIRE(arbiter.Advance(id, SaveArbiterState::WaitingForSafePoint).HasValue());
        if (!load) {
            REQUIRE(arbiter.Advance(id, SaveArbiterState::Capturing).HasValue());
            REQUIRE(arbiter.Advance(id, SaveArbiterState::Encoding).HasValue());
        }
        return admission.handle;
    }

    /** @brief Retry an immutable autosave, alternating between a changed profile and an exhausted volume. */
    bool RetryRound(SaveOperationArbiter &arbiter, const OperationId id) {
        auto request = Request(id, SaveOperationKind::Save, 1, SaveArbiterPriority::Background, SaveArbiterConflictPolicy::Reject,
                               SavePolicyMode::Auto);
        const auto clock = 2 * id;
        request.retry = SaveArbiterRetryDescriptor{.policy = {1, 1, 1, 10},
                                                   .preconditions = {.access = {NameSpace(), id},
                                                                     .runtime = {1, id, 1},
                                                                     .catalogRevision = id,
                                                                     .slot = request.address->slot,
                                                                     .publicationGeneration = Id<SlotGenerationId>(9)},
                                                   .admittedAtMilliseconds = clock};
        const auto admitted = arbiter.Admit(request);
        if (admitted.HasError() || !arbiter.StartNext() || arbiter.Advance(id, SaveArbiterState::WaitingForSafePoint).HasError() ||
            arbiter.Advance(id, SaveArbiterState::Capturing).HasError() || arbiter.Advance(id, SaveArbiterState::Encoding).HasError())
            return false;
        // Retirement must wait for the owner to finish either terminal path.
        const auto observer = admitted.Value().handle.OnCompletion([&arbiter](const SaveOperationSnapshot &terminal) {
            static_cast<void>(arbiter.Acknowledge(terminal.operation));
        });
        if (observer.HasError())
            return false;
        const auto deferred = arbiter.DeferStorageRetry(id,
                                                        {.category = SaveStorageFailureCategory::TransientIo,
                                                         .nativeCause = MakeError(SaveErrors::StorageTransientIo)},
                                                        clock);
        if (deferred.HasError() || !deferred.Value() || arbiter.ActiveOperation())
            return false;

        const bool switched = id % 2 == 0;
        auto current = request.retry->preconditions;
        if (switched)
            ++current.access.expectedRevision;
        const auto resumed = arbiter.ResumeStorageRetry(id, current, clock + 1);
        if (resumed.HasError() || resumed.Value().has_value() == switched)
            return false;
        if (!switched) {
            const auto full = arbiter.DeferStorageRetry(id,
                                                        {.category = SaveStorageFailureCategory::DiskFull,
                                                         .nativeCause = MakeError(SaveErrors::StorageDiskFull)},
                                                        clock + 1);
            if (full.HasError() || full.Value())
                return false;
        }
        const auto terminal = admitted.Value().handle.Snapshot();
        const auto &expected = switched ? SaveErrors::GenerationStale : SaveErrors::StorageDiskFull;
        return terminal && terminal->state == SaveOperationState::Failed && terminal->terminalError &&
               terminal->terminalError->code.Value() == expected.code.Value() && arbiter.Acknowledge(id);
    }
}  // namespace

TEST_CASE("Autosave and load gates settle once across repeated cancellation and owner retirement", "[unit][save][soak]") {
    CancellationWorker worker;
    SaveOperationHandle retired;
    OperationId id{};
    std::size_t completions{};
    for (unsigned session = 0; session < 16; ++session) {
        auto arbiter = Arbiter(1);
        for (unsigned round = 0; round < 32; ++round) {
            const bool load = round % 2 != 0;
            const auto current = Prepare(arbiter, ++id, load);
            if (retired.IsValid()) {
                REQUIRE(retired.RequestCancellation() == SaveCancellationRequestResult::AlreadyTerminal);
                REQUIRE_FALSE(current.Snapshot()->cancellationRequested);
            }
            REQUIRE(current
                        .OnCompletion([&, id](const SaveOperationSnapshot &terminal) {
                if (terminal.operation == id && terminal.IsTerminal())
                    ++completions;
            }).HasValue());
            const bool stopping = round == 31;
            const auto gate = load ? SaveArbiterState::Activating : SaveArbiterState::Committing;
            const auto cancellation = worker.Race(arbiter, current, gate, stopping);
            if (stopping) {
                REQUIRE(arbiter.ObserveCancellation(id).HasValue());
                const auto reason = cancellation == SaveCancellationRequestResult::Requested ? SaveCancellationReason::Caller
                                                                                             : SaveCancellationReason::Shutdown;
                REQUIRE(current.Snapshot()->cancellationReason == reason);
            } else if (cancellation == SaveCancellationRequestResult::TooLate) {
                REQUIRE(arbiter.Complete(id).HasValue());
                REQUIRE(current.Snapshot()->commit == SaveOperationCommitOutcome::Committed);
            } else {
                REQUIRE(cancellation == SaveCancellationRequestResult::Requested);
                REQUIRE(current.Snapshot()->state == SaveOperationState::Cancelled);
            }
            REQUIRE(arbiter.Acknowledge(id));
            REQUIRE_FALSE(arbiter.ActiveOperation());
            REQUIRE(arbiter.QueuedCount() == 0);
            REQUIRE(completions == id);
            retired = current;
        }
    }
}

TEST_CASE("Repeated stale and full-volume autosave retries release every owned allocation", "[unit][save][soak]") {
    using namespace Horo::Tests::AllocationProbe;
    auto arbiter = Arbiter(1);
    REQUIRE(RetryRound(arbiter, 1));
    REQUIRE(RetryRound(arbiter, 2));
    std::array<LiveAllocation, 128> records{};
    LiveMeasurement measured;
    constexpr OperationId rounds = 1'024;
    OperationId id = 3;
    {
        ScopedLiveMeasurement probe(records);
        for (; id < rounds + 3; ++id) {
            if (!RetryRound(arbiter, id) || probe.Snapshot().liveBytes != 0)
                break;
        }
        measured = probe.Snapshot();
    }
    CHECK(id == rounds + 3);
    CHECK_FALSE(measured.incomplete);
    CHECK(measured.peakBytes > 0);
    CHECK(measured.liveBytes == 0);
    CHECK(measured.liveUsableBytes == 0);
    CHECK_FALSE(arbiter.ActiveOperation());
    CHECK(arbiter.QueuedCount() == 0);
}

TEST_CASE("Abandonment callbacks cannot cancel the replacement session's operation", "[unit][save][soak]") {
    auto owner = Arbiter(1);
    auto replacement = Arbiter(1);
    const auto retired = Admit(owner, Request(1));
    const auto current = Admit(replacement, Request(1));
    unsigned calls{};
    REQUIRE(retired.handle
                .OnCompletion([&](const SaveOperationSnapshot &terminal) {
        ++calls;
        static_cast<void>(owner.Cancel(terminal.operation));
    }).HasValue());
    owner = std::move(replacement);
    CHECK(calls == 1);
    CHECK(retired.handle.Snapshot()->state == SaveOperationState::Failed);
    CHECK_FALSE(current.handle.Snapshot()->cancellationRequested);
    CHECK(owner.QueuedCount() == 1);
    REQUIRE(owner.StartNext());
}

TEST_CASE("Impossible queue reservations and allocation pressure produce typed admission failures", "[unit][save][soak]") {
    const auto excessive = CreateSaveOperationArbiter({std::numeric_limits<std::size_t>::max()});
    REQUIRE(excessive.HasError());
    RequireError(excessive.ErrorValue(), SaveErrors::ArbiterInvalid);
    for (const auto count : {0U, 1U}) {
        const auto exhausted = [count] {
            Horo::Tests::AllocationProbe::ScopedFailure fail(count);
            return CreateSaveOperationArbiter({1});
        }();
        REQUIRE(exhausted.HasError());
        RequireError(exhausted.ErrorValue(), SaveErrors::OperationAllocationFailed);
    }
}
