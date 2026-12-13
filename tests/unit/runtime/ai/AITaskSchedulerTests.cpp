#include "AITaskSchedulerTestSupport.h"
#include "BehaviorTreeAsyncTestSupport.h"
#include "Horo/AI/AITaskScheduler.h"
#include "Horo/Foundation/JobSystem.h"

#include <catch2/generators/catch_generators.hpp>
#include <limits>
#include <semaphore>
#include <thread>

namespace Horo::AI {
    namespace {
        using SchedulerTestSupport::DestructionProbe;
        using SchedulerTestSupport::Harness;
        using SchedulerTestSupport::Probe;
        using TestSupport::ExpectError;
        using TestSupport::MakeFixture;
        using TestSupport::MakeIdentity;
        using TestSupport::Publish;

        TEST_CASE("AI scheduler validates finite policies and exact generations before admission", "[unit][ai][scheduler]") {
            Harness h;
            auto bad = h.settings;
            bad.maximumAgents = 0;
            ExpectError(AiTaskScheduler::Create(h.jobs, h.incarnation, bad), AIErrors::SchedulerPolicyInvalid);
            bad = h.settings;
            bad.starvationTicks = 0;
            ExpectError(AiTaskScheduler::Create(h.jobs, h.incarnation, bad), AIErrors::SchedulerPolicyInvalid);
            bad = h.settings;
            bad.mode = AiSchedulingMode::Count;
            ExpectError(AiTaskScheduler::Create(h.jobs, h.incarnation, bad), AIErrors::SchedulerPolicyInvalid);
            auto probe = h.Register(0);
            ExpectError(h.scheduler->Register(h.Handle(0), MakeIdentity<AgentId>(1), {}, h.image, probe), AIErrors::DescriptorConflict);
            auto foreign = h.Handle(1);
            foreign.incarnation = MakeIdentity<AiRuntimeIncarnation>(8);
            ExpectError(h.scheduler->Register(foreign, MakeIdentity<AgentId>(2), {}, h.image, probe), AIErrors::SchedulerPolicyInvalid);
            auto invalid = AiAgentSchedulePolicy{};
            invalid.intervalTicks = 0;
            ExpectError(h.scheduler->Register(h.Handle(1), MakeIdentity<AgentId>(2), invalid, h.image, probe),
                        AIErrors::SchedulerPolicyInvalid);
        }

        TEST_CASE("AI rejected scheduler and scene registration keep code pinned through executor destruction",
                  "[unit][ai][scheduler][lifetime]") {
            Harness h;
            for (const bool inactiveScene : {false, true}) {
                auto image = std::make_shared<int>(1);
                std::weak_ptr<const void> pin = image;
                bool destroyedWhilePinned{};
                auto executor = std::make_shared<DestructionProbe>(pin, destroyedWhilePinned);
                if (inactiveScene) {
                    auto runtime = std::move(AiSceneRuntime::Create()).Value();
                    ExpectError(runtime.RegisterDecisionAtSafePoint(h.Handle(0), {}, std::move(image), std::move(executor)),
                                AIErrors::RuntimeUnavailable);
                } else {
                    ExpectError(h.scheduler->Register({}, MakeIdentity<AgentId>(1), {}, std::move(image), std::move(executor)),
                                AIErrors::SchedulerPolicyInvalid);
                }
                CHECK(destroyedWhilePinned);
                CHECK(pin.expired());
            }
        }

        TEST_CASE("AI staged scheduler population reuses exact retired capacity and defers evaluator cancellation",
                  "[unit][ai][scheduler][lifetime]") {
            Harness h({.maximumAgents = 1, .evaluationsPerTick = 1, .workUnitsPerTick = 1, .commandsPerTick = 1});
            const AiAgentSchedulePolicy policy{.workUnitsPerTick = 1, .commandsPerTick = 1};
            auto resident = h.Register(0, policy);
            auto replacement = std::make_shared<Probe>();
            const std::array retire{h.Handle(0)};
            const AgentHandle next{h.incarnation, {0, 2}};
            const std::array add{AiScheduledDecisionRegistration{next, MakeIdentity<AgentId>(1), policy, h.image, replacement}};
            const std::array sameGeneration{
                AiScheduledDecisionRegistration{h.Handle(0), MakeIdentity<AgentId>(1), policy, h.image, replacement}};
            ExpectError(h.scheduler->PreparePopulationChange(sameGeneration, retire), AIErrors::DescriptorConflict);
            {
                auto rolledBack = h.scheduler->PreparePopulationChange(add, retire);
                REQUIRE(rolledBack.HasValue());
                REQUIRE(rolledBack.Value()->ValidatePublication().HasValue());
            }
            CHECK(resident->cancelled == 0);
            REQUIRE(h.scheduler->EvaluateAtDecision(1).HasValue());
            REQUIRE(h.scheduler->CommitAtIntentDispatch(1).HasValue());
            CHECK(resident->evaluations == 1);
            CHECK(replacement->evaluations == 0);

            auto staged = h.scheduler->PreparePopulationChange(add, retire);
            REQUIRE(staged.HasValue());
            REQUIRE(staged.Value()->ValidatePublication().HasValue());
            staged.Value()->Publish();
            CHECK(resident->cancelled == 0);
            CHECK(h.scheduler->Wake(h.Handle(0), {.explicitRequest = true}).HasError());
            REQUIRE(h.scheduler->Wake(next, {.explicitRequest = true}).HasValue());
            staged.Value()->FinishRetirements();
            staged.Value()->FinishRetirements();
            CHECK(resident->cancelled == 1);
            REQUIRE(h.scheduler->EvaluateAtDecision(2).HasValue());
            REQUIRE(h.scheduler->CommitAtIntentDispatch(2).HasValue());
            CHECK(resident->evaluations == 1);
            CHECK(replacement->evaluations == 1);
        }

        TEST_CASE("AI scheduler withholds only the selected generation's decision slice", "[unit][ai][scheduler][debug]") {
            Harness h({.maximumAgents = 2, .evaluationsPerTick = 2, .workUnitsPerTick = 2, .commandsPerTick = 2});
            const AiAgentSchedulePolicy policy{.workUnitsPerTick = 1, .commandsPerTick = 1};
            const auto selected = h.Register(0, policy);
            const auto unrelated = h.Register(1, policy);
            REQUIRE(h.scheduler->Wake(h.Handle(0), {.explicitRequest = true}).HasValue());

            const auto held = h.scheduler->EvaluateAtDecisionWithPausedAgent(1, h.Handle(0));
            REQUIRE(held.HasValue());
            CHECK(held.Value().evaluated == 1);
            CHECK(held.Value().workUnits == 1);
            REQUIRE(h.scheduler->CommitAtIntentDispatch(1).HasValue());
            CHECK(selected->evaluations == 0);
            CHECK(unrelated->committed == 1);

            unrelated->remaining = 1;
            const AgentHandle stale{h.incarnation, {0, 2}};
            const auto released = h.scheduler->EvaluateAtDecisionWithPausedAgent(2, stale);
            REQUIRE(released.HasValue());
            CHECK(released.Value().evaluated == 2);
            REQUIRE(h.scheduler->CommitAtIntentDispatch(2).HasValue());
            CHECK(selected->committed == 1);
            CHECK(selected->reasons.explicitRequest);
            CHECK(unrelated->committed == 2);

            unrelated->remaining = 1;
            REQUIRE(h.scheduler->EvaluateAtDecisionWithPausedAgent(3, h.Handle(0)).HasValue());
            REQUIRE(h.scheduler->CommitAtIntentDispatch(3).HasValue());
            CHECK(selected->committed == 1);
            CHECK(unrelated->committed == 3);
        }

        TEST_CASE("AI staged retirement fences evaluated intents before dispatch", "[unit][ai][scheduler][lifetime]") {
            Harness h;
            auto resident = h.Register(0);
            REQUIRE(h.scheduler->EvaluateAtDecision(1).HasValue());
            REQUIRE(resident->intents == 1);
            const std::array retire{h.Handle(0)};
            const std::array add{
                AiScheduledDecisionRegistration{h.Handle(1), MakeIdentity<AgentId>(2), {}, h.image, std::make_shared<Probe>()}};
            ExpectError(h.scheduler->PreparePopulationChange(add, retire), AIErrors::SchedulerPhaseInvalid);
            auto staged = h.scheduler->PreparePopulationChange({}, retire);
            REQUIRE(staged.HasValue());
            REQUIRE(staged.Value()->ValidatePublication().HasValue());
            staged.Value()->Publish();
            REQUIRE(h.scheduler->CommitAtIntentDispatch(1).HasValue());
            CHECK(resident->committed == 0);
            CHECK(resident->cancelled == 0);
            staged.Value()->FinishRetirements();
            CHECK(resident->cancelled == 1);
        }

        TEST_CASE("AI staged scheduler population preserves residents on rejection and rejects stale publication",
                  "[unit][ai][scheduler][lifetime]") {
            Harness h({.maximumAgents = 3, .evaluationsPerTick = 3, .workUnitsPerTick = 2, .commandsPerTick = 2});
            const AiAgentSchedulePolicy policy{.workUnitsPerTick = 1, .commandsPerTick = 1};
            auto resident = h.Register(0, policy);
            auto stagedExecutor = std::make_shared<Probe>();
            CancellationSource cancellation;
            const std::array add{AiScheduledDecisionRegistration{h.Handle(1), MakeIdentity<AgentId>(2), policy, h.image, stagedExecutor,
                                                                 cancellation.Token()},
                                 AiScheduledDecisionRegistration{h.Handle(2), MakeIdentity<AgentId>(3), policy, h.image,
                                                                 std::make_shared<Probe>()}};
            ExpectError(h.scheduler->PreparePopulationChange(add, {}), AIErrors::SchedulerBudgetExhausted);
            CHECK(h.scheduler->Wake(h.Handle(1), {.explicitRequest = true}).HasError());
            auto retiredBeforePublish = h.scheduler->PreparePopulationChange(std::span{add}.first(1), {});
            REQUIRE(retiredBeforePublish.HasValue());
            cancellation.RequestCancellation();
            ExpectError(retiredBeforePublish.Value()->ValidatePublication(), AIErrors::SchedulerPolicyInvalid);
            auto stale = h.scheduler->PreparePopulationChange(std::span{add}.last(1), {});
            REQUIRE(stale.HasValue());
            auto other = h.Register(1, policy);
            ExpectError(stale.Value()->ValidatePublication(), AIErrors::SchedulerPhaseInvalid);
            REQUIRE(h.scheduler->EvaluateAtDecision(1).HasValue());
            REQUIRE(h.scheduler->CommitAtIntentDispatch(1).HasValue());
            CHECK(resident->evaluations == 1);
            CHECK(other->evaluations == 1);
            CHECK(stagedExecutor->evaluations == 0);
            CHECK(stagedExecutor->cancelled == 0);
        }

        TEST_CASE("AI declared modes preserve stable identity or authored priority independent of registration order",
                  "[unit][ai][scheduler]") {
            for (const auto mode : {AiSchedulingMode::Deterministic, AiSchedulingMode::BestEffort}) {
                for (const bool reverse : {false, true}) {
                    Harness h({.mode = mode});
                    std::vector<std::uint64_t> order;
                    auto a = h.Register(reverse ? 2 : 0);
                    auto b = h.Register(reverse ? 0 : 2);
                    auto urgent = h.Register(1, {.priority = AiTaskPriority::Urgent});
                    a->order = b->order = urgent->order = &order;
                    REQUIRE(h.scheduler->EvaluateAtDecision(1).HasValue());
                    CHECK(order == (mode == AiSchedulingMode::Deterministic ? std::vector<std::uint64_t>{0, 1, 2}
                                                                            : std::vector<std::uint64_t>{1, 0, 2}));
                    CHECK(a->committed == 0);
                    REQUIRE(h.scheduler->CommitAtIntentDispatch(1).HasValue());
                    CHECK(a->committed == 1);
                    REQUIRE(h.scheduler->CommitAtIntentDispatch(1).HasValue());
                    CHECK(a->committed == 1);
                    ExpectError(h.scheduler->EvaluateAtDecision(1), AIErrors::SchedulerPhaseInvalid);
                    if (mode == AiSchedulingMode::Deterministic) {
                        const auto next = h.scheduler->EvaluateAtDecision(2);
                        REQUIRE(next.HasValue());
                        CHECK(next.Value().evaluated == 3);
                        CHECK(next.Value().deferred == 0);
                        CHECK(a->evaluations == 2);
                        CHECK(b->evaluations == 2);
                        CHECK(urgent->evaluations == 2);
                    }
                }
            }
        }

        TEST_CASE("AI deterministic admission rejects cadence and aggregate oversubscription before a tick", "[unit][ai][scheduler]") {
            for (const auto dimension : {0, 1, 2}) {
                auto limits =
                    AiTaskSchedulerSettings{.maximumAgents = 4, .evaluationsPerTick = 4, .workUnitsPerTick = 4, .commandsPerTick = 4};
                if (dimension == 0)
                    limits.evaluationsPerTick = 1;
                if (dimension == 1)
                    limits.workUnitsPerTick = 1;
                if (dimension == 2)
                    limits.commandsPerTick = 1;
                Harness h(limits);
                const AiAgentSchedulePolicy policy{.workUnitsPerTick = 1, .commandsPerTick = 1};
                auto first = h.Register(0, policy);
                auto extra = std::make_shared<Probe>();
                ExpectError(h.scheduler->Register(h.Handle(1), MakeIdentity<AgentId>(2), policy, h.image, extra),
                            AIErrors::SchedulerBudgetExhausted);
                auto cadence = policy;
                cadence.intervalTicks = 2;
                ExpectError(h.scheduler->Register(h.Handle(1), MakeIdentity<AgentId>(2), cadence, h.image, extra),
                            AIErrors::SchedulerPolicyInvalid);
                const auto tick = h.scheduler->EvaluateAtDecision(1);
                REQUIRE(tick.HasValue());
                CHECK(tick.Value().evaluated == 1);
                CHECK(tick.Value().deferred == 0);
                CHECK(first->evaluations == 1);
                CHECK(extra->evaluations == 0);
                ExpectError(h.scheduler->EvaluateAtDecision(2), AIErrors::SchedulerPhaseInvalid);
                REQUIRE(h.scheduler->CommitAtIntentDispatch(1).HasValue());
                ExpectError(h.scheduler->EvaluateAtDecision(3), AIErrors::SchedulerPhaseInvalid);
                const auto next = h.scheduler->EvaluateAtDecision(2);
                REQUIRE(next.HasValue());
                CHECK(next.Value().evaluated == 1);
                CHECK(first->evaluations == 2);
            }
        }

        TEST_CASE("AI deterministic command exhaustion fails the next tick explicitly instead of skipping its agent",
                  "[unit][ai][scheduler]") {
            Harness h({.workUnitsPerTick = 3, .commandsPerTick = 2});
            auto probe = h.Register(0, {.workUnitsPerTick = 3, .commandsPerTick = 2});
            probe->remaining = 3;
            REQUIRE(h.scheduler->EvaluateAtDecision(1).HasValue());
            const auto commit = h.scheduler->CommitAtIntentDispatch(1);
            REQUIRE(commit.HasValue());
            CHECK(commit.Value().exhausted == 1);
            CHECK(probe->committed == 2);
            ExpectError(h.scheduler->EvaluateAtDecision(2), AIErrors::SchedulerBudgetExhausted);
            CHECK(probe->evaluations == 1);
            CHECK(probe->intents == 1);
            REQUIRE(h.scheduler->CommitAtIntentDispatch(1).HasValue());
            CHECK(probe->committed == 2);  // An exhausted tick cannot borrow the next tick's command allowance.
        }

        TEST_CASE("Event-only AI decisions stay idle until woken and retain bounded unfinished work", "[unit][ai][scheduler]") {
            const bool reduced = GENERATE(false, true);
            AiTaskSchedulerSettings settings{.workUnitsPerTick = 3, .commandsPerTick = 3, .mode = AiSchedulingMode::BestEffort};
            if (reduced)
                settings.simulationProfile = AiDecisionSimulationProfile{10, 20, 30, 3, 1};
            Harness h(settings);
            auto reactive = h.Register(0, {.intervalTicks = 0, .workUnitsPerTick = 3, .commandsPerTick = 3});
            if (reduced)
                REQUIRE(h.scheduler->SetRelevanceAtSafePoint(h.Handle(0), {.anchorDistanceMillimeters = 15}).HasValue());
            const auto runTick = [&](const std::uint64_t tick) {
                const auto result = h.scheduler->EvaluateAtDecision(tick);
                REQUIRE(result.HasValue());
                REQUIRE(h.scheduler->CommitAtIntentDispatch(tick).HasValue());
                return result.Value();
            };

            CHECK(runTick(1).evaluated == 1);
            CHECK(reactive->reasons.activation);
            CHECK_FALSE(reactive->reasons.polling);
            for (std::uint64_t tick = 2; tick <= 20; ++tick) {
                const auto idle = runTick(tick);
                CHECK(idle.evaluated == 0);
                CHECK(idle.workUnits == 0);
            }

            reactive->remaining = 4;
            REQUIRE(h.scheduler->Wake(h.Handle(0), {.blackboard = true}).HasValue());
            REQUIRE(h.scheduler->Wake(h.Handle(0), {.perception = true, .task = true}).HasValue());
            const auto admitted = runTick(21);
            CHECK(admitted.evaluated == 1);
            CHECK(admitted.workUnits == 3);
            CHECK(reactive->reasons.blackboard);
            CHECK(reactive->reasons.perception);
            CHECK(reactive->reasons.task);
            CHECK_FALSE(reactive->reasons.polling);
            CHECK(reactive->remaining == 1);
            CHECK(runTick(22).evaluated == 1);
            CHECK(reactive->reasons.explicitRequest);
            CHECK(reactive->remaining == 0);
            CHECK(runTick(23).evaluated == 0);
        }

        TEST_CASE("AI starvation promotion gives bounded service under sustained urgent traffic", "[unit][ai][scheduler]") {
            Harness h({.evaluationsPerTick = 1, .starvationTicks = 2, .mode = AiSchedulingMode::BestEffort});
            auto urgent = h.Register(0, {.priority = AiTaskPriority::Urgent});
            auto background = h.Register(1, {.priority = AiTaskPriority::Background});
            for (std::uint64_t tick = 1; tick <= 3; ++tick) {
                auto evaluated = h.scheduler->EvaluateAtDecision(tick);
                REQUIRE(evaluated.HasValue());
                REQUIRE(h.scheduler->CommitAtIntentDispatch(tick).HasValue());
                if (tick == 3) {
                    CHECK(evaluated.Value().starved == 1);
                    CHECK(background->evaluations == 1);
                }
            }
            CHECK(urgent->evaluations == 2);
        }

        TEST_CASE("AI dispatch starvation measures how long the intent has been ready", "[unit][ai][scheduler]") {
            Harness h({.evaluationsPerTick = 2, .commandsPerTick = 1, .starvationTicks = 1, .mode = AiSchedulingMode::BestEffort});
            const auto urgent = h.Register(0, {.priority = AiTaskPriority::Urgent, .intervalTicks = 10, .commandsPerTick = 1});
            const auto olderIntent = h.Register(1, {.priority = AiTaskPriority::Background, .intervalTicks = 10, .commandsPerTick = 1});
            const auto delayedDecision = h.Register(2, {.intervalTicks = 10, .commandsPerTick = 1});

            REQUIRE(h.scheduler->EvaluateAtDecisionWithPausedAgent(1, h.Handle(2)).HasValue());
            REQUIRE(h.scheduler->CommitAtIntentDispatch(1).HasValue());
            REQUIRE(urgent->committed == 1);
            REQUIRE(olderIntent->intents == 1);
            REQUIRE(delayedDecision->evaluations == 0);

            REQUIRE(h.scheduler->EvaluateAtDecision(2).HasValue());
            REQUIRE(delayedDecision->intents == 1);
            const auto dispatch = h.scheduler->CommitAtIntentDispatch(2);
            REQUIRE(dispatch.HasValue());
            CHECK(dispatch.Value().commands == 1);
            CHECK(olderIntent->committed == 1);
            CHECK(delayedDecision->committed == 0);

            REQUIRE(h.scheduler->EvaluateAtDecision(3).HasValue());
            REQUIRE(h.scheduler->CommitAtIntentDispatch(3).HasValue());
            CHECK(delayedDecision->committed == 1);
        }

        TEST_CASE("AI same tick calls and wake floods cannot replenish work or grow admission", "[unit][ai][scheduler]") {
            Harness h({.maximumAgents = 1,
                       .evaluationsPerTick = 1,
                       .workUnitsPerTick = 3,
                       .commandsPerTick = 2,
                       .mode = AiSchedulingMode::BestEffort});
            auto probe = h.Register(0, {.workUnitsPerTick = 3, .commandsPerTick = 2});
            probe->remaining = 7;
            for (std::size_t i = 0; i < 10'000; ++i)
                REQUIRE(h.scheduler->Wake(h.Handle(0), {.perception = true, .task = true}).HasValue());
            const auto first = h.scheduler->EvaluateAtDecision(1);
            REQUIRE(first.HasValue());
            CHECK(first.Value().workUnits == 3);
            CHECK(first.Value().exhausted == 1);
            CHECK(probe->reasons.perception);
            CHECK(probe->reasons.task);
            CHECK(probe->remaining == 4);
            REQUIRE(h.scheduler->EvaluateAtDecision(1).HasValue());
            CHECK(probe->remaining == 4);
            const auto commit = h.scheduler->CommitAtIntentDispatch(1);
            REQUIRE(commit.HasValue());
            CHECK(commit.Value().commands == 2);
            CHECK(probe->committed == 2);
            REQUIRE(h.scheduler->EvaluateAtDecision(2).HasValue());
            CHECK(probe->remaining == 4);  // Pending commands fence overwrite of a bounded result batch.
            REQUIRE(h.scheduler->CommitAtIntentDispatch(2).HasValue());
            CHECK(probe->committed == 3);
            REQUIRE(h.scheduler->EvaluateAtDecision(3).HasValue());
            CHECK(probe->remaining == 1);
            REQUIRE(h.scheduler->CommitAtIntentDispatch(3).HasValue());
            auto extra = std::make_shared<Probe>();
            ExpectError(h.scheduler->Register(h.Handle(1), MakeIdentity<AgentId>(2), {.workUnitsPerTick = 3, .commandsPerTick = 2}, h.image,
                                              extra),
                        AIErrors::AgentCapacityExceeded);
        }

        TEST_CASE("AI frequency coalesces missed intervals and handles clock exhaustion", "[unit][ai][scheduler]") {
            Harness h({.mode = AiSchedulingMode::BestEffort});
            auto probe = h.Register(0, {.intervalTicks = 10});
            REQUIRE(h.scheduler->EvaluateAtDecision(1).HasValue());
            REQUIRE(h.scheduler->CommitAtIntentDispatch(1).HasValue());
            REQUIRE(h.scheduler->EvaluateAtDecision(9).HasValue());
            CHECK(probe->evaluations == 1);
            REQUIRE(h.scheduler->CommitAtIntentDispatch(9).HasValue());
            REQUIRE(h.scheduler->EvaluateAtDecision(31).HasValue());
            CHECK(probe->evaluations == 2);
            REQUIRE(h.scheduler->CommitAtIntentDispatch(31).HasValue());
            REQUIRE(h.scheduler->Wake(h.Handle(0), {.blackboard = true}).HasValue());
            REQUIRE(h.scheduler->EvaluateAtDecision(32).HasValue());
            CHECK(probe->evaluations == 3);
            REQUIRE(h.scheduler->CommitAtIntentDispatch(32).HasValue());
            ExpectError(h.scheduler->EvaluateAtDecision(31), AIErrors::SchedulerPhaseInvalid);
            const auto maximum = std::numeric_limits<std::uint64_t>::max();
            REQUIRE(h.scheduler->EvaluateAtDecision(maximum).HasValue());
            REQUIRE(h.scheduler->CommitAtIntentDispatch(maximum).HasValue());
            ExpectError(h.scheduler->EvaluateAtDecision(0), AIErrors::SchedulerPhaseInvalid);
        }

        TEST_CASE("AI cancellation fences pending intents and failure preserves its original error", "[unit][ai][scheduler]") {
            Harness h;
            CancellationSource cancellation;
            auto probe = h.Register(0, {}, cancellation.Token());
            REQUIRE(h.scheduler->EvaluateAtDecision(1).HasValue());
            cancellation.RequestCancellation();
            const auto commit = h.scheduler->CommitAtIntentDispatch(1);
            REQUIRE(commit.HasValue());
            CHECK(commit.Value().cancelled == 1);
            CHECK(probe->committed == 0);
            CHECK(probe->cancelled == 1);
            auto failing = h.Register(1);
            failing->fail = true;
            const auto report = h.scheduler->EvaluateAtDecision(2);
            REQUIRE(report.HasValue());
            REQUIRE(report.Value().firstFailure);
            CHECK(report.Value().firstFailure->code.Value() == AIErrors::CapabilityUnavailable.code.Value());
            REQUIRE(report.Value().firstFailureOrigin);
            CHECK(report.Value().firstFailureOrigin->agent == h.Handle(1));
            CHECK(report.Value().firstFailureOrigin->phase == AiSchedulingFailurePhase::Evaluate);
            CHECK(h.scheduler->CompletedReportAtSafePoint() == nullptr);
            REQUIRE(h.scheduler->CommitAtIntentDispatch(2).HasValue());
            CHECK(failing->committed == 0);
            h.scheduler->Shutdown();
            h.scheduler->Shutdown();
            ExpectError(h.scheduler->EvaluateAtDecision(3), AIErrors::SchedulerPhaseInvalid);
            ExpectError(h.scheduler->Wake(h.Handle(1), {.task = true}), AIErrors::TaskContextInvalid);
        }

        TEST_CASE("The completed AI report identifies a failed commit and clears its origin on the next clean tick",
                  "[unit][ai][scheduler]") {
            Harness h;
            auto probe = h.Register(0);
            probe->failCommit = true;
            REQUIRE(h.scheduler->EvaluateAtDecision(1).HasValue());
            REQUIRE(h.scheduler->CommitAtIntentDispatch(1).HasValue());
            const auto *completed = h.scheduler->CompletedReportAtSafePoint();
            REQUIRE(completed);
            REQUIRE(completed->firstFailureOrigin);
            CHECK(completed->firstFailureOrigin->agent == h.Handle(0));
            CHECK(completed->firstFailureOrigin->identity == MakeIdentity<AgentId>(1));
            CHECK(completed->firstFailureOrigin->phase == AiSchedulingFailurePhase::Commit);
            probe->failCommit = false;
            REQUIRE(h.scheduler->EvaluateAtDecision(2).HasValue());
            CHECK(h.scheduler->CompletedReportAtSafePoint() == nullptr);
            REQUIRE(h.scheduler->CommitAtIntentDispatch(2).HasValue());
            REQUIRE(h.scheduler->CompletedReportAtSafePoint());
            CHECK_FALSE(h.scheduler->CompletedReportAtSafePoint()->firstFailureOrigin);
        }

        TEST_CASE("AI cancellation published after ordering prevents a later peer from evaluating", "[unit][ai][scheduler]") {
            Harness h;
            CancellationSource cancellation;
            auto first = h.Register(0, {.priority = AiTaskPriority::Urgent});
            auto peer = h.Register(1, {}, cancellation.Token());
            first->cancelPeer = &cancellation;
            const auto report = h.scheduler->EvaluateAtDecision(1);
            REQUIRE(report.HasValue());
            CHECK(report.Value().evaluated == 1);
            CHECK(report.Value().cancelled == 1);
            CHECK(peer->evaluations == 0);
            CHECK(peer->cancelled == 1);
            REQUIRE(h.scheduler->CommitAtIntentDispatch(1).HasValue());
            CHECK(peer->committed == 0);
        }

        TEST_CASE("AI reactive wake sampling stops across owner shutdown or agent cancellation", "[unit][ai][scheduler]") {
            Harness h({.maximumAgents = 2, .evaluationsPerTick = 2, .mode = AiSchedulingMode::BestEffort});
            CancellationSource cancellation;
            // Direct registration fills the last unused slot, so the second registration is sampled first.
            const auto peer = h.Register(1, {.intervalTicks = 0});
            const auto first = h.Register(0, {.intervalTicks = 0}, cancellation.Token());
            REQUIRE(h.scheduler->EvaluateAtDecision(1).HasValue());
            REQUIRE(h.scheduler->CommitAtIntentDispatch(1).HasValue());
            first->deadlineReads = first->taskWakeReads = 0;
            peer->deadlineReads = peer->taskWakeReads = 0;
            peer->remaining = 1;
            REQUIRE(h.scheduler->Wake(h.Handle(1), {.explicitRequest = true}).HasValue());
            const auto shutdown = GENERATE(false, true);
            const auto duringDeadline = GENERATE(false, true);
            auto &callback = duringDeadline ? first->onDeadline : first->onTaskWake;
            callback = [&] {
                if (shutdown)
                    h.scheduler->Shutdown();
                else
                    cancellation.RequestCancellation();
            };

            const auto report = h.scheduler->EvaluateAtDecision(2);
            REQUIRE(report.HasValue());
            CHECK(first->deadlineReads == 1);
            CHECK(first->taskWakeReads == (duringDeadline ? 0 : 1));
            CHECK(first->evaluations == 1);
            CHECK(first->cancelled == 1);
            if (shutdown) {
                CHECK(peer->deadlineReads == 0);
                CHECK(peer->taskWakeReads == 0);
                CHECK(peer->evaluations == 1);
                CHECK(peer->cancelled == 1);
                ExpectError(h.scheduler->CommitAtIntentDispatch(2), AIErrors::SchedulerPhaseInvalid);
            } else {
                CHECK(report.Value().cancelled == 1);
                CHECK(peer->evaluations == 2);
                REQUIRE(h.scheduler->CommitAtIntentDispatch(2).HasValue());
                CHECK(peer->committed == 2);
            }
        }

        TEST_CASE("AI callback cancellation retains charged work and fences pending commit", "[unit][ai][scheduler]") {
            for (const bool duringCommit : {false, true}) {
                Harness h;
                CancellationSource cancellation;
                auto probe = h.Register(0, {}, cancellation.Token());
                if (duringCommit)
                    probe->cancelAtCommit = &cancellation;
                else
                    probe->cancelPeer = &cancellation;
                auto evaluated = h.scheduler->EvaluateAtDecision(1);
                REQUIRE(evaluated.HasValue());
                CHECK(evaluated.Value().workUnits == 64);
                CHECK(evaluated.Value().evaluated == 1);
                auto commit = h.scheduler->CommitAtIntentDispatch(1);
                REQUIRE(commit.HasValue());
                CHECK(commit.Value().cancelled == 1);
                CHECK(commit.Value().commands == (duringCommit ? 16 : 0));
                CHECK(probe->cancelled == 1);
                CHECK(probe->committed == 0);
            }
        }

        TEST_CASE("AI callback shutdown is deferred until callback return without committing intents", "[unit][ai][scheduler]") {
            Harness h;
            auto probe = h.Register(0);
            probe->stop = true;
            REQUIRE(h.scheduler->EvaluateAtDecision(1).HasValue());
            CHECK(probe->cancelled == 1);
            CHECK(probe->committed == 0);
            ExpectError(h.scheduler->CommitAtIntentDispatch(1), AIErrors::SchedulerPhaseInvalid);
        }

        struct Worker final : IAiBudgetedTaskJob {
            std::atomic<std::size_t> *steps{};

            explicit Worker(std::atomic<std::size_t> &count) : IAiBudgetedTaskJob(2), steps(&count) {}

            Result<void> RunSlice(const AiTaskOperationContext &, const CancellationToken &cancellation,
                                  AiWorkBudget &budget) const override {
                for (std::size_t i = 0; i < 3; ++i) {
                    if (cancellation.IsCancellationRequested())
                        return JobCancelled();
                    if (!budget.Consume())
                        break;
                    ++*steps;
                }
                return Result<void>::Success();
            }
        };

        TEST_CASE("Budgeted AI workers reject every revoked ancestor before and after their slice", "[unit][ai][scheduler][jobs]") {
            struct Slice final : IAiBudgetedTaskJob {
                CancellationSource &source;
                mutable std::size_t calls{};

                explicit Slice(CancellationSource &cancellation) : IAiBudgetedTaskJob(1), source(cancellation) {}

                Result<void> RunSlice(const AiTaskOperationContext &, const CancellationToken &, AiWorkBudget &) const override {
                    ++calls;
                    source.RequestCancellation();
                    return Result<void>::Success();
                }
            };

            CancellationSource source;
            AiTaskOperationContext operation;
            CancellationToken job;
            SECTION("operation") {
                operation.cancellation = source.Token();
            }
            SECTION("capability") {
                operation.capabilityCancellation = source.Token();
            }
            SECTION("owner") {
                operation.ownerCancellation = source.Token();
            }
            SECTION("Foundation job") {
                job = source.Token();
            }
            Slice work{source};
            auto late = work.Run(operation, job);
            REQUIRE(late.HasError());
            CHECK(IsJobCancelled(late.ErrorValue()));
            CHECK(work.calls == 1);
            auto early = work.Run(operation, job);
            REQUIRE(early.HasError());
            CHECK(IsJobCancelled(early.ErrorValue()));
            CHECK(work.calls == 1);
        }

        TEST_CASE("AI workers consume the declared owner allowance and retain canonical task failure", "[unit][ai][scheduler][jobs]") {
            using namespace BehaviorTreeAsyncTestSupport;
            for (const auto mode : {AiSchedulingMode::Deterministic, AiSchedulingMode::BestEffort}) {
                Harness h({.mode = mode});
                StartedTask task;
                auto probe = std::make_shared<Probe>();
                const auto continuation = task.async->continuations[1];
                auto scheduler = AiTaskScheduler::Create(h.jobs, continuation.Operation().agent.incarnation, {.mode = mode});
                REQUIRE(scheduler.HasValue());
                auto owned = std::move(scheduler).Value();
                probe->scheduler = owned.get();
                probe->continuation = continuation;
                std::atomic<std::size_t> steps{};
                probe->worker.emplace(h.image, std::make_shared<Worker>(steps));
                probe->attempts = 2;
                REQUIRE(owned->Register(continuation.Operation().agent, MakeIdentity<AgentId>(1), {}, h.image, probe).HasValue());
                auto report = owned->EvaluateAtDecision(1);
                REQUIRE(report.HasValue());
                REQUIRE(probe->rejection);
                CHECK(probe->rejection->code.Value() == (mode == AiSchedulingMode::Deterministic
                                                             ? AIErrors::SchedulerWorkerUnsupported.code.Value()
                                                             : AIErrors::TaskCapacityExceeded.code.Value()));
                h.jobs.Shutdown(ShutdownPolicy::Drain);
                REQUIRE(owned->CommitAtIntentDispatch(1).HasValue());
                REQUIRE(owned->EvaluateAtDecision(2).HasValue());
                if (mode == AiSchedulingMode::BestEffort) {
                    CHECK(steps == 2);
                    CHECK(task.fixture.Evaluate(*task.instance, 2) == AiTaskState::Failed);
                    auto terminal = task.instance->TaskResult(BehaviorTreeTestSupport::Id(1));
                    REQUIRE(terminal.HasValue());
                    REQUIRE(terminal.Value());
                    CHECK(terminal.Value()->failure->cause.code.Value() == AIErrors::SchedulerBudgetExhausted.code.Value());
                } else {
                    CHECK(steps == 0);
                    CHECK(report.Value().workerSubmissions == 0);
                }
            }
        }

        TEST_CASE("A failed periodic dispatch cannot retry cancelled work ahead of its cadence", "[unit][ai][scheduler][failure]") {
            Harness h({.mode = AiSchedulingMode::BestEffort});
            const auto probe = h.Register(0, {.intervalTicks = 5, .workUnitsPerTick = 1});
            probe->remaining = 2;
            REQUIRE(h.scheduler->EvaluateAtDecision(1).Value().exhausted == 1);
            const bool failed = GENERATE(false, true);
            probe->failCommit = failed;
            REQUIRE(h.scheduler->CommitAtIntentDispatch(1).Value().failed == static_cast<std::size_t>(failed));
            probe->failCommit = false;
            CHECK(probe->cancelled == static_cast<std::size_t>(failed));
            CHECK(h.scheduler->EvaluateAtDecision(2).Value().evaluated == static_cast<std::size_t>(!failed));
            REQUIRE(h.scheduler->CommitAtIntentDispatch(2).HasValue());
            CHECK(probe->remaining == static_cast<std::size_t>(failed));
            if (failed) {
                REQUIRE(h.scheduler->EvaluateAtDecision(6).Value().evaluated == 1);
                CHECK(probe->reasons.polling);
                CHECK_FALSE(probe->reasons.explicitRequest);
                REQUIRE(h.scheduler->CommitAtIntentDispatch(6).HasValue());
                CHECK(probe->committed == 1);
            } else {
                CHECK(probe->reasons.explicitRequest);
                CHECK(probe->committed == 2);
            }
        }

        TEST_CASE("Failed AI slices suppress worker results before recovery while peers keep running",
                  "[unit][ai][scheduler][jobs][failure]") {
            using namespace BehaviorTreeAsyncTestSupport;
            const auto phase = GENERATE(AiSchedulingFailurePhase::Evaluate, AiSchedulingFailurePhase::Commit);
            StartedTask task;
            const auto continuation = task.async->continuations[1];
            const auto agent = continuation.Operation().agent;
            const AgentHandle peer{agent.incarnation, {agent.slot.index + 1, 1}};
            std::atomic<std::size_t> steps{};
            JobSystem jobs({.workerCount = 1, .maxQueuedJobs = 4});
            auto scheduler = AiTaskScheduler::Create(jobs, agent.incarnation, {.mode = AiSchedulingMode::BestEffort}).Value();
            const auto image = std::make_shared<int>(1);
            const auto probe = std::make_shared<Probe>();
            const auto healthy = std::make_shared<Probe>();
            probe->scheduler = scheduler.get();
            probe->continuation = continuation;
            probe->worker.emplace(image, std::make_shared<Worker>(steps));
            probe->fail = phase == AiSchedulingFailurePhase::Evaluate;
            probe->failCommit = phase == AiSchedulingFailurePhase::Commit;
            REQUIRE(scheduler->Register(agent, MakeIdentity<AgentId>(1), {}, image, probe).HasValue());
            REQUIRE(scheduler->Register(peer, MakeIdentity<AgentId>(2), {}, image, healthy).HasValue());
            REQUIRE(scheduler->EvaluateAtDecision(1).Value().workerSubmissions == 1);
            jobs.Shutdown(ShutdownPolicy::Drain);
            if (probe->failCommit)
                REQUIRE(steps == 2);
            const auto report = scheduler->CommitAtIntentDispatch(1).Value();
            CHECK(report.failed == 1);
            REQUIRE(report.firstFailureOrigin);
            CHECK(report.firstFailureOrigin->agent == agent);
            CHECK(report.firstFailureOrigin->phase == phase);
            CHECK(probe->cancelled == 1);
            CHECK(healthy->committed == 1);
            CHECK(healthy->cancelled == 0);

            probe->worker.reset();
            probe->fail = probe->failCommit = false;
            probe->remaining = 1;
            REQUIRE(scheduler->EvaluateAtDecision(2).HasValue());
            CHECK(scheduler->CommitAtIntentDispatch(2).Value().failed == 0);
            CHECK(probe->committed == 1);
            CHECK(task.fixture.Evaluate(*task.instance, 2) == AiTaskState::Running);
            CHECK_FALSE(task.instance->TaskResult(BehaviorTreeTestSupport::Id(1)).Value());
        }

        TEST_CASE("AI population retirement drops a completed worker result before the replacement evaluates",
                  "[unit][ai][scheduler][jobs][lifetime]") {
            using namespace BehaviorTreeAsyncTestSupport;
            StartedTask task;
            const auto continuation = task.async->continuations[1];
            const auto retired = continuation.Operation().agent;
            const AgentHandle next{retired.incarnation, {retired.slot.index, retired.slot.generation + 1}};
            JobSystem jobs({.workerCount = 1, .maxQueuedJobs = 4});
            auto scheduler = AiTaskScheduler::Create(jobs, retired.incarnation, {.mode = AiSchedulingMode::BestEffort}).Value();
            const auto image = std::make_shared<int>(1);
            const auto old = std::make_shared<Probe>();
            old->scheduler = scheduler.get();
            old->continuation = continuation;
            std::atomic<std::size_t> steps{};
            old->worker.emplace(image, std::make_shared<Worker>(steps));
            const auto identity = MakeIdentity<AgentId>(1);
            REQUIRE(scheduler->Register(retired, identity, {}, image, old).HasValue());
            REQUIRE(scheduler->EvaluateAtDecision(1).HasValue());
            REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());
            jobs.Shutdown(ShutdownPolicy::Drain);
            REQUIRE(steps == 2);

            const auto replacement = std::make_shared<Probe>();
            const std::array remove{retired};
            const std::array add{AiScheduledDecisionRegistration{next, identity, {}, image, replacement}};
            auto staged = scheduler->PreparePopulationChange(add, remove);
            REQUIRE(staged.HasValue());
            REQUIRE(staged.Value()->ValidatePublication().HasValue());
            staged.Value()->Publish();
            CHECK(old->cancelled == 0);
            staged.Value()->FinishRetirements();
            staged.Value()->FinishRetirements();
            CHECK(old->cancelled == 1);

            REQUIRE(scheduler->EvaluateAtDecision(2).HasValue());
            REQUIRE(scheduler->CommitAtIntentDispatch(2).HasValue());
            CHECK(replacement->evaluations == 1);
            CHECK(task.fixture.Evaluate(*task.instance, 2) == AiTaskState::Running);
            const auto terminal = task.instance->TaskResult(BehaviorTreeTestSupport::Id(1));
            REQUIRE(terminal.HasValue());
            CHECK_FALSE(terminal.Value());
        }

        struct WorkerSignals final {
            std::binary_semaphore started{0};
            std::binary_semaphore release{0};
            std::atomic<bool> cancelled{};
        };

        struct CancellableWorker final : IAiBudgetedTaskJob {
            std::shared_ptr<WorkerSignals> signals;

            explicit CancellableWorker(std::shared_ptr<WorkerSignals> state) : IAiBudgetedTaskJob(1), signals(std::move(state)) {}

            Result<void> RunSlice(const AiTaskOperationContext &, const CancellationToken &cancellation,
                                  AiWorkBudget &budget) const override {
                if (!budget.Consume())
                    return Result<void>::Failure(MakeError(AIErrors::SchedulerBudgetExhausted));
                signals->started.release();
                signals->release.acquire();  // Test-only worker gate; owner never waits for worker completion.
                signals->cancelled = cancellation.IsCancellationRequested();
                return cancellation.IsCancellationRequested() ? JobCancelled() : Result<void>::Success();
            }
        };

        TEST_CASE("AI scheduler shutdown preserves running worker pins and cancels through Foundation", "[unit][ai][scheduler][jobs]") {
            using namespace BehaviorTreeAsyncTestSupport;
            JobSystem jobs({.workerCount = 1, .maxQueuedJobs = 4});
            StartedTask task;
            const auto continuation = task.async->continuations[1];
            auto created =
                AiTaskScheduler::Create(jobs, continuation.Operation().agent.incarnation, {.mode = AiSchedulingMode::BestEffort});
            REQUIRE(created.HasValue());
            auto scheduler = std::move(created).Value();
            auto probe = std::make_shared<Probe>();
            auto signals = std::make_shared<WorkerSignals>();
            auto image = std::make_shared<int>(7);
            std::weak_ptr<const void> pin = image;
            probe->scheduler = scheduler.get();
            probe->continuation = continuation;
            probe->worker.emplace(image, std::make_shared<CancellableWorker>(signals));
            REQUIRE(scheduler->Register(continuation.Operation().agent, MakeIdentity<AgentId>(1), {}, image, probe).HasValue());
            REQUIRE(scheduler->EvaluateAtDecision(1).HasValue());
            const bool started = signals->started.try_acquire_for(std::chrono::seconds(5));
            CHECK(started);
            scheduler->Shutdown();
            scheduler.reset();
            probe.reset();
            image.reset();
            if (started)
                CHECK_FALSE(pin.expired());
            signals->release.release();
            jobs.Shutdown(ShutdownPolicy::Drain);
            if (started)
                CHECK(signals->cancelled);
            CHECK(pin.expired());
        }

        TEST_CASE("Scene-owned AI scheduler retires decisions on disable, replacement, restore and shutdown",
                  "[unit][ai][scheduler][scene]") {
            JobSystem jobs({.workerCount = 1, .maxQueuedJobs = 4});
            TestSupport::RestoreHarness scene;
            REQUIRE(scene.runtime.ConfigureTaskSchedulerAtSafePoint(jobs).HasValue());
            auto image = std::make_shared<int>(1);
            auto probe = std::make_shared<Probe>();
            REQUIRE(scene.runtime.RegisterDecisionAtSafePoint(scene.handle, {}, image, probe).HasValue());
            auto borrowed = scene.runtime.TaskSchedulerAtSafePoint();
            REQUIRE(borrowed.HasValue());
            REQUIRE(borrowed.Value()->EvaluateAtDecision(1).HasValue());
            auto state = scene.runtime.CaptureCanonicalState(scene.scene->View());
            REQUIRE(state.HasValue());
            REQUIRE(scene.runtime.CommitRestoreAtSafePoint(scene.Stage(state.Value())).HasValue());
            CHECK(probe->cancelled == 1);
            ExpectError(scene.runtime.TaskSchedulerAtSafePoint(), AIErrors::RuntimeUnavailable);
            REQUIRE(scene.runtime.ConfigureTaskSchedulerAtSafePoint(jobs).HasValue());
            REQUIRE(scene.runtime.RegisterDecisionAtSafePoint(scene.handle, {}, image, probe).HasValue());
            REQUIRE(scene.runtime.DisableAtSafePoint(scene.handle).HasValue());
            CHECK(probe->cancelled == 2);
            ExpectError(scene.runtime.RegisterDecisionAtSafePoint(scene.handle, {}, image, probe), AIErrors::HandleInvalid);
            scene.runtime.BeginShutdown();
            ExpectError(scene.runtime.TaskSchedulerAtSafePoint(), AIErrors::RuntimeUnavailable);
        }
    }  // namespace
}  // namespace Horo::AI
