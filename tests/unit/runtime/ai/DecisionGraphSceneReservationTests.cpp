#include "AITaskSchedulerTestSupport.h"
#include "AiSceneTestSupport.h"
#include "AllocationProbe.h"
#include "DecisionGraphCompilerTestSupport.h"
#include "Horo/AI/AIReplayEvidence.h"
#include "Horo/AI/AIScenePerceptionSource.h"
#include "Horo/AI/DecisionQueryTask.h"
#include "Horo/AI/EnvironmentQueryGenerators.h"
#include "Horo/AI/EnvironmentQuerySourceCodec.h"
#include "Horo/Assets/AssetProvider.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Foundation/JobSystem.h"
#include "PerceptionSenseTestSupport.h"

#include <algorithm>
#include <array>
#include <bit>
#include <catch2/generators/catch_generators.hpp>
#include <functional>
#include <thread>

namespace Horo::AI {
    namespace {
        using namespace DecisionGraphTestSupport;

        /** @brief Builds one scored action against the real scalar schema used by its Scene owner. */
        DecisionGraphSource UtilitySource() {
            const auto key = MakeIdentity<BlackboardKeyId>(101);
            UtilityDecisionSource body;
            body.root = Node(1);
            body.requirements = {{.key = key, .kind = BlackboardValueKind::Scalar, .source = Location()}};
            UtilityDecisionOption option;
            option.option = {Node(2), MakeIdentity<TaskId>(5002), 1, 0, {{.key = key}}};
            option.provider = {.id = Node(2), .type = Type(501), .descriptorVersion = {1, 1}, .source = Location()};
            body.options.push_back(std::move(option));
            return {Graph(1), 1, SchemaId(), {1, 1}, Location(), {}, std::move(body)};
        }

        /** @brief Publishes the exact compiler schema and bindings through the production Scene owner. */
        TestSupport::ActivationFixture SceneFixture(const Fixture &fixture, const CookedDecisionPlan &plan) {
            auto scene = TestSupport::MakeFixture(1, 11, 7, 0);
            scene.schema = fixture.schema;
            scene.plan = plan.Graphs()[plan.Occurrences()[0].plan].bindings;
            scene.descriptor.blackboardSchema = scene.schema;
            scene.descriptor.decisionPlan = scene.plan;
            scene.descriptor.decisionAsset = plan.Root();
            scene.descriptor.decisionKind = scene.plan->Kind();
            scene.agent.controller->blackboardSchema = scene.schema->Identity();
            scene.agent.controller->decisionAsset = plan.Root();
            scene.agent.controller->decisionKind = scene.plan->Kind();
            return scene;
        }

        /** @brief Feeds the real scheduler's allowance and exact Scene snapshot to the cooked evaluator. */
        class ScheduledTreeProbe final : public IAiScheduledDecision {
        public:
            ScheduledTreeProbe(const AiSceneRuntime &runtime, std::unique_ptr<DecisionGraphInstance> tree)
                : runtime_(runtime), tree_(std::move(tree)) {}

            Result<AiSliceOutcome> Evaluate(const AiDecisionSliceContext &context, AiWorkBudget &budget) noexcept override {
                const auto snapshot = runtime_.CaptureDecisionSnapshotAtSafePoint(context.agent);
                if (snapshot.HasError())
                    return Result<AiSliceOutcome>::Failure(snapshot.ErrorValue());
                const auto stepped = tree_->StepBudgeted({context.tick, snapshot.Value().Binding(), snapshot.Value(), {}}, budget);
                if (stepped.HasError())
                    return Result<AiSliceOutcome>::Failure(stepped.ErrorValue());
                return Result<AiSliceOutcome>::Success(stepped.Value() ? AiSliceOutcome::Complete : AiSliceOutcome::BudgetExhausted);
            }

            Result<bool> Commit(const AiDecisionSliceContext &, AiWorkBudget &) noexcept override {
                return Result<bool>::Success(true);
            }

            void Cancel() noexcept override {
                static_cast<void>(tree_->Cancel(AiTaskCancellationReason::AgentGenerationRetired));
            }

        private:
            const AiSceneRuntime &runtime_;
            std::unique_ptr<DecisionGraphInstance> tree_;
        };

        TEST_CASE("Scene scheduler grants a complete cooked tree slice before starting its real provider task",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture fixture;
            const std::array sources{TaskTree(11)};
            const auto compiled = fixture.Compile(sources, 11);
            const auto encoded = DecisionPlanCodec::EncodeCooked(*compiled);
            REQUIRE(encoded.HasValue());
            auto decoded = DecisionPlanCodec::DecodeCooked(encoded.Value(), fixture.Environment());
            REQUIRE(decoded.HasValue());
            const auto plan = std::move(decoded).Value().plan;
            REQUIRE(plan);
            const auto required = plan->MaximumDecisionWorkUnits();
            REQUIRE(required);
            REQUIRE(*required > 1);

            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto scene = SceneFixture(fixture, *plan);
            scene.descriptor.cookedPlan = plan;
            auto publication = TestSupport::Publish(runtime, scene);
            REQUIRE(runtime.ConfigureTaskSchedulerAtSafePoint(jobs).HasValue());
            auto scheduler = runtime.TaskSchedulerAtSafePoint();
            REQUIRE(scheduler.HasValue());
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            const auto taskDefinition = TestSupport::MakeIdentity<TaskId>(9000);
            const auto parent = runtime.StartTaskAtSafePoint(agent, taskDefinition);
            REQUIRE(parent.HasValue());
            auto reservation = runtime.ReserveDecisionTaskSlotsAtSafePoint(agent, static_cast<std::uint32_t>(plan->Storage().taskSlots));
            REQUIRE(reservation.HasValue());
            auto tree = DecisionGraphInstance::Create(plan, fixture.providers, std::move(reservation).Value(),
                                                      {taskDefinition, parent.Value(), agent});
            REQUIRE(tree.HasValue());

            const auto snapshot = runtime.CaptureDecisionSnapshotAtSafePoint(agent);
            REQUIRE(snapshot.HasValue());
            AiWorkBudget insufficient{*required - 1};
            DecisionStepTrace deniedEvidence;
            const auto denied =
                tree.Value()->StepBudgetedWithTrace({1, snapshot.Value().Binding(), snapshot.Value(), {}}, insufficient, deniedEvidence);
            REQUIRE(denied.HasValue());
            CHECK_FALSE(denied.Value());
            CHECK(deniedEvidence.Header().tick == 0);
            CHECK(deniedEvidence.Records().empty());
            CHECK(insufficient.Exhausted());
            CHECK(insufficient.Remaining() == *required - 1);
            CHECK(fixture.probe.starts == 0);

            bool admitted = true;
            SECTION("scheduler allocates the full bound and evaluates the same untouched tick") {}
            SECTION("scheduler reports exhaustion without starting, resuming or publishing a task") {
                admitted = false;
            }
            const AiAgentSchedulePolicy policy{.workUnitsPerTick = admitted ? *required : *required - 1};
            auto executor = std::make_shared<ScheduledTreeProbe>(runtime, std::move(tree).Value());
            REQUIRE(runtime.RegisterDecisionAtSafePoint(agent, policy, fixture.providerOwner, executor).HasValue());
            const auto report = scheduler.Value()->EvaluateAtDecision(1);
            REQUIRE(report.HasValue());
            CHECK(report.Value().failed == 0);
            CHECK(report.Value().exhausted == (admitted ? 0 : 1));
            CHECK(fixture.probe.starts == (admitted ? 1 : 0));
            CHECK(fixture.probe.resumes == 0);
            REQUIRE(scheduler.Value()->CommitAtIntentDispatch(1).HasValue());
            REQUIRE(runtime.DisableAtSafePoint(agent).HasValue());
            CHECK(fixture.probe.aborts == (admitted ? 1 : 0));
            CHECK(fixture.probe.cleanups == (admitted ? 1 : 0));
        }

        TEST_CASE("Scene budgets State Machine calls and retires their active descendants on replacement",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            auto root = CallTree(1, 2, DecisionPlanKind::StateMachine);
            root.executionTask = MakeIdentity<TaskId>(9000);
            const std::array sources{root, CallingMachine(2, 3, DecisionPlanKind::BehaviorTree), TaskTree(3)};
            const auto plan = fixture.Compile(sources, 1);
            const auto allowance = plan->MaximumDecisionWorkUnits();
            REQUIRE(allowance.has_value());
            auto source = TaskTree(1);
            source.executionTask = root.executionTask;
            const auto replacement = fixture.Compile(std::span{&source, 1}, 1);
            REQUIRE(*allowance > replacement->MaximumDecisionWorkUnits().value());

            const auto graph = fixture.Instance(plan);
            const auto board = fixture.blackboard->Snapshot().Value();
            AiWorkBudget shortBudget{*allowance - 1};
            const auto denied = graph->StepBudgeted({1, fixture.binding, board, {}}, shortBudget);
            REQUIRE(denied.HasValue());
            CHECK_FALSE(denied.Value().has_value());
            CHECK(shortBudget.Remaining() == *allowance - 1);
            CHECK(fixture.probe.starts == 0);

            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {.workUnitsPerTick = *allowance}}).Value();
            auto scene = SceneFixture(fixture, *plan);
            scene.descriptor.cookedPlan = plan;
            auto publication = TestSupport::Publish(runtime, scene);
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            REQUIRE(scheduler->EvaluateAtDecision(1).Value().failed == 0);
            REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());
            REQUIRE(fixture.probe.starts == 1);
            const auto retired = fixture.probe.continuation;
            REQUIRE(retired.IsCurrent());
            REQUIRE(runtime.ReplaceCookedDecisionAtSafePoint(agent, plan, replacement).HasValue());
            CHECK_FALSE(retired.IsCurrent());
            REQUIRE(fixture.probe.abortReasons.size() == 1);
            CHECK(fixture.probe.abortReasons.front() == AiTaskCancellationReason::PlanReplaced);
            CHECK(fixture.probe.cleanups == 1);
            CHECK(fixture.probe.starts == 1);
            REQUIRE(scheduler->EvaluateAtDecision(2).Value().failed == 0);
            REQUIRE(scheduler->CommitAtIntentDispatch(2).HasValue());
            CHECK(fixture.probe.starts == 2);
            CHECK(fixture.probe.resumes == 0);
        }

        TEST_CASE("Agent inspection identifies each active State Machine runner alongside its child task",
                  "[unit][ai][scene][decision_reservation][inspection]") {
            Fixture fixture;
            auto root = ParallelCalls(1, 2, DecisionPlanKind::StateMachine);
            root.executionTask = MakeIdentity<TaskId>(9000);
            const std::array sources{root, CallingMachine(2, 3, DecisionPlanKind::BehaviorTree), TaskTree(3)};
            const auto plan = fixture.Compile(sources, 1);
            auto scene = SceneFixture(fixture, *plan);
            scene.descriptor.cookedPlan = plan;
            Runtime::SceneDefinitionBuilder builder{{7}, {1}};
            builder.Add({.object = {1}, .components = {.aiAgent = scene.agent.agent, .aiController = scene.agent.controller}});
            const auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());
            const auto live = Runtime::RuntimeScene::Create(definition.Value(), scene.binding.scene);
            REQUIRE(live.HasValue());
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            const auto units = plan->MaximumDecisionWorkUnits().value();
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {.workUnitsPerTick = units}}).Value();
            auto publication = TestSupport::Publish(runtime, scene);
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            const auto inspect = [&](std::uint64_t tick) {
                REQUIRE(scheduler->EvaluateAtDecision(tick).Value().failed == 0);
                REQUIRE(scheduler->CommitAtIntentDispatch(tick).HasValue());
                auto captured = runtime.CaptureAgentInspectionAtSafePoint(live.Value()->View(), agent, {});
                REQUIRE(captured.HasValue());
                return std::move(captured).Value();
            };
            const auto active = inspect(1);
            REQUIRE(active.decisionTasks.size() == 4);
            CHECK(active.omittedDecisionTasks == 0);
            REQUIRE(fixture.probe.tasks.size() == 2);
            for (std::size_t index = 0; index < 2; ++index) {
                const auto &runner = active.decisionTasks[index * 2];
                const auto &child = active.decisionTasks[index * 2 + 1];
                CHECK(runner.occurrence.graph == Graph(2));
                CHECK(runner.node == Node(1));
                CHECK(runner.task == sources[1].executionTask);
                CHECK(runner.execution.IsValid());
                CHECK(child.occurrence.parent == runner.occurrence.occurrence);
                CHECK(child.execution == fixture.probe.tasks[index]);
            }
            CHECK(active.decisionTasks[0].execution != active.decisionTasks[2].execution);
            SECTION("the next decision finishes both branches") {
                CHECK(inspect(2).decisionTasks.empty());
                CHECK(fixture.probe.starts == 2);
                CHECK(fixture.probe.resumes == 2);
            }
            SECTION("withdrawn providers cannot report live tasks between decision ticks") {
                fixture.admission->store(false, std::memory_order_release);
                const auto withdrawn = runtime.CaptureAgentInspectionAtSafePoint(live.Value()->View(), agent, {});
                REQUIRE(withdrawn.HasValue());
                CHECK(withdrawn.Value().decisionTasks.empty());
                CHECK(withdrawn.Value().omittedDecisionTasks == 0);
                CHECK(active.decisionTasks.size() == 4);
                CHECK(fixture.probe.resumes == 0);
                CHECK(fixture.probe.aborts == 0);
            }
        }

        TEST_CASE("A suspended cooked decision resumes under the same Scene agent generation",
                  "[ai][decision_reservation][simulation-tier]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            auto root = CallTree(1, 2, DecisionPlanKind::StateMachine);
            root.executionTask = MakeIdentity<TaskId>(9000);
            const std::array sources{root, CallingMachine(2, 3, DecisionPlanKind::BehaviorTree), TaskTree(3)};
            const auto plan = fixture.Compile(sources, 1);
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            const AiTaskSchedulerSettings settings{.mode = AiSchedulingMode::BestEffort,
                                                   .simulationProfile = AiDecisionSimulationProfile{10, 20, 30, 2, 1}};
            const AiSceneCookedDecisionExecution execution{.jobs = jobs,
                                                           .scheduler = settings,
                                                           .agent = {.workUnitsPerTick = plan->MaximumDecisionWorkUnits().value()},
                                                           .timing = AiCookedDecisionTiming::BestEffortReactive};
            auto runtime = AiSceneRuntime::Create({}, execution).Value();
            auto scene = SceneFixture(fixture, *plan);
            scene.descriptor.cookedPlan = plan;
            const auto publication = TestSupport::Publish(runtime, scene);
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            const auto run = [&](std::uint64_t tick) {
                const auto evaluated = scheduler->EvaluateAtDecision(tick);
                REQUIRE(evaluated.HasValue());
                CHECK(evaluated.Value().failed == 0);
                REQUIRE(scheduler->CommitAtIntentDispatch(tick).HasValue());
            };
            REQUIRE(scheduler->SetRelevanceAtSafePoint(agent, {.anchorDistanceMillimeters = 31}).HasValue());
            run(1);
            REQUIRE(fixture.probe.starts == 1);
            const auto retired = fixture.probe.continuation;
            REQUIRE(retired.IsCurrent());
            const auto before = runtime.CaptureDecisionSnapshotAtSafePoint(agent).Value().Binding();
            run(2);
            CHECK(scheduler->SimulationTier(agent).Value() == AiSimulationTier::Suspended);
            CHECK_FALSE(retired.IsCurrent());
            CHECK(fixture.probe.cleanups == 1);
            CHECK(fixture.probe.abortReasons == std::vector{AiTaskCancellationReason::Superseded});
            REQUIRE(scheduler->SetRelevanceAtSafePoint(agent, {.gameplayPinned = true}).HasValue());
            run(3);
            CHECK(scheduler->SimulationTier(agent).Value() == AiSimulationTier::Full);
            REQUIRE(fixture.probe.starts == 2);
            CHECK(fixture.probe.resumes == 0);
            CHECK(fixture.probe.tasks[0] != fixture.probe.tasks[1]);
            CHECK(runtime.CaptureDecisionSnapshotAtSafePoint(agent).Value().Binding() == before);
        }

        TEST_CASE("Scene admits the entire tree closure and retires its removed callee at a tick boundary",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture old;
            Fixture next;
            old.probe.succeedTick = 100;
            next.probe.succeedTick = 100;
            next.schema = old.schema;
            auto root = CallTree(11, 12, DecisionPlanKind::BehaviorTree);
            root.executionTask = MakeIdentity<TaskId>(9000);
            const std::array sources{root, TaskTree(12)};
            const auto previous = old.Compile(sources, 11);
            auto nextRoot = TaskTree(11);
            nextRoot.executionTask = root.executionTask;
            const auto replacement = next.Compile(std::span{&nextRoot, 1}, 11);
            const auto allowance = previous->MaximumDecisionWorkUnits();
            REQUIRE(allowance.has_value());
            REQUIRE(*allowance > replacement->MaximumDecisionWorkUnits().value());

            auto standalone = old.Instance(previous);
            const auto board = old.blackboard->Snapshot().Value();
            AiWorkBudget shortBudget{*allowance - 1};
            const auto denied = standalone->StepBudgeted({1, old.binding, board, {}}, shortBudget);
            REQUIRE(denied.HasValue());
            CHECK_FALSE(denied.Value().has_value());
            CHECK(shortBudget.Remaining() == *allowance - 1);
            CHECK(old.probe.starts == 0);

            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {.workUnitsPerTick = *allowance}}).Value();
            auto scene = SceneFixture(old, *previous);
            scene.descriptor.cookedPlan = previous;
            auto publication = TestSupport::Publish(runtime, scene);
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            REQUIRE(scheduler->EvaluateAtDecision(1).Value().failed == 0);
            const auto continuation = old.probe.continuation;
            REQUIRE(continuation.IsCurrent());
            TestSupport::ExpectError(runtime.ReplaceCookedDecisionAtSafePoint(agent, previous, replacement),
                                     AIErrors::SchedulerPhaseInvalid);
            REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());

            REQUIRE(runtime.ReplaceCookedDecisionAtSafePoint(agent, previous, replacement).HasValue());
            CHECK_FALSE(continuation.IsCurrent());
            REQUIRE(old.probe.abortReasons.size() == 1);
            CHECK(old.probe.abortReasons.front() == AiTaskCancellationReason::PlanReplaced);
            CHECK(old.probe.cleanups == 1);
            CHECK(next.probe.starts == 0);
            TestSupport::ExpectError(scheduler->EvaluateAtDecision(1), AIErrors::SchedulerPhaseInvalid);
            REQUIRE(scheduler->EvaluateAtDecision(2).Value().failed == 0);
            REQUIRE(scheduler->CommitAtIntentDispatch(2).HasValue());
            CHECK(next.probe.starts == 1);
            CHECK(old.probe.resumes == 0);
        }

        TEST_CASE("Private Scene activates its cooked scheduler only after scoped host admission",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture fixture;
            auto source = TaskTree(11);
            source.executionTask = MakeIdentity<TaskId>(9000);
            const auto plan = fixture.Compile(std::span{&source, 1}, 11);
            auto scene = SceneFixture(fixture, *plan);
            scene.descriptor.cookedPlan = plan;
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto publication = TestSupport::Publish(runtime, scene);
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            CHECK(fixture.probe.factories == 0);
            CHECK(runtime.TaskSchedulerAtSafePoint().HasError());
            TestSupport::ExpectError(runtime.ActivateCookedDecisionsAtSafePoint({jobs, {}, {.workUnitsPerTick = 1}}),
                                     AIErrors::SchedulerBudgetExhausted);
            CHECK(runtime.TaskSchedulerAtSafePoint().HasError());
            CHECK(fixture.probe.factories == 0);

            REQUIRE(runtime.ActivateCookedDecisionsAtSafePoint({jobs, {}, {}}).HasValue());
            CHECK(fixture.probe.factories == 1);
            CHECK(runtime.ActivateCookedDecisionsAtSafePoint({jobs, {}, {}}).HasError());
            const auto next = runtime.ReserveDecisionTaskSlotsAtSafePoint(agent, 1);
            REQUIRE(next.HasValue());
            CHECK(next.Value().FirstSlot() == plan->Storage().taskSlots + 1);
            const auto scheduler = runtime.TaskSchedulerAtSafePoint();
            REQUIRE(scheduler.HasValue());
            REQUIRE(scheduler.Value()->EvaluateAtDecision(1).HasValue());
            REQUIRE(scheduler.Value()->CommitAtIntentDispatch(1).HasValue());
            CHECK(fixture.probe.starts == 1);
            runtime.BeginShutdown();
            CHECK(fixture.probe.aborts == 1);
            CHECK(fixture.probe.cleanups == 1);
        }

        class CommitProbe final : public IAiCookedDecisionIntentSink {
        public:
            Result<bool> Commit(const AiDecisionSliceContext &, AiWorkBudget &) noexcept override {
                ++commits;
                return Result<bool>::Success(true);
            }

            void Discard(AgentHandle) noexcept override {
                ++discards;
            }

            std::size_t commits{};
            std::size_t discards{};
        };

        TEST_CASE("Scene decision revocation retires work without another provider event",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            std::array sources{TaskTree(11)};
            sources.front().executionTask = MakeIdentity<TaskId>(9000);
            const auto plan = fixture.Compile(sources, 11);
            auto scene = SceneFixture(fixture, *plan);
            scene.descriptor.cookedPlan = plan;
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto publication = TestSupport::Publish(runtime, scene);
            const auto intents = std::make_shared<CommitProbe>();
            REQUIRE(runtime
                        .ActivateCookedDecisionsAtSafePoint({.jobs = jobs,
                                                             .scheduler = {.mode = AiSchedulingMode::BestEffort},
                                                             .agent = {.intervalTicks = 0},
                                                             .intents = intents,
                                                             .timing = AiCookedDecisionTiming::BestEffortExternalFeedback})
                        .HasValue());
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            REQUIRE(scheduler->EvaluateAtDecision(1).Value().evaluated == 1);
            REQUIRE(fixture.probe.continuation.IsCurrent());

            SECTION("an already evaluated intent cannot dispatch after revocation") {
                fixture.admission->store(false);
                REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());
                CHECK(intents->commits == 0);
            }
            SECTION("a reactive task wakes for retirement without a queued result") {
                REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());
                REQUIRE(scheduler->EvaluateAtDecision(2).Value().evaluated == 0);
                REQUIRE(scheduler->CommitAtIntentDispatch(2).HasValue());
                fixture.admission->store(false);
                REQUIRE(scheduler->EvaluateAtDecision(3).Value().evaluated == 1);
                REQUIRE(scheduler->CommitAtIntentDispatch(3).HasValue());
                CHECK(intents->commits == 1);
            }
            CHECK(intents->discards == 1);
            CHECK(fixture.probe.aborts == 1);
            CHECK(fixture.probe.cleanups == 1);
            CHECK_FALSE(fixture.probe.continuation.IsCurrent());
        }

        TEST_CASE("Reactive loops wake between iterations without polling a running task",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture fixture;
            fixture.probe.succeedTick = 1;
            auto loop = TreeNode(2, DecisionControlKind::Loop);
            loop.kind = BehaviorTreeNodeKind::Decorator;
            loop.minimumChildren = 1;
            loop.maximumChildren = 1;
            loop.control.iterations = 3;
            auto source = Tree(11, {TreeNode(1, DecisionControlKind::Root), loop, TreeNode(3, DecisionControlKind::Task)},
                               {Edge(1, 1, 2), Edge(2, 2, 3)});
            source.executionTask = MakeIdentity<TaskId>(9000);
            const auto plan = fixture.Compile(std::span{&source, 1}, 11);
            auto scene = SceneFixture(fixture, *plan);
            scene.descriptor.cookedPlan = plan;
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto publication = TestSupport::Publish(runtime, scene);
            REQUIRE(runtime
                        .ActivateCookedDecisionsAtSafePoint({.jobs = jobs,
                                                             .scheduler = {.mode = AiSchedulingMode::BestEffort},
                                                             .agent = {.intervalTicks = 0},
                                                             .timing = AiCookedDecisionTiming::BestEffortReactive})
                        .HasValue());
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            const auto tick = [&](std::uint64_t number) {
                const auto report = scheduler->EvaluateAtDecision(number);
                REQUIRE(report.HasValue());
                REQUIRE(report.Value().failed == 0);
                REQUIRE(scheduler->CommitAtIntentDispatch(number).HasValue());
                return report.Value().evaluated;
            };
            REQUIRE(tick(1) == 1);
            CHECK(fixture.probe.starts == 1);
            fixture.probe.succeedTick = 4;
            REQUIRE(tick(2) == 1);
            CHECK(fixture.probe.starts == 2);
            CHECK(tick(3) == 0);
            CHECK(fixture.probe.resumes == 0);
            REQUIRE(fixture.probe.continuation.NotifyEvent() == AiTaskPublicationDisposition::Accepted);
            REQUIRE(tick(4) == 1);
            CHECK(fixture.probe.resumes == 1);
            CHECK(tick(5) == 1);
            CHECK(fixture.probe.starts == 3);
            CHECK(fixture.probe.cleanups == 3);
            CHECK(tick(6) == 0);
        }

        TEST_CASE("Scene cooked tasks receive the admitted scheduler event after idle ticks",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            const auto watched = MakeIdentity<BlackboardKeyId>(1);
            const auto ignored = MakeIdentity<BlackboardKeyId>(2);
            const std::array keys{BlackboardKeyDescriptor{.key = watched, .defaultValue = BlackboardValue{BlackboardScalarValue{true}}},
                                  BlackboardKeyDescriptor{.key = ignored, .defaultValue = BlackboardValue{BlackboardScalarValue{true}}}};
            auto schema = BlackboardSchema::Capture({SchemaId(), 1, BlackboardUnknownValuePolicy::Reject, keys});
            REQUIRE(schema.HasValue());
            fixture.schema = std::make_shared<const BlackboardSchema>(std::move(schema).Value());
            auto node = TreeNode(2, DecisionControlKind::Task);
            node.requirements = {{.key = watched, .kind = BlackboardValueKind::Boolean, .source = Location()}};
            auto source = Tree(11, {TreeNode(1, DecisionControlKind::Root), node}, {Edge(1, 1, 2)});
            source.executionTask = MakeIdentity<TaskId>(9000);
            const auto plan = fixture.Compile(std::span{&source, 1}, 11);
            auto scene = SceneFixture(fixture, *plan);
            scene.descriptor.cookedPlan = plan;
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto publication = TestSupport::Publish(runtime, scene);
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            REQUIRE(runtime
                        .ActivateCookedDecisionsAtSafePoint({.jobs = jobs,
                                                             .scheduler = {.mode = AiSchedulingMode::BestEffort},
                                                             .agent = {.intervalTicks = 0},
                                                             .intents = std::make_shared<CommitProbe>(),
                                                             .timing = AiCookedDecisionTiming::BestEffortExternalFeedback})
                        .HasValue());
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            const auto tick = [&](const std::uint64_t number) {
                const auto evaluated = scheduler->EvaluateAtDecision(number);
                REQUIRE(evaluated.HasValue());
                CHECK(evaluated.Value().failed == 0);
                REQUIRE(scheduler->CommitAtIntentDispatch(number).HasValue());
                return evaluated.Value().evaluated;
            };

            CHECK(tick(1) == 1);
            REQUIRE(fixture.probe.tasks.size() == 1);
            const auto task = fixture.probe.tasks.front();
            const auto capability = runtime.CapabilityAtSafePoint();
            const auto write = [&](BlackboardKeyId key, bool value) {
                auto opened = capability.BeginBlackboardWrite(agent);
                REQUIRE(opened.HasValue());
                auto batch = std::move(opened).Value();
                REQUIRE(batch.Stage({key, BlackboardValue{BlackboardScalarValue{value}}}).HasValue());
                const auto result = capability.CommitBlackboardWrite(agent, std::move(batch));
                REQUIRE(result.HasValue());
                return result.Value().changedKeyCount;
            };
            CHECK(write(ignored, false) == 1);
            CHECK(write(watched, true) == 0);
            CHECK(tick(2) == 0);
            CHECK(fixture.probe.resumes == 0);

            CHECK(write(watched, false) == 1);
            CHECK(write(watched, true) == 1);
            CHECK(tick(3) == 1);
            CHECK(fixture.probe.resumes == 1);
            CHECK(fixture.probe.lastResumeTask == task);
            CHECK(fixture.probe.lastResumeReason == AiTaskResumeReason::Event);
            CHECK(tick(4) == 0);
            const auto continuation = fixture.probe.continuation;
            REQUIRE(continuation.IsCurrent());
            auto publicationResult = AiTaskPublicationDisposition::Stale;
            {
                const std::jthread notifier{[&] {
                    publicationResult = continuation.NotifyEvent();
                }};
            }
            CHECK(publicationResult == AiTaskPublicationDisposition::Accepted);
            REQUIRE(continuation.NotifyEvent() == AiTaskPublicationDisposition::Accepted);
            CHECK(tick(5) == 1);
            CHECK(fixture.probe.resumes == 2);
            CHECK(fixture.probe.lastResumeReason == AiTaskResumeReason::Event);
            CHECK(tick(6) == 0);

            AiTaskTerminalResult terminal{.state = AiTaskState::Succeeded};
            REQUIRE(continuation.PublishTerminal(terminal).Value() == AiTaskPublicationDisposition::Accepted);
            CHECK(tick(7) == 1);
            CHECK(fixture.probe.resumes == 2);
            CHECK(fixture.probe.cleanups == 1);
            CHECK(fixture.probe.lastTerminal == AiTaskState::Succeeded);
            CHECK(continuation.NotifyEvent() == AiTaskPublicationDisposition::Stale);
            CHECK(tick(8) == 0);

            Tests::AllocationProbe::Measurement allocations;
            bool idle = true;
            {
                Tests::AllocationProbe::ScopedMeasurement measurement;
                for (std::uint64_t number = 9; number <= 64; ++number) {
                    const auto evaluated = scheduler->EvaluateAtDecision(number);
                    const auto committed = scheduler->CommitAtIntentDispatch(number);
                    idle = idle && evaluated.HasValue() && evaluated.Value().evaluated == 0 && evaluated.Value().workUnits == 0 &&
                           committed.HasValue() && committed.Value().commands == 0;
                }
                allocations = measurement.Snapshot();
            }
            CHECK(idle);
            CHECK(allocations.requests == 0);
            runtime.BeginShutdown();
        }

        TEST_CASE("A cooked task wake during evaluation can resume only on a later tick",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            auto source = Tree(11, {TreeNode(1, DecisionControlKind::Root), TreeNode(2, DecisionControlKind::Task)}, {Edge(1, 1, 2)});
            source.executionTask = MakeIdentity<TaskId>(9000);
            const auto plan = fixture.Compile(std::span{&source, 1}, 11);
            auto scene = SceneFixture(fixture, *plan);
            scene.descriptor.cookedPlan = plan;
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto publication = TestSupport::Publish(runtime, scene);
            REQUIRE(runtime
                        .ActivateCookedDecisionsAtSafePoint({.jobs = jobs,
                                                             .scheduler = {.mode = AiSchedulingMode::BestEffort},
                                                             .agent = {.intervalTicks = 0},
                                                             .timing = AiCookedDecisionTiming::BestEffortReactive})
                        .HasValue());
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            Runtime::SceneDefinitionBuilder builder{{7}, {1}};
            builder.Add({.object = {1}, .components = {.aiAgent = scene.agent.agent, .aiController = scene.agent.controller}});
            const auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());
            const auto live = Runtime::RuntimeScene::Create(definition.Value(), scene.binding.scene);
            REQUIRE(live.HasValue());
            const auto view = live.Value()->View();
            TestSupport::ExpectError(runtime.ArmDecisionReplayAtSafePoint(agent, 1), AIErrors::RuntimeUnavailable);
            REQUIRE(runtime.ArmDecisionTraceAtSafePoint(agent, 1).HasValue());
            AiTaskPublicationDisposition feedback = AiTaskPublicationDisposition::Stale;
            bool reentrantRejected{};
            fixture.probe.onStart = [&] {
                feedback = fixture.probe.continuation.NotifyEvent();
                reentrantRejected = scheduler->EvaluateAtDecision(1).HasError();
            };
            REQUIRE(scheduler->EvaluateAtDecision(1).Value().evaluated == 1);
            CHECK(feedback == AiTaskPublicationDisposition::Accepted);
            CHECK(reentrantRejected);
            CHECK(scheduler->EvaluateAtDecision(1).Value().evaluated == 1);
            CHECK(fixture.probe.resumes == 0);
            TestSupport::ExpectError(runtime.TakeDecisionTraceAtSafePoint(view, agent, 1), AIErrors::SchedulerPhaseInvalid);
            REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());
            TestSupport::ExpectError(runtime.CaptureDecisionReplayAtSafePoint(view, 1, 4096), AIErrors::CanonicalStateInvalid);
            const auto trace = runtime.TakeDecisionTraceAtSafePoint(view, agent, 1);
            REQUIRE(trace.HasValue());
            CHECK(trace.Value()->Header().blackboard.agent == agent);
            CHECK(trace.Value()->Header().planDigest == plan->Digest());
            CHECK(trace.Value()->Header().tick == 1);

            REQUIRE(scheduler->EvaluateAtDecision(2).Value().evaluated == 1);
            CHECK(fixture.probe.resumes == 1);
            CHECK(fixture.probe.lastResumeReason == AiTaskResumeReason::Event);
            REQUIRE(scheduler->CommitAtIntentDispatch(2).HasValue());
            REQUIRE(runtime.ArmDecisionTraceAtSafePoint(agent, 3).HasValue());
            CHECK(scheduler->EvaluateAtDecision(3).Value().evaluated == 0);
            REQUIRE(scheduler->CommitAtIntentDispatch(3).HasValue());
            TestSupport::ExpectError(runtime.TakeDecisionTraceAtSafePoint(view, agent, 3), AIErrors::CanonicalRestoreStale);
            runtime.BeginShutdown();
        }

        TEST_CASE("Cooked decisions still observe subscribed writes when relevance suppresses their cadence",
                  "[unit][ai][scene][decision_reservation][simulation-tier]") {
            const auto writeTick = GENERATE(std::uint64_t{2}, std::uint64_t{3});
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            const auto watched = MakeIdentity<BlackboardKeyId>(1);
            auto node = TreeNode(2, DecisionControlKind::Task);
            node.requirements = {{.key = watched, .kind = BlackboardValueKind::Boolean, .source = Location()}};
            auto source = Tree(11, {TreeNode(1, DecisionControlKind::Root), node}, {Edge(1, 1, 2)});
            source.executionTask = MakeIdentity<TaskId>(9000);
            const auto plan = fixture.Compile(std::span{&source, 1}, 11);
            auto scene = SceneFixture(fixture, *plan);
            scene.descriptor.cookedPlan = plan;
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto publication = TestSupport::Publish(runtime, scene);
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            const AiDecisionSimulationProfile relevance{.fullDistanceMillimeters = 1000,
                                                        .reducedDistanceMillimeters = 2000,
                                                        .suspensionDistanceMillimeters = 3000,
                                                        .reducedIntervalTicks = 8,
                                                        .demotionDelayTicks = 1};
            REQUIRE(runtime
                        .ActivateCookedDecisionsAtSafePoint(
                            {.jobs = jobs,
                             .scheduler = {.mode = AiSchedulingMode::BestEffort, .simulationProfile = relevance},
                             .agent = {.intervalTicks = 4},
                             .intents = std::make_shared<CommitProbe>(),
                             .timing = AiCookedDecisionTiming::BestEffortExternalFeedback})
                        .HasValue());
            auto &scheduler = *runtime.TaskSchedulerAtSafePoint().Value();
            REQUIRE(scheduler.SetRelevanceAtSafePoint(agent, {.anchorDistanceMillimeters = 2500}).HasValue());
            REQUIRE(scheduler.EvaluateAtDecision(1).Value().evaluated == 1);
            REQUIRE(scheduler.CommitAtIntentDispatch(1).HasValue());
            if (writeTick > 2) {
                REQUIRE(scheduler.EvaluateAtDecision(2).Value().evaluated == 0);
                REQUIRE(scheduler.CommitAtIntentDispatch(2).HasValue());
            }

            const auto capability = runtime.CapabilityAtSafePoint();
            auto opened = capability.BeginBlackboardWrite(agent);
            REQUIRE(opened.HasValue());
            auto batch = std::move(opened).Value();
            REQUIRE(batch.Stage({watched, BlackboardValue{BlackboardScalarValue{false}}}).HasValue());
            REQUIRE(capability.CommitBlackboardWrite(agent, std::move(batch)).Value().changedKeyCount == 1);
            CHECK(scheduler.EvaluateAtDecision(writeTick).Value().evaluated == 1);
            REQUIRE(scheduler.CommitAtIntentDispatch(writeTick).HasValue());
            REQUIRE(scheduler.SimulationTier(agent).Value() == AiSimulationTier::EventOnly);
            CHECK(fixture.probe.resumes == 1);
            CHECK(fixture.probe.lastResumeReason == AiTaskResumeReason::Event);
            CHECK(scheduler.EvaluateAtDecision(writeTick + 1).Value().evaluated == 0);
            REQUIRE(scheduler.CommitAtIntentDispatch(writeTick + 1).HasValue());
            REQUIRE(fixture.probe.continuation.IsCurrent());
            REQUIRE(fixture.probe.continuation.NotifyEvent() == AiTaskPublicationDisposition::Accepted);
            CHECK(scheduler.EvaluateAtDecision(writeTick + 2).Value().evaluated == 1);
            REQUIRE(scheduler.CommitAtIntentDispatch(writeTick + 2).HasValue());
            CHECK(fixture.probe.resumes == 2);
        }

        TEST_CASE("Event-only cooked graphs wake for active service and timeout deadlines",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            auto service = Registration(fixture.probe, 502);
            service.contract.role = DecisionNodeRole::Service;
            const std::array registrations{Registration(fixture.probe), service};
            const auto generation = DecisionNodeGeneration::Capture(registrations, fixture.admission);
            REQUIRE(generation.HasValue());
            fixture.providers = generation.Value();

            auto timer = TreeNode(2, DecisionControlKind::TimeLimit);
            timer.kind = BehaviorTreeNodeKind::Decorator;
            timer.minimumChildren = timer.maximumChildren = 1;
            timer.control.durationTicks = 4;
            auto periodic = TreeNode(4, DecisionControlKind::Service);
            periodic.kind = BehaviorTreeNodeKind::Service;
            periodic.type = MakeIdentity<BehaviorTreeNodeTypeId>(502);
            periodic.control.intervalTicks = 2;
            auto attached = Edge(3, 2, 4);
            attached.kind = BehaviorTreeEdgeKind::ServiceAttachment;
            auto source = Tree(11, {TreeNode(1, DecisionControlKind::Root), timer, TreeNode(3, DecisionControlKind::Task), periodic},
                               {Edge(1, 1, 2), Edge(2, 2, 3), attached});
            source.executionTask = MakeIdentity<TaskId>(9000);
            const auto plan = fixture.Compile(std::span{&source, 1}, 11);
            auto scene = SceneFixture(fixture, *plan);
            scene.descriptor.cookedPlan = plan;
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto publication = TestSupport::Publish(runtime, scene);
            REQUIRE(runtime
                        .ActivateCookedDecisionsAtSafePoint({.jobs = jobs,
                                                             .scheduler = {.mode = AiSchedulingMode::BestEffort},
                                                             .agent = {.intervalTicks = 0},
                                                             .timing = AiCookedDecisionTiming::BestEffortReactive})
                        .HasValue());
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            const auto evaluate = [&](const std::uint64_t tick) {
                const auto decision = scheduler->EvaluateAtDecision(tick);
                REQUIRE(decision.HasValue());
                CHECK(decision.Value().failed == 0);
                REQUIRE(scheduler->CommitAtIntentDispatch(tick).HasValue());
                return decision.Value().evaluated;
            };
            CHECK(evaluate(1) == 1);
            CHECK(fixture.probe.services == 1);
            CHECK(evaluate(2) == 0);
            CHECK(evaluate(3) == 1);
            CHECK(fixture.probe.services == 2);
            CHECK(fixture.probe.lastResumeReason == AiTaskResumeReason::FixedTick);
            CHECK(evaluate(4) == 0);
            CHECK(evaluate(5) == 1);
            CHECK(fixture.probe.services == 2);
            REQUIRE(fixture.probe.abortReasons.size() == 1);
            CHECK(fixture.probe.abortReasons.front() == AiTaskCancellationReason::TimedOut);
            CHECK(evaluate(6) == 0);
            runtime.BeginShutdown();
        }

        struct WakeSenseControl final {
            bool sees{true};
            bool fails{};
            std::uint32_t evaluations{};
            std::function<void()> onEvaluate;
        };

        class WakeSense final : public IPerceptionSenseProvider {
        public:
            explicit WakeSense(WakeSenseControl &control) : control_(control) {}

            Result<std::size_t> Evaluate(const PerceptionSenseInput &input, std::span<PerceptionSenseSample> output,
                                         AiWorkBudget &budget) override {
                ++control_.evaluations;
                if (control_.onEvaluate)
                    control_.onEvaluate();
                if (control_.fails)
                    return Result<std::size_t>::Failure(MakeError(AIErrors::PerceptionProviderFailed));
                for (std::size_t index = 0; index < input.candidates.size(); ++index) {
                    if (!budget.Consume())
                        return Result<std::size_t>::Failure(MakeError(AIErrors::SchedulerBudgetExhausted));
                    output[index] = {static_cast<std::uint32_t>(index), control_.sees};
                }
                return Result<std::size_t>::Success(input.candidates.size());
            }

        private:
            WakeSenseControl &control_;
        };

        /** @brief Registers a deterministic provider whose native control can be faulted on the owner lane. */
        PerceptionSenseRegistration RegisterWakeSense(const SenseTypeId sense, const StimulusTypeId stimulus,
                                                      const PerceptionCapabilitySet capabilities, WakeSenseControl &control) {
            const PerceptionDescriptorOrigin origin{PerceptionDescriptorSourceKind::Native, MakeIdentity<PerceptionProviderId>(22), 1};
            return {{{sense, origin, "reactive sight", capabilities}, {stimulus, origin, "visible actor", 1, {}}, sizeof(WakeSense), 2, 2},
                    {&control, [](void *value) -> IPerceptionSenseProvider * {
                return new WakeSense{*static_cast<WakeSenseControl *>(value)};
            }, [](void *, IPerceptionSenseProvider *provider) noexcept {
                delete provider;
            }}};
        }

        /** @brief Captures the listener routes independently against the actual provider registrations. */
        PerceptionDescriptorRegistry WakeSenseRegistry(const std::array<PerceptionSenseRegistration, 3> &registrations,
                                                       const std::array<PerceptionListenerTypeId, 3> &ids,
                                                       const PerceptionCapabilitySet capabilities) {
            const std::array senses{registrations[0].contract.sense, registrations[1].contract.sense, registrations[2].contract.sense};
            const std::array stimuli{registrations[0].contract.stimulus, registrations[1].contract.stimulus,
                                     registrations[2].contract.stimulus};
            std::array<PerceptionListenerDescriptor, 3> listeners{};
            for (std::size_t index = 0; index < listeners.size(); ++index) {
                listeners[index].identity = ids[index];
                listeners[index].origin = senses[index].origin;
                listeners[index].displayName = "reactive listener";
                listeners[index].sense = senses[index].identity;
                listeners[index].stimuli[0] = {stimuli[index].identity, 1, 1};
                listeners[index].stimulusCount = 1;
            }
            auto registry = PerceptionDescriptorRegistry::Capture({senses, stimuli, listeners}, capabilities);
            REQUIRE(registry.HasValue());
            return std::move(registry).Value();
        }

        TEST_CASE("Native perception wakes only declared cooked dependencies when decision facts change",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            const PerceptionBlackboardProjection keys{MakeIdentity<BlackboardKeyId>(80), MakeIdentity<BlackboardKeyId>(81)};
            const auto collection = [](const BlackboardKeyId key, const BlackboardValueKind kind) {
                return BlackboardKeyDescriptor{.key = key,
                                               .kind = kind,
                                               .cardinality = BlackboardValueCardinality::Collection,
                                               .maximumCollectionElements = 1,
                                               .defaultValue = BlackboardValue{BlackboardCollectionValue{.elementKind = kind}}};
            };
            const std::array descriptors{fixture.schema->Keys().front(), collection(keys.sources, BlackboardValueKind::EntityReference),
                                         collection(keys.positions, BlackboardValueKind::WorldCoordinate)};
            auto schema = BlackboardSchema::Capture({SchemaId(), 1, BlackboardUnknownValuePolicy::Reject, descriptors});
            REQUIRE(schema.HasValue());
            fixture.schema = std::make_shared<const BlackboardSchema>(std::move(schema).Value());

            auto source = TaskTree(11);
            source.executionTask = MakeIdentity<TaskId>(9000);
            const auto plan = fixture.Compile(std::span{&source, 1}, 11);
            auto authored = SceneFixture(fixture, *plan);
            authored.descriptor.cookedPlan = plan;
            WakeSenseControl primary;
            WakeSenseControl secondary;
            WakeSenseControl expensive;
            enum class BudgetScenario {
                Full,
                Rotate,
                Interrupted,
                ExpireWhileWaiting,
                MixedCosts
            };
            const auto budgetScenario = GENERATE(BudgetScenario::Full, BudgetScenario::Rotate, BudgetScenario::Interrupted,
                                                 BudgetScenario::ExpireWhileWaiting, BudgetScenario::MixedCosts);
            const PerceptionSenseTestSupport::InputFixture native;
            const auto listener = native.binding.listenerType;
            const auto otherListener = MakeIdentity<PerceptionListenerTypeId>(41);
            authored.agent.controller->requiredCapabilities =
                authored.agent.controller->requiredCapabilities.Union(AiCapabilitySet::Of(AiCapability::Perception));
            const auto sense = MakeIdentity<SenseTypeId>(20);
            const auto otherSense = MakeIdentity<SenseTypeId>(21);
            const auto thirdSense = MakeIdentity<SenseTypeId>(22);
            const auto thirdListener = MakeIdentity<PerceptionListenerTypeId>(42);
            std::array registrations{RegisterWakeSense(sense, MakeIdentity<StimulusTypeId>(21), native.capabilities, primary),
                                     RegisterWakeSense(otherSense, MakeIdentity<StimulusTypeId>(22), native.capabilities, secondary),
                                     RegisterWakeSense(thirdSense, MakeIdentity<StimulusTypeId>(23), native.capabilities, expensive)};
            if (budgetScenario == BudgetScenario::MixedCosts) {
                registrations[1].contract.workUnits = 3;
                registrations[2].contract.workUnits = 8;
            }
            const auto admission = std::make_shared<std::atomic_bool>(true);
            auto generation = PerceptionSenseGeneration::Capture(registrations, admission);
            REQUIRE(generation.HasValue());
            auto endpoints = AiControllerPerceptionEndpoints{.registry = std::make_shared<const PerceptionDescriptorRegistry>(
                                                                 WakeSenseRegistry(registrations, {listener, otherListener, thirdListener},
                                                                                   native.capabilities)),
                                                             .listeners = {listener, otherListener},
                                                             .sources = {sense, otherSense},
                                                             .decisionWatches = {{Node(2), listener}},
                                                             .blackboardProjection = keys};
            if (budgetScenario == BudgetScenario::MixedCosts) {
                endpoints.listeners.push_back(thirdListener);
                endpoints.sources.push_back(thirdSense);
            }
            authored.descriptor.perceptionEndpoints = std::make_shared<const AiControllerPerceptionEndpoints>(std::move(endpoints));

            auto malformed = authored.descriptor;
            auto wrongKeys = std::make_shared<AiControllerPerceptionEndpoints>(*malformed.perceptionEndpoints);
            wrongKeys->blackboardProjection = {keys.sources, descriptors.front().key};
            malformed.perceptionEndpoints = std::move(wrongKeys);
            TestSupport::ExpectError(ValidateAiControllerDescriptor(malformed), AIErrors::BlackboardValueTypeMismatch);

            Runtime::SceneDefinitionBuilder builder{Runtime::SceneDefinitionId{1}, Runtime::SceneDefinitionRevision{1}};
            for (std::uint64_t id = 1; id <= 2; ++id) {
                auto agent = authored.agent.agent;
                agent.agent = MakeIdentity<AgentId>(id);
                builder.Add(
                    {.object = Runtime::SceneObjectId{id}, .components = {.aiAgent = agent, .aiController = authored.agent.controller}});
            }
            auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());
            auto scene = Runtime::RuntimeScene::Create(definition.Value(), authored.binding.scene);
            REQUIRE(scene.HasValue());
            const auto view = scene.Value()->View();
            PerceptionSpatialBroadphase spatial;
            AiScenePerceptionActivationInput sensing{spatial,
                                                     {},
                                                     [](const Runtime::RuntimeSceneView &candidate) {
                std::vector<AiScenePerceptionPosition> positions;
                for (std::uint64_t id = 1; id <= 2; ++id)
                    positions.push_back({*candidate.Find(Runtime::SceneObjectId{id}),
                                         Math::WorldCoordinate64::FromMillimeters(static_cast<std::int64_t>(id) * 1000, 0, 0)});
                return Result<std::vector<AiScenePerceptionPosition>>::Success(std::move(positions));
            },
                                                     AiScenePerceptionExecution{.generation = generation.Value(),
                                                                                .capabilities = native.capabilities,
                                                                                .radiusMillimeters = 5000,
                                                                                .visibleLayers = 1,
                                                                                .workUnitsPerTick = 100}};
            if (budgetScenario == BudgetScenario::ExpireWhileWaiting)
                sensing.execution->memory.memoryDurationSeconds = 0.001;
            if (budgetScenario != BudgetScenario::Full) {
                sensing.execution->scheduling = AiScenePerceptionScheduling::RotateUnderBudget;
                sensing.execution->workUnitsPerTick =
                    registrations.front().contract.workUnits + PerceptionSenseGeneration::ValidationWorkUnits + 1;
                if (budgetScenario == BudgetScenario::MixedCosts)
                    sensing.execution->workUnitsPerTick = 16;
            }

            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            AiSceneActivationParticipant participant{runtime, std::span{&authored.descriptor, 1}, sensing};
            auto publication = participant.Prepare(definition.Value(), view);
            REQUIRE(publication.HasValue());
            publication.Value()->Publish();
            TestSupport::ExpectError(runtime.ActivateCookedDecisionsAtSafePoint({jobs, {}, {}}), AIErrors::SchedulerPolicyInvalid);
            REQUIRE(fixture.probe.factories == 0);
            REQUIRE(runtime
                        .ActivateCookedDecisionsAtSafePoint({.jobs = jobs,
                                                             .scheduler = {.mode = AiSchedulingMode::BestEffort},
                                                             .timing = AiCookedDecisionTiming::BestEffortReactive})
                        .HasValue());
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            const auto capability = runtime.CapabilityAtSafePoint();
            const auto agent = capability.ResolveAgent(MakeIdentity<AgentId>(1)).Value();
            const auto ignored = capability.ResolveAgent(MakeIdentity<AgentId>(2)).Value();
            REQUIRE(runtime.SetCookedPerceptionWatchesAtSafePoint(ignored, {}).HasValue());
            const std::array invalid{DecisionWakePerceptionDependency{Node(8), listener}};
            CHECK(runtime.SetCookedPerceptionWatchesAtSafePoint(agent, invalid).HasError());
            const auto evaluate = [&](const std::uint64_t tick) {
                const auto positions = sensing.positions(view);
                REQUIRE(positions.HasValue());
                REQUIRE(runtime.PublishPerceptionAtSafePoint(view, tick + 1, positions.Value(), spatial).HasValue());
                REQUIRE(runtime
                            .PollPerceptionAtSensePoll(view, spatial, tick,
                                                       Duration::FromNanoseconds(sensing.execution->memory.fixedStep.count()))
                            .HasValue());
                REQUIRE(runtime.PublishPerceptionBlackboardsAtBlackboardSync(view, spatial, tick).HasValue());
                REQUIRE(runtime.PublishPerceptionBlackboardsAtBlackboardSync(view, spatial, tick).HasValue());
                const auto decision = scheduler->EvaluateAtDecision(tick);
                REQUIRE(decision.HasValue());
                CHECK(decision.Value().failed == 0);
                REQUIRE(scheduler->CommitAtIntentDispatch(tick).HasValue());
                return decision.Value().evaluated;
            };
            if (budgetScenario == BudgetScenario::Interrupted) {
                const auto step = Duration::FromNanoseconds(sensing.execution->memory.fixedStep.count());
                primary.onEvaluate = [&] {
                    const auto previous = spatial.Current();
                    const auto inputs = previous->Inputs();
                    REQUIRE(spatial.Publish(view, previous->Revision() + 1, inputs.listeners, inputs.sources, inputs.filtering).HasValue());
                };
                for (int attempt = 0; attempt < 2; ++attempt)
                    TestSupport::ExpectError(runtime.PollPerceptionAtSensePoll(view, spatial, 1, step), AIErrors::PerceptionSpatialStale);
                CHECK(primary.evaluations == 1);
                primary.onEvaluate = {};
                // The failed tick spent the first agent's primary turn. Service its peer, then its secondary listener.
                REQUIRE(runtime.PollPerceptionAtSensePoll(view, spatial, 2, step).HasValue());
                const auto peer = runtime.ReadPerceptionAtSafePoint(view, *view.Find(Runtime::SceneObjectId{2}));
                REQUIRE(peer.HasValue());
                REQUIRE(peer.Value().count == 1);
                CHECK(peer.Value().entries[0].key.listener == listener);
                REQUIRE(runtime.PollPerceptionAtSensePoll(view, spatial, 3, step).HasValue());
                const auto recovered = runtime.ReadPerceptionAtSafePoint(view, *view.Find(Runtime::SceneObjectId{1}));
                REQUIRE(recovered.HasValue());
                REQUIRE(recovered.Value().count == 1);
                CHECK(recovered.Value().entries[0].key.listener == otherListener);
                CHECK(primary.evaluations == 2);
                CHECK(secondary.evaluations == 1);
                return;
            }
            if (budgetScenario == BudgetScenario::ExpireWhileWaiting) {
                CHECK(evaluate(1) == 2);
                CHECK(evaluate(2) == 1);
                CHECK(fixture.probe.resumes == 1);
                CHECK(fixture.probe.lastResumeReason == AiTaskResumeReason::Event);
                CHECK(primary.evaluations == 2);
                CHECK(secondary.evaluations == 0);
                return;
            }
            if (budgetScenario == BudgetScenario::MixedCosts) {
                // Costs 5, 6 and 11 leave only five units for the second agent on the first three ticks.
                const auto work = [&] {
                    return primary.evaluations * 5 + secondary.evaluations * 6 + expensive.evaluations * 11;
                };
                for (std::uint64_t tick = 1; tick <= 5; ++tick) {
                    const auto before = work();
                    (void)evaluate(tick);
                    CHECK(work() - before <= sensing.execution->workUnitsPerTick);
                }
                CHECK(expensive.evaluations == 2);
                for (const auto id : {1U, 2U}) {
                    const auto memory = runtime.ReadPerceptionAtSafePoint(view, *view.Find(Runtime::SceneObjectId{id}));
                    REQUIRE(memory.HasValue());
                    CHECK(memory.Value().count == 3);
                }
                return;
            }
            if (budgetScenario == BudgetScenario::Rotate) {
                const auto first = *view.Find(Runtime::SceneObjectId{1});
                const auto second = *view.Find(Runtime::SceneObjectId{2});
                for (std::uint64_t tick = 1; tick <= 4; ++tick) {
                    (void)evaluate(tick);
                    CHECK(primary.evaluations == std::min<std::uint64_t>(tick, 2));
                    CHECK(secondary.evaluations == (tick > 2 ? tick - 2 : 0));
                    const auto served = tick % 2 == 1 ? first : second;
                    const auto memory = runtime.ReadPerceptionAtSafePoint(view, served);
                    REQUIRE(memory.HasValue());
                    REQUIRE(memory.Value().count == (tick <= 2 ? 1 : 2));
                    const auto entries = std::span{memory.Value().entries}.first(memory.Value().count);
                    CHECK(std::ranges::count(entries, tick, &PerceivedStimulus::lastSensedTick) == 1);
                }
                return;
            }
            std::optional<Result<void>> prematureProjection;
            primary.onEvaluate = [&] {
                if (!prematureProjection)
                    prematureProjection = runtime.PublishPerceptionBlackboardsAtBlackboardSync(view, spatial, 1);
            };
            CHECK(evaluate(1) == 2);
            primary.onEvaluate = {};
            REQUIRE(prematureProjection.has_value());
            TestSupport::ExpectError(*prematureProjection, AIErrors::SchedulerPhaseInvalid);
            const auto oldBoard = runtime.CaptureDecisionSnapshotAtSafePoint(agent);
            REQUIRE(oldBoard.HasValue());
            const auto oldSources = oldBoard.Value().Read(keys.sources);
            REQUIRE(oldSources.HasValue());
            REQUIRE(oldSources.Value());
            CHECK(std::get<BlackboardCollectionValue>(*oldSources.Value()).count == 1);
            const auto oldPositions = oldBoard.Value().Read(keys.positions);
            REQUIRE(oldPositions.HasValue());
            REQUIRE(oldPositions.Value());
            const auto &positions = std::get<BlackboardCollectionValue>(*oldPositions.Value());
            REQUIRE(positions.count == 1);
            CHECK(std::get<Math::WorldCoordinate64>(positions.elements[0]) == Math::WorldCoordinate64::FromMillimeters(2000, 0, 0));
            const auto inspection = runtime.CaptureAgentInspectionAtSafePoint(view, agent, {});
            REQUIRE(inspection.HasValue());
            CHECK(inspection.Value().perceptionProjectionDrops == 1);
            CHECK(inspection.Value().stimuli.size() == 2);
            CHECK(evaluate(2) == 0);
            CHECK(oldBoard.Value().Read(keys.sources).HasError());
            const auto freshBoard = runtime.CaptureDecisionSnapshotAtSafePoint(agent);
            REQUIRE(freshBoard.HasValue());
            CHECK(freshBoard.Value().CapturedRevision() == oldBoard.Value().CapturedRevision());
            CHECK(freshBoard.Value().Read(keys.sources).HasValue());
            primary.sees = false;
            CHECK(evaluate(3) == 1);
            CHECK(fixture.probe.resumes == 1);
            CHECK(fixture.probe.lastResumeReason == AiTaskResumeReason::Event);
            CHECK(evaluate(4) == 0);
            SECTION("unloading the provider after sensing withdraws memory before Blackboard publication") {
                const auto recipient = *view.Find(Runtime::SceneObjectId{1});
                const auto refreshed = sensing.positions(view);
                REQUIRE(refreshed.HasValue());
                REQUIRE(runtime.PublishPerceptionAtSafePoint(view, 6, refreshed.Value(), spatial).HasValue());
                const auto step = Duration::FromNanoseconds(sensing.execution->memory.fixedStep.count());
                REQUIRE(runtime.PollPerceptionAtSensePoll(view, spatial, 5, step).HasValue());
                REQUIRE(runtime.ReadPerceptionAtSafePoint(view, recipient).Value().count == 2);
                TestSupport::ExpectError(capability.ReadBlackboard(agent, keys.sources), AIErrors::BlackboardInstanceStale);

                admission->store(false);
                TestSupport::ExpectError(runtime.ReadPerceptionAtSafePoint(view, recipient), AIErrors::RuntimeUnavailable);
                TestSupport::ExpectError(runtime.PublishPerceptionBlackboardsAtBlackboardSync(view, spatial, 5),
                                         AIErrors::RuntimeUnavailable);
                TestSupport::ExpectError(capability.ReadBlackboard(agent, keys.sources), AIErrors::BlackboardInstanceStale);
                TestSupport::ExpectError(capability.ReadBlackboard(ignored, keys.positions), AIErrors::BlackboardInstanceStale);
                const auto retired = runtime.CaptureAgentInspectionAtSafePoint(view, agent, {});
                REQUIRE(retired.HasValue());
                CHECK(retired.Value().stimuli.empty());
                REQUIRE(retired.Value().perceptionFailure);
                CHECK(retired.Value().perceptionFailure->code.Value() == AIErrors::RuntimeUnavailable.code.Value());
            }
            SECTION("removing the watch leaves later observations idle") {
                REQUIRE(runtime.SetCookedPerceptionWatchesAtSafePoint(agent, {}).HasValue());
                primary.sees = true;
                CHECK(evaluate(5) == 0);
            }
            SECTION("a failing provider cannot export mixed observations before quarantine") {
                const auto recipient = *view.Find(Runtime::SceneObjectId{1});
                const auto before = runtime.ReadPerceptionAtSafePoint(view, recipient);
                REQUIRE(before.HasValue());
                REQUIRE(before.Value().count == 2);
                primary.sees = true;
                secondary.fails = true;
                bool inspected{};
                secondary.onEvaluate = [&] {
                    if (inspected)
                        return;
                    inspected = true;
                    TestSupport::ExpectError(runtime.ReadPerceptionAtSafePoint(view, recipient), AIErrors::SchedulerPhaseInvalid);
                    TestSupport::ExpectError(runtime.CaptureQueryPerceptionAtSafePoint(view, agent), AIErrors::SchedulerPhaseInvalid);
                    const auto duringPoll = runtime.CaptureAgentInspectionAtSafePoint(view, agent, {});
                    REQUIRE(duringPoll.HasValue());
                    CHECK(duringPoll.Value().stimuli.empty());
                    REQUIRE(duringPoll.Value().perceptionFailure);
                    CHECK(duringPoll.Value().perceptionFailure->code.Value() == AIErrors::SchedulerPhaseInvalid.code.Value());
                };
                CHECK(evaluate(5) == 1);
                secondary.onEvaluate = {};
                REQUIRE(inspected);
                const auto committed = runtime.CaptureQueryPerceptionAtSafePoint(view, agent);
                REQUIRE(committed.HasValue());
                const auto &memory = committed.Value().memory;
                REQUIRE(memory.count == 1);
                CHECK(memory.entries[0].key.listener == listener);
                CHECK(memory.entries[0].lastSensedTick == 5);
            }
            SECTION("typed provider failure withdraws only its lane and wakes the watching decision") {
                const auto recipient = *view.Find(Runtime::SceneObjectId{1});
                primary.sees = true;
                REQUIRE(evaluate(5) == 1);
                const auto before = runtime.ReadPerceptionAtSafePoint(view, recipient);
                REQUIRE(before.HasValue());
                REQUIRE(before.Value().count == 2);

                primary.fails = true;
                CHECK(evaluate(6) == 1);
                const auto retained = runtime.ReadPerceptionAtSafePoint(view, recipient);
                REQUIRE(retained.HasValue());
                REQUIRE(retained.Value().count == 1);
                CHECK(retained.Value().entries[0].key.listener == otherListener);
                const auto checkPartialInspection = [&](const std::uint64_t tick) {
                    const auto inspection = runtime.CaptureAgentInspectionAtSafePoint(view, agent, {});
                    REQUIRE(inspection.HasValue());
                    CHECK(inspection.Value().agent == agent);
                    CHECK(inspection.Value().owner == recipient);
                    CHECK(inspection.Value().decisionTick == tick);
                    REQUIRE(inspection.Value().senseProviders.size() == 2);
                    CHECK_FALSE(inspection.Value().senseProviders[0].available);
                    CHECK(inspection.Value().senseProviders[1].available);
                    REQUIRE(inspection.Value().stimuli.size() == 1);
                    CHECK(inspection.Value().stimuli.front().key.listener == otherListener);
                    const auto &failure = inspection.Value().perceptionFailure;
                    REQUIRE(failure);
                    CHECK(failure->domain.Value() == AIErrors::PerceptionProviderFailed.domain.Value());
                    CHECK(failure->code.Value() == AIErrors::PerceptionProviderFailed.code.Value());
                };
                checkPartialInspection(6);

                const auto failedPolls = primary.evaluations;
                const auto activePolls = secondary.evaluations;
                CHECK(evaluate(7) == 0);
                CHECK(primary.evaluations == failedPolls);
                CHECK(secondary.evaluations == activePolls + 2);
                checkPartialInspection(7);
                auto stale = agent;
                ++stale.slot.generation;
                TestSupport::ExpectError(runtime.CaptureAgentInspectionAtSafePoint(view, stale, {}), AIErrors::HandleInvalid);
                secondary.fails = true;
                CHECK(evaluate(8) == 0);
                TestSupport::ExpectError(runtime.ReadPerceptionAtSafePoint(view, recipient), AIErrors::PerceptionProviderFailed);
                const auto cleared = capability.ReadBlackboard(agent, keys.sources);
                REQUIRE(cleared.HasValue());
                REQUIRE(cleared.Value());
                CHECK(std::get<BlackboardCollectionValue>(*cleared.Value()).count == 0);
            }
            SECTION("the structural publication of a retired source wakes the surviving watcher") {
                auto structural = runtime.MakeStructuralParticipant(std::span{&authored.descriptor, 1});
                const std::array removed{*view.Find(Runtime::SceneObjectId{2})};
                {
                    const auto staged = structural->Prepare(view, {}, removed);
                    REQUIRE(staged.HasValue());
                    REQUIRE(staged.Value()->ValidatePublication().HasValue());
                }
                CHECK(evaluate(5) == 0);

                auto prepared = structural->Prepare(view, {}, removed);
                REQUIRE(prepared.HasValue());
                REQUIRE(prepared.Value()->ValidatePublication().HasValue());
                prepared.Value()->Publish();
                REQUIRE(prepared.Value()->AfterPublication().HasValue());

                const auto decision = scheduler->EvaluateAtDecision(6);
                REQUIRE(decision.HasValue());
                CHECK(decision.Value().failed == 0);
                CHECK(decision.Value().evaluated == 1);
                CHECK(fixture.probe.resumes == 2);
                CHECK(fixture.probe.lastResumeReason == AiTaskResumeReason::Event);
                REQUIRE(scheduler->CommitAtIntentDispatch(6).HasValue());
            }
            runtime.BeginShutdown();
        }

        TEST_CASE("Scene decision replacement fences the old image and preserves the Blackboard across a clean restart",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture old;
            Fixture next;
            Fixture failed;
            old.probe.succeedTick = 100;
            next.probe.succeedTick = 100;
            next.schema = old.schema;
            failed.schema = old.schema;
            auto oldSource = TaskTree(11);
            oldSource.executionTask = MakeIdentity<TaskId>(9000);
            const auto previous = old.Compile(std::span{&oldSource, 1}, 11);
            auto newSource = Tree(11, {TreeNode(1, DecisionControlKind::Root), TreeNode(3, DecisionControlKind::Task)}, {Edge(1, 1, 3)});
            newSource.executionTask = oldSource.executionTask;

            struct ReloadFactory final {
                Probe &probe;
                std::function<void()> beforeCreate;
            } replacementFactory{next.probe, {}};

            auto registration = Registration(next.probe);
            registration.factory.userData = &replacementFactory;
            registration.factory.create = [](void *owner, std::span<const BehaviorTreeProperty> properties) -> IBehaviorTreeExecutor * {
                auto &factory = *static_cast<ReloadFactory *>(owner);
                if (factory.beforeCreate)
                    factory.beforeCreate();
                return Create(&factory.probe, properties);
            };
            auto nextGeneration = DecisionNodeGeneration::Capture({&registration, 1}, next.admission);
            REQUIRE(nextGeneration.HasValue());
            next.providers = std::move(nextGeneration).Value();
            const auto replacement = next.Compile(std::span{&newSource, 1}, 11);

            auto failing = Registration(failed.probe);
            failing.factory.create = [](void *, std::span<const BehaviorTreeProperty>) -> IBehaviorTreeExecutor * {
                return nullptr;
            };
            auto generation = DecisionNodeGeneration::Capture({&failing, 1}, failed.admission);
            REQUIRE(generation.HasValue());
            failed.providers = std::move(generation).Value();
            const auto rejected = failed.Compile(std::span{&newSource, 1}, 11);

            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {}}).Value();
            auto scene = SceneFixture(old, *previous);
            scene.descriptor.cookedPlan = previous;
            auto publication = TestSupport::Publish(runtime, scene);
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            const auto capability = runtime.CapabilityAtSafePoint();
            auto write = capability.BeginBlackboardWrite(agent);
            REQUIRE(write.HasValue());
            const auto key = MakeIdentity<BlackboardKeyId>(1);
            auto batch = std::move(write).Value();
            REQUIRE(batch.Stage({key, BlackboardScalarValue{false}}).HasValue());
            REQUIRE(capability.CommitBlackboardWrite(agent, std::move(batch)).HasValue());
            const auto retained = runtime.CaptureDecisionSnapshotAtSafePoint(agent);
            REQUIRE(retained.HasValue());

            REQUIRE(scheduler->EvaluateAtDecision(1).HasValue());
            CHECK(old.probe.starts == 1);
            TestSupport::ExpectError(runtime.ReplaceCookedDecisionAtSafePoint(agent, previous, replacement),
                                     AIErrors::SchedulerPhaseInvalid);
            CHECK(next.probe.factories == 0);
            CHECK(old.probe.aborts == 0);
            REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());
            TestSupport::ExpectError(runtime.ReplaceCookedDecisionAtSafePoint(agent, rejected, replacement),
                                     AIErrors::DecisionAssetActivationInvalid);
            TestSupport::ExpectError(runtime.ReplaceCookedDecisionAtSafePoint(agent, previous, rejected), AIErrors::RuntimeUnavailable);
            CHECK(old.probe.aborts == 0);
            REQUIRE(scheduler->EvaluateAtDecision(2).HasValue());
            CHECK(old.probe.resumes == 1);
            CHECK(old.probe.lastResumeReason == AiTaskResumeReason::FixedTick);
            REQUIRE(scheduler->CommitAtIntentDispatch(2).HasValue());

            std::optional<Result<void>> nestedReplacement;
            std::optional<Result<void>> nestedTrace;
            replacementFactory.beforeCreate = [&nestedReplacement, &nestedTrace, &runtime, agent, &previous, &replacement] {
                if (!nestedReplacement.has_value()) {
                    nestedTrace = runtime.ArmDecisionTraceAtSafePoint(agent, 3);
                    nestedReplacement = Result<void>::Success();
                    nestedReplacement = runtime.ReplaceCookedDecisionAtSafePoint(agent, previous, replacement);
                }
            };
            bool evaluationDuringAbortRejected{};
            old.probe.onAbort = [&evaluationDuringAbortRejected, scheduler] {
                evaluationDuringAbortRejected = scheduler->EvaluateAtDecision(3).HasError();
            };
            REQUIRE(runtime.ReplaceCookedDecisionAtSafePoint(agent, previous, replacement).HasValue());
            REQUIRE(nestedReplacement.has_value());
            TestSupport::ExpectError(*nestedReplacement, AIErrors::SchedulerPhaseInvalid);
            REQUIRE(nestedTrace.has_value());
            TestSupport::ExpectError(*nestedTrace, AIErrors::SchedulerPhaseInvalid);
            CHECK(next.probe.factories == 1);
            CHECK(evaluationDuringAbortRejected);
            REQUIRE(old.probe.abortReasons.size() == 1);
            CHECK(old.probe.abortReasons.front() == AiTaskCancellationReason::PlanReplaced);
            CHECK(old.probe.cleanups == 1);
            CHECK(next.probe.starts == 0);
            TestSupport::ExpectError(runtime.ReplaceCookedDecisionAtSafePoint(agent, previous, rejected),
                                     AIErrors::DecisionAssetActivationInvalid);
            TestSupport::ExpectError(scheduler->EvaluateAtDecision(2), AIErrors::SchedulerPhaseInvalid);

            const auto current = runtime.CaptureDecisionSnapshotAtSafePoint(agent);
            REQUIRE(current.HasValue());
            CHECK(current.Value().Binding() == retained.Value().Binding());
            REQUIRE(current.Value().Revision().HasValue());
            REQUIRE(retained.Value().Revision().HasValue());
            CHECK(current.Value().Revision().Value() == retained.Value().Revision().Value());
            const BlackboardValue preserved{BlackboardScalarValue{false}};
            CHECK(current.Value().Read(key).Value() == std::optional{preserved});
            CHECK(retained.Value().Read(key).Value() == std::optional{preserved});
            REQUIRE(scheduler->EvaluateAtDecision(3).HasValue());
            REQUIRE(scheduler->CommitAtIntentDispatch(3).HasValue());
            REQUIRE(old.probe.tasks.size() == 1);
            REQUIRE(next.probe.tasks.size() == 1);
            CHECK(next.probe.tasks.front().slot.index == old.probe.tasks.front().slot.index + previous->Storage().taskSlots + 1);
            CHECK(old.probe.aborts == 1);
            CHECK(old.probe.cleanups == 1);
        }

        TEST_CASE("Scene controller reload preserves a complete population on rejection and admits future agents from the new catalog",
                  "[unit][ai][scene][decision_reservation][scheduler][controller_reload]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;

            struct ReloadFactory final {
                Probe &probe;
                int rejectOn{};
            } factory{fixture.probe};

            auto registration = Registration(fixture.probe);
            registration.factory.userData = &factory;
            registration.factory.create = [](void *user, std::span<const BehaviorTreeProperty> properties) -> IBehaviorTreeExecutor * {
                auto &state = *static_cast<ReloadFactory *>(user);
                if (state.rejectOn > 0 && --state.rejectOn == 0)
                    return nullptr;
                return Create(&state.probe, properties);
            };
            auto provider = DecisionNodeGeneration::Capture({&registration, 1}, fixture.admission);
            REQUIRE(provider.HasValue());
            fixture.providers = std::move(provider).Value();
            auto source = TaskTree(11);
            source.executionTask = MakeIdentity<TaskId>(9000);
            const auto leaf = TreeNode(3, DecisionControlKind::Task);
            auto edited = Tree(11, {TreeNode(1, DecisionControlKind::Root), leaf}, {Edge(1, 1, 3)});
            edited.executionTask = source.executionTask;
            const auto prior = fixture.Compile(std::span{&source, 1}, 11);
            const auto compatible = fixture.Compile(std::span{&source, 1}, 11);
            const auto changed = fixture.Compile(std::span{&edited, 1}, 11);
            edited.executionTask = {};
            const auto withoutRunner = fixture.Compile(std::span{&edited, 1}, 11);
            auto authored = SceneFixture(fixture, *prior);
            authored.descriptor.cookedPlan = prior;
            auto unrelated = authored.descriptor;
            unrelated.controller = MakeIdentity<ControllerTypeId>(99);
            auto unoccupied = authored.descriptor;
            unoccupied.controller = MakeIdentity<ControllerTypeId>(98);

            const auto components = [&](const std::uint64_t id, const ControllerTypeId controller) {
                auto agent = authored.agent.agent;
                agent.agent = MakeIdentity<AgentId>(id);
                auto binding = *authored.agent.controller;
                binding.controller = controller;
                return Runtime::RuntimeComponentSet{.aiAgent = agent, .aiController = binding};
            };
            const auto controller = authored.descriptor.controller;
            Runtime::SceneDefinitionBuilder builder{{7}, {1}};
            builder.Add({.object = {1}, .components = components(1, controller)});
            builder.Add({.object = {2}, .components = components(2, controller)});
            builder.Add({.object = {3}, .components = components(3, unrelated.controller)});
            const auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());

            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {}}).Value();
            REQUIRE(runtime.UseCookedControllerCatalogAtSafePoint({authored.descriptor, unrelated, unoccupied}).HasValue());
            CHECK_FALSE(runtime.ReadCookedControllerPlanAtSafePoint(controller));
            Assets::AssetRegistry registry;
            REQUIRE(registry.Publish(std::vector<Assets::AssetRecord>{}).status == Assets::AssetRegistryBuildStatus::Complete);
            Assets::MemoryAssetProvider bytes;
            Assets::AssetLoadService loads{jobs, bytes};
            Runtime::RuntimeSceneService scenes{registry, loads, {}, authored.binding.scene};
            REQUIRE(scenes
                        .AddActivationParticipant(
                            std::make_unique<AiSceneActivationParticipant>(runtime, std::span<const AiControllerDescriptor>{}))
                        .HasValue());
            REQUIRE(scenes.AddStructuralParticipant(runtime.MakeStructuralParticipant({})).HasValue());
            REQUIRE(scenes.Startup({}).HasValue());
            REQUIRE(scenes.QueuePreparation(definition.Value()).HasValue());
            const CancellationToken cancellation;
            const auto cutoff = [&](const std::uint64_t frame) {
                REQUIRE(scenes
                            .OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges,
                                     {.frameNumber = frame, .cancellation = cancellation})
                            .HasValue());
            };
            cutoff(1);
            auto scene = scenes.ActiveScene();
            REQUIRE(scene);
            CHECK(runtime.ReadCookedControllerPlanAtSafePoint(controller) == prior);
            TestSupport::ExpectError(runtime.ReplaceCookedControllerAtSafePoint(*scene, unoccupied.controller, prior, withoutRunner),
                                     AIErrors::TaskContextInvalid);
            REQUIRE(runtime.ReplaceCookedControllerAtSafePoint(*scene, unoccupied.controller, prior, compatible).HasValue());
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            std::vector<AiTaskContinuation> starts;
            starts.reserve(8);
            fixture.probe.onStart = [&] {
                starts.push_back(fixture.probe.continuation);
            };
            const auto tick = [&](const std::uint64_t value) {
                REQUIRE(scheduler->EvaluateAtDecision(value).HasValue());
                REQUIRE(scheduler->CommitAtIntentDispatch(value).HasValue());
            };
            tick(1);
            REQUIRE(starts.size() == 3);
            REQUIRE(runtime.ReplaceCookedControllerAtSafePoint(*scene, controller, prior, compatible).HasValue());
            CHECK(runtime.ReadCookedControllerPlanAtSafePoint(controller) == compatible);
            const auto first = starts[0];
            const auto second = starts[1];
            const auto unrelatedTask = starts[2];
            CHECK(first.IsCurrent());
            CHECK(second.IsCurrent());
            CHECK(fixture.probe.aborts == 0);

            factory.rejectOn = 2;
            REQUIRE(runtime.ReplaceCookedControllerAtSafePoint(*scene, controller, compatible, changed).HasError());
            CHECK(runtime.ReadCookedControllerPlanAtSafePoint(controller) == compatible);
            CHECK(factory.rejectOn == 0);
            CHECK(first.IsCurrent());
            CHECK(second.IsCurrent());
            CHECK(unrelatedTask.IsCurrent());
            CHECK(fixture.probe.aborts == 0);

            const auto spawn = [&](const std::uint64_t id, const std::uint64_t frame) {
                Runtime::SceneCommandBuffer commands;
                const Runtime::SceneStructuralAdmission admission{scene->RuntimeId(), registry.Snapshot().Revision()};
                REQUIRE(
                    commands
                        .CreateGroup({{.info = {.authoredObject = Runtime::SceneObjectId{id}, .components = components(id, controller)}}},
                                     {}, admission)
                        .HasValue());
                const auto queued = scenes.QueueTrackedStructuralCommands(std::move(commands));
                REQUIRE(queued.HasValue());
                cutoff(frame);
                REQUIRE(queued.Value()->Complete());
                REQUIRE(queued.Value()->ResultValue());
                scene = scenes.ActiveScene();
                REQUIRE(scene);
            };
            spawn(4, 2);
            tick(2);
            REQUIRE(starts.size() == 4);
            CHECK(starts.back().Operation().taskDefinition == first.Operation().taskDefinition);

            auto shadow = Runtime::RuntimeScene::Create(definition.Value(), Runtime::SceneRuntimeId{81});
            REQUIRE(shadow.HasValue());
            AiSceneActivationParticipant shadowOwner{runtime, {}};
            auto stale = shadowOwner.Prepare(definition.Value(), shadow.Value()->View());
            REQUIRE(stale.HasValue());
            REQUIRE(stale.Value()->ValidatePublication().HasValue());
            REQUIRE(runtime.ReplaceCookedControllerAtSafePoint(*scene, controller, compatible, changed).HasValue());
            CHECK(runtime.ReadCookedControllerPlanAtSafePoint(controller) == changed);
            CHECK(runtime.ReadCookedControllerPlanAtSafePoint(unrelated.controller) == prior);
            TestSupport::ExpectError(stale.Value()->ValidatePublication(), AIErrors::DecisionAssetActivationInvalid);
            CHECK_FALSE(first.IsCurrent());
            CHECK_FALSE(second.IsCurrent());
            CHECK(unrelatedTask.IsCurrent());
            CHECK(fixture.probe.aborts == 3);
            CHECK(starts.size() == 4);

            spawn(5, 3);
            tick(3);
            REQUIRE(starts.size() == 8);
            const auto spawned = runtime.CapabilityAtSafePoint().ResolveAgent(MakeIdentity<AgentId>(5));
            REQUIRE(spawned.HasValue());
            const auto latest = std::ranges::find_if(starts, [&](const auto &task) {
                return task.Operation().agent == spawned.Value();
            });
            REQUIRE(latest != starts.end());
            CHECK(latest->Operation().taskDefinition == leaf.task);
            CHECK(unrelatedTask.IsCurrent());
        }

        TEST_CASE("Scene decision reload publishes a migrated Blackboard and retires the old generation at one cutoff",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture old;
            Fixture next;
            old.probe.succeedTick = 100;
            const auto oldKey = MakeIdentity<BlackboardKeyId>(1);
            const auto newKey = MakeIdentity<BlackboardKeyId>(2);
            const std::array keys{BlackboardKeyDescriptor{.key = newKey, .defaultValue = BlackboardValue{BlackboardScalarValue{true}}}};
            auto schema = BlackboardSchema::Capture({old.schema->Identity(), 2, BlackboardUnknownValuePolicy::Reject, keys});
            REQUIRE(schema.HasValue());
            next.schema = std::make_shared<const BlackboardSchema>(std::move(schema).Value());
            auto source = TaskTree(11);
            source.executionTask = MakeIdentity<TaskId>(9000);
            auto newNode = TreeNode(2, DecisionControlKind::Task);
            newNode.requirements = {{.key = newKey, .kind = BlackboardValueKind::Boolean, .source = Location()}};
            auto newSource = Tree(11, {TreeNode(1, DecisionControlKind::Root), newNode}, {Edge(1, 1, 2)});
            newSource.blackboardVersion = {2, 2};
            newSource.executionTask = source.executionTask;
            const auto previous = old.Compile(std::span{&source, 1}, 11);
            const auto replacement = next.Compile(std::span{&newSource, 1}, 11);
            const std::array mapping{BlackboardKeyMigration{oldKey, newKey}};
            const BlackboardSchemaMigration valid{old.schema, next.schema->Identity(), next.schema->Version(), mapping};
            const BlackboardSchemaMigration missingMapping{old.schema, next.schema->Identity(), next.schema->Version(), {}};

            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {}}).Value();
            auto scene = SceneFixture(old, *previous);
            scene.descriptor.cookedPlan = previous;
            auto publication = TestSupport::Publish(runtime, scene);
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            const auto capability = runtime.CapabilityAtSafePoint();
            auto write = std::move(capability.BeginBlackboardWrite(agent)).Value();
            const BlackboardValue preserved{BlackboardScalarValue{false}};
            REQUIRE(write.Stage({oldKey, preserved}).HasValue());
            REQUIRE(capability.CommitBlackboardWrite(agent, std::move(write)).HasValue());
            const auto oldSnapshot = runtime.CaptureDecisionSnapshotAtSafePoint(agent).Value();
            auto oldBatch = std::move(capability.BeginBlackboardWrite(agent)).Value();
            REQUIRE(oldBatch.Stage({oldKey, BlackboardScalarValue{true}}).HasValue());
            const auto reservation = runtime.ReserveDecisionTaskSlotsAtSafePoint(agent, 1);
            REQUIRE(reservation.HasValue());
            REQUIRE(scheduler->EvaluateAtDecision(1).HasValue());
            const auto continuation = old.probe.continuation;
            REQUIRE(continuation.IsCurrent());
            TestSupport::ExpectError(runtime.ReplaceCookedDecisionAtSafePoint(agent, previous, replacement, &valid),
                                     AIErrors::SchedulerPhaseInvalid);
            REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());

            TestSupport::ExpectError(runtime.ReplaceCookedDecisionAtSafePoint(agent, previous, replacement),
                                     AIErrors::DecisionAssetSchemaIncompatible);
            CHECK(runtime.ReplaceCookedDecisionAtSafePoint(agent, previous, replacement, &missingMapping).HasError());
            CHECK(reservation.Value().CanAdmit());
            CHECK(oldSnapshot.Read(oldKey).Value() == std::optional{preserved});
            CHECK(continuation.IsCurrent());
            CHECK(next.probe.factories == 0);
            REQUIRE(scheduler->EvaluateAtDecision(2).Value().failed == 0);
            REQUIRE(scheduler->CommitAtIntentDispatch(2).HasValue());
            CHECK(old.probe.resumes == 1);

            REQUIRE(runtime.ReplaceCookedDecisionAtSafePoint(agent, previous, replacement, &valid).HasValue());
            CHECK_FALSE(reservation.Value().CanAdmit());
            CHECK_FALSE(continuation.IsCurrent());
            CHECK(oldSnapshot.Read(oldKey).HasError());
            CHECK(capability.CommitBlackboardWrite(agent, std::move(oldBatch)).HasError());
            REQUIRE(old.probe.abortReasons.size() == 1);
            CHECK(old.probe.abortReasons.front() == AiTaskCancellationReason::PlanReplaced);
            CHECK(old.probe.cleanups == 1);
            CHECK(next.probe.starts == 0);

            const auto current = runtime.CaptureDecisionSnapshotAtSafePoint(agent).Value();
            CHECK(current.Binding().agent == agent);
            CHECK(current.Binding().schemaVersion == 2);
            CHECK(current.Binding().schemaGeneration > oldSnapshot.Binding().schemaGeneration);
            CHECK(current.Read(newKey).Value() == std::optional{preserved});
            REQUIRE(scheduler->EvaluateAtDecision(3).Value().failed == 0);
            REQUIRE(scheduler->CommitAtIntentDispatch(3).HasValue());
            CHECK(next.probe.starts == 1);
        }

        TEST_CASE("Scene recook preserves pending decision evidence until the host consumes or discards it",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture fixture;
            auto source = TaskTree(11);
            source.executionTask = MakeIdentity<TaskId>(9000);
            const auto previous = fixture.Compile(std::span{&source, 1}, 11);
            const auto replacement = fixture.Compile(std::span{&source, 1}, 11);
            REQUIRE(previous != replacement);
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {}}).Value();
            auto scene = SceneFixture(fixture, *previous);
            scene.descriptor.cookedPlan = previous;
            auto publication = TestSupport::Publish(runtime, scene);
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;

            SECTION("an armed replay can be discarded before evaluation") {
                REQUIRE(runtime.ArmDecisionReplayAtSafePoint(agent, 1).HasValue());
                TestSupport::ExpectError(runtime.ReplaceCookedDecisionAtSafePoint(agent, previous, replacement),
                                         AIErrors::SchedulerPhaseInvalid);
                runtime.DiscardDecisionReplayAtSafePoint(agent, 1);
            }
            SECTION("an evaluated trace remains readable after dispatch") {
                Runtime::SceneDefinitionBuilder builder{{7}, {1}};
                builder.Add({.object = {1}, .components = {.aiAgent = scene.agent.agent, .aiController = scene.agent.controller}});
                auto definition = std::move(builder).Build();
                REQUIRE(definition.HasValue());
                const auto live = Runtime::RuntimeScene::Create(definition.Value(), scene.binding.scene);
                REQUIRE(live.HasValue());
                auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
                REQUIRE(runtime.ArmDecisionTraceAtSafePoint(agent, 1).HasValue());
                REQUIRE(scheduler->EvaluateAtDecision(1).Value().evaluated == 1);
                REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());
                TestSupport::ExpectError(runtime.ReplaceCookedDecisionAtSafePoint(agent, previous, replacement),
                                         AIErrors::SchedulerPhaseInvalid);
                const auto trace = runtime.TakeDecisionTraceAtSafePoint(live.Value()->View(), agent, 1);
                REQUIRE(trace.HasValue());
                CHECK(trace.Value()->Header().planDigest == previous->Digest());
            }
            REQUIRE(runtime.ReplaceCookedDecisionAtSafePoint(agent, previous, replacement).HasValue());
        }

        TEST_CASE("A compatible Scene recook retains the exact running task and detached completion",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            auto root = TreeNode(1, DecisionControlKind::Root);
            auto task = TreeNode(2, DecisionControlKind::Task);
            task.properties.emplace_back(MakeIdentity<BehaviorTreePropertyId>(44), "provider flag", BehaviorTreePropertyKind::Boolean,
                                         false);
            auto registration = Registration(fixture.probe);
            registration.contract.properties = task.properties;
            auto generation = DecisionNodeGeneration::Capture({&registration, 1}, fixture.admission);
            REQUIRE(generation.HasValue());
            fixture.providers = std::move(generation).Value();
            const auto compile = [&](std::string title, bool enabled = false) {
                root.displayName = std::move(title);
                task.properties.front().value = enabled;
                auto source = Tree(11, {root, task}, {Edge(1, 1, 2)});
                source.executionTask = MakeIdentity<TaskId>(9000);
                return fixture.Compile(std::span{&source, 1}, 11);
            };
            const auto original = compile("Original root caption");
            const auto edited = compile("First edited caption");
            const auto editedAgain = compile("Second edited caption");
            REQUIRE(original->Digest() != edited->Digest());
            REQUIRE(edited->Digest() != editedAgain->Digest());

            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {}}).Value();
            auto scene = SceneFixture(fixture, *original);
            scene.descriptor.cookedPlan = original;
            auto publication = TestSupport::Publish(runtime, scene);
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            REQUIRE(scheduler->EvaluateAtDecision(1).HasValue());
            REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());
            REQUIRE(fixture.probe.tasks.size() == 1);
            const auto taskHandle = fixture.probe.tasks.front();
            const auto continuation = fixture.probe.continuation;
            REQUIRE(continuation.IsCurrent());

            REQUIRE(runtime.ReplaceCookedDecisionAtSafePoint(agent, original, edited).HasValue());
            CHECK(continuation.IsCurrent());
            CHECK(fixture.probe.factories == 1);
            CHECK(fixture.probe.aborts == 0);
            CHECK(fixture.probe.cleanups == 0);
            TestSupport::ExpectError(scheduler->EvaluateAtDecision(1), AIErrors::SchedulerPhaseInvalid);
            TestSupport::ExpectError(runtime.ReplaceCookedDecisionAtSafePoint(agent, original, editedAgain),
                                     AIErrors::DecisionAssetActivationInvalid);
            REQUIRE(scheduler->EvaluateAtDecision(2).HasValue());
            REQUIRE(scheduler->CommitAtIntentDispatch(2).HasValue());
            CHECK(fixture.probe.resumes == 1);
            CHECK(fixture.probe.lastResumeTask == taskHandle);

            REQUIRE(runtime.ReplaceCookedDecisionAtSafePoint(agent, edited, editedAgain).HasValue());
            REQUIRE(continuation.IsCurrent());
            SECTION("original mailbox publishes completion to the still-running task") {
                AiTaskTerminalResult completed{.state = AiTaskState::Succeeded};
                REQUIRE(continuation.PublishTerminal(completed).Value() == AiTaskPublicationDisposition::Accepted);
                REQUIRE(scheduler->EvaluateAtDecision(3).HasValue());
                REQUIRE(scheduler->CommitAtIntentDispatch(3).HasValue());
                CHECK_FALSE(continuation.IsCurrent());
                CHECK(fixture.probe.factories == 1);
                CHECK(fixture.probe.starts == 1);
                CHECK(fixture.probe.aborts == 0);
                CHECK(fixture.probe.cleanups == 1);
                const auto unused = runtime.ReserveDecisionTaskSlotsAtSafePoint(agent, 1);
                REQUIRE(unused.HasValue());
                CHECK(unused.Value().FirstSlot() == original->Storage().taskSlots + 1);
            }
            SECTION("changed authored properties require a new executor despite identical tree bindings") {
                const auto changed = compile("Second edited caption", true);
                using TreePlan = std::shared_ptr<const BehaviorTreeExecutionPlan>;
                const auto &existingTree = std::get<TreePlan>(editedAgain->Graphs().front().execution);
                const auto &changedTree = std::get<TreePlan>(changed->Graphs().front().execution);
                REQUIRE(existingTree->IsCompatible(*changedTree));
                REQUIRE(runtime.ReplaceCookedDecisionAtSafePoint(agent, editedAgain, changed).HasValue());
                CHECK_FALSE(continuation.IsCurrent());
                CHECK(fixture.probe.factories == 2);
                CHECK(fixture.probe.aborts == 1);
                CHECK(fixture.probe.cleanups == 1);
                REQUIRE(scheduler->EvaluateAtDecision(3).HasValue());
                REQUIRE(fixture.probe.tasks.size() == 2);
                CHECK(fixture.probe.tasks.back() != taskHandle);
            }
        }

        TEST_CASE("Compatible Scene recook retains independent nested tasks and completions",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            auto root = ParallelCalls(11, 12, DecisionPlanKind::BehaviorTree);
            root.executionTask = MakeIdentity<TaskId>(9000);
            auto childRoot = TreeNode(1, DecisionControlKind::Root);
            const auto compile = [&fixture, &root, &childRoot] {
                const std::array sources{root, Tree(12, {childRoot, TreeNode(2, DecisionControlKind::Task)}, {Edge(1, 1, 2)})};
                return fixture.Compile(sources, 11);
            };
            const auto previous = compile();
            childRoot.displayName = "Renamed child root";
            const auto replacement = compile();
            REQUIRE(previous->Digest() != replacement->Digest());
            REQUIRE(previous->Storage().occurrences == 3);
            const auto allowance = previous->MaximumDecisionWorkUnits();
            REQUIRE(allowance.has_value());
            CHECK(allowance == replacement->MaximumDecisionWorkUnits());

            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {.workUnitsPerTick = *allowance}}).Value();
            auto scene = SceneFixture(fixture, *previous);
            scene.descriptor.cookedPlan = previous;
            auto publication = TestSupport::Publish(runtime, scene);
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            REQUIRE(scheduler->EvaluateAtDecision(1).Value().failed == 0);
            REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());
            REQUIRE(fixture.probe.tasks.size() == 2);
            CHECK(fixture.probe.tasks.front() != fixture.probe.tasks.back());
            const auto completion = fixture.probe.continuation;
            REQUIRE(completion.IsCurrent());

            REQUIRE(runtime.ReplaceCookedDecisionAtSafePoint(agent, previous, replacement).HasValue());
            CHECK(fixture.probe.factories == 2);
            CHECK(fixture.probe.aborts == 0);
            REQUIRE(completion.IsCurrent());
            AiTaskTerminalResult completed{.state = AiTaskState::Succeeded};
            REQUIRE(completion.PublishTerminal(completed).Value() == AiTaskPublicationDisposition::Accepted);
            TestSupport::ExpectError(scheduler->EvaluateAtDecision(1), AIErrors::SchedulerPhaseInvalid);
            REQUIRE(scheduler->EvaluateAtDecision(2).Value().failed == 0);
            REQUIRE(scheduler->CommitAtIntentDispatch(2).HasValue());
            CHECK(fixture.probe.starts == 2);
            CHECK(fixture.probe.resumes == 1);
            CHECK(fixture.probe.lastResumeTask == fixture.probe.tasks.front());
            CHECK(fixture.probe.cleanups == 1);
            CHECK_FALSE(completion.IsCurrent());
        }

        TEST_CASE("Mixed Scene recook retains equivalent state and restarts on a changed transition or Utility policy",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            const bool editTransition = GENERATE(false, true);
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            const auto key = MakeIdentity<BlackboardKeyId>(101);
            const std::array keys{BlackboardKeyDescriptor{.key = key,
                                                          .kind = BlackboardValueKind::Scalar,
                                                          .defaultValue = BlackboardValue{BlackboardScalarValue{0.5}}}};
            auto schema = BlackboardSchema::Capture({.identity = SchemaId(), .keys = keys});
            REQUIRE(schema.HasValue());
            fixture.schema = std::make_shared<const BlackboardSchema>(std::move(schema).Value());

            auto root = TreeNode(1, DecisionControlKind::Root);
            auto call = TreeNode(2, DecisionControlKind::Subplan);
            call.call = DecisionSubplanCall{Graph(12), DecisionPlanKind::StateMachine, {1, 1}};
            auto machine = CallingMachine(12, 1, DecisionPlanKind::Utility);
            auto utility = UtilitySource();
            const auto compile = [&fixture, &root, &call, &machine, &utility] {
                auto tree = Tree(11, {root, call}, {Edge(1, 1, 2)});
                tree.executionTask = MakeIdentity<TaskId>(9000);
                const std::array sources{tree, machine, utility};
                return fixture.Compile(sources, 11);
            };
            const auto original = compile();
            root.displayName = "Revised root caption";
            const auto equivalent = compile();
            REQUIRE(original->Digest() != equivalent->Digest());
            if (editTransition)
                std::get<StateMachineAssetDescriptor>(machine.body).transitions.front().childOutcome = AiTaskState::Failed;
            else
                std::get<UtilityDecisionSource>(utility.body).options.front().option.priority = 0.5;
            const auto changed = compile();

            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            const auto units = std::max(original->MaximumDecisionWorkUnits().value(), changed->MaximumDecisionWorkUnits().value());
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {.workUnitsPerTick = units}}).Value();
            auto scene = SceneFixture(fixture, *original);
            scene.descriptor.cookedPlan = original;
            auto publication = TestSupport::Publish(runtime, scene);
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            REQUIRE(scheduler->EvaluateAtDecision(1).Value().failed == 0);
            REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());
            REQUIRE(fixture.probe.tasks.size() == 1);
            const auto task = fixture.probe.tasks.front();
            const auto completion = fixture.probe.continuation;

            REQUIRE(runtime.ReplaceCookedDecisionAtSafePoint(agent, original, equivalent).HasValue());
            CHECK(fixture.probe.factories == 1);
            CHECK(fixture.probe.aborts == 0);
            CHECK(completion.IsCurrent());
            REQUIRE(scheduler->EvaluateAtDecision(2).Value().failed == 0);
            REQUIRE(scheduler->CommitAtIntentDispatch(2).HasValue());
            CHECK(fixture.probe.lastResumeTask == task);

            REQUIRE(runtime.ReplaceCookedDecisionAtSafePoint(agent, equivalent, changed).HasValue());
            CHECK_FALSE(completion.IsCurrent());
            CHECK(fixture.probe.aborts == 1);
            CHECK(fixture.probe.cleanups == 1);
            CHECK(fixture.probe.starts == 1);
            REQUIRE(scheduler->EvaluateAtDecision(3).Value().failed == 0);
            REQUIRE(scheduler->CommitAtIntentDispatch(3).HasValue());
            REQUIRE(fixture.probe.tasks.size() == 2);
            CHECK(fixture.probe.tasks.back() != task);
        }

        TEST_CASE("Cooked Scene reports raw task callback errors without failing a successful Selector fallback",
                  "[unit][ai][scene][decision_reservation][scheduler]") {
            Fixture fixture;
            const auto providerError = MakeError(AIErrors::CapabilityUnavailable, "The registered task failed in its callback.");
            std::uint64_t failureTick = 1;
            bool advisory = true;
            SECTION("Start returns an error") {
                fixture.probe.startOutcome = Result<AiTaskState>::Failure(providerError);
            }
            SECTION("Resume returns an error") {
                fixture.probe.resumeOutcome = Result<AiTaskState>::Failure(providerError);
                failureTick = 2;
            }
            SECTION("The task deliberately returns Failed") {
                fixture.probe.startOutcome = Result<AiTaskState>::Success(AiTaskState::Failed);
                advisory = false;
            }

            const std::array registrations{Registration(fixture.probe), Registration(fixture.probe, 502, true)};
            auto generation = DecisionNodeGeneration::Capture(registrations, fixture.admission);
            REQUIRE(generation.HasValue());
            fixture.providers = std::move(generation).Value();
            auto selector = TreeNode(2, DecisionControlKind::Selector);
            selector.kind = BehaviorTreeNodeKind::Composite;
            selector.minimumChildren = 2;
            selector.maximumChildren = 2;
            selector.pins.back().cardinality = BehaviorTreePinCardinality::Multiple;
            auto fallback = TreeNode(4, DecisionControlKind::Task);
            fallback.type = MakeIdentity<BehaviorTreeNodeTypeId>(502);
            auto source = Tree(11, {TreeNode(1, DecisionControlKind::Root), selector, TreeNode(3, DecisionControlKind::Task), fallback},
                               {Edge(1, 1, 2), Edge(2, 2, 3), Edge(3, 2, 4, 1)});
            source.executionTask = MakeIdentity<TaskId>(9000);
            const auto plan = fixture.Compile(std::span{&source, 1}, 11);
            auto selected = SceneFixture(fixture, *plan);
            selected.descriptor.cookedPlan = plan;
            Runtime::SceneDefinitionBuilder builder{{7}, {1}};
            builder.Add({.object = {1}, .components = {.aiAgent = selected.agent.agent, .aiController = selected.agent.controller}});
            const auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());
            const auto scene = Runtime::RuntimeScene::Create(definition.Value(), {8});
            REQUIRE(scene.HasValue());
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {}}).Value();
            const std::array descriptors{selected.descriptor};
            AiSceneActivationParticipant participant{runtime, descriptors};
            auto candidate = participant.Prepare(definition.Value(), scene.Value()->View());
            REQUIRE(candidate.HasValue());
            REQUIRE(candidate.Value()->ValidatePublication().HasValue());
            candidate.Value()->Publish();
            const auto snapshot = runtime.Snapshot();
            REQUIRE(snapshot.HasValue());
            const auto &agent = snapshot.Value().Agents().front();
            const auto scheduler = runtime.TaskSchedulerAtSafePoint();
            REQUIRE(scheduler.HasValue());

            if (failureTick == 2) {
                REQUIRE(scheduler.Value()->EvaluateAtDecision(1).HasValue());
                REQUIRE(scheduler.Value()->CommitAtIntentDispatch(1).HasValue());
                CHECK_FALSE(runtime.ReadDecisionFailureAtSafePoint(scene.Value()->View()).Value());
                CHECK(fixture.probe.starts == 1);
            }
            REQUIRE(runtime.ArmDecisionTraceAtSafePoint(agent.handle, failureTick).HasValue());
            const auto evaluated = scheduler.Value()->EvaluateAtDecision(failureTick);
            REQUIRE(evaluated.HasValue());
            CHECK(evaluated.Value().failed == 0);
            CHECK_FALSE(evaluated.Value().firstFailure);
            CHECK(evaluated.Value().firstAdvisoryFailure.has_value() == advisory);
            CHECK_FALSE(runtime.ReadDecisionFailureAtSafePoint(scene.Value()->View()).Value());
            REQUIRE(scheduler.Value()->CommitAtIntentDispatch(failureTick).HasValue());
            CHECK(fixture.probe.starts == 2);
            CHECK(fixture.probe.resumes == failureTick - 1);
            CHECK(fixture.probe.cleanups == 2);
            const auto view = scene.Value()->View();
            const auto foreign = Runtime::RuntimeScene::Create(definition.Value(), view.RuntimeId());
            REQUIRE(foreign.HasValue());
            const auto foreignView = foreign.Value()->View();
            REQUIRE(foreignView.Find({1}) == view.Find({1}));
            REQUIRE_FALSE(view.SameIncarnation(foreignView));
            const auto foreignDiagnostic = runtime.ReadDecisionFailureAtSafePoint(foreignView);
            CHECK(foreignDiagnostic.HasError());
            if (foreignDiagnostic.HasError())
                TestSupport::ExpectError(foreignDiagnostic, AIErrors::TaskContextInvalid);
            const auto foreignTrace = runtime.TakeDecisionTraceAtSafePoint(foreignView, agent.handle, failureTick);
            CHECK(foreignTrace.HasError());
            if (foreignTrace.HasError())
                TestSupport::ExpectError(foreignTrace, AIErrors::CanonicalRestoreStale);
            const auto trace = runtime.TakeDecisionTraceAtSafePoint(view, agent.handle, failureTick);
            CHECK(trace.HasValue());
            if (trace.HasValue()) {
                CHECK(trace.Value()->Header().tick == failureTick);
                CHECK(trace.Value()->Header().planDigest == plan->Digest());
            }
            TestSupport::ExpectError(runtime.TakeDecisionTraceAtSafePoint(view, agent.handle, failureTick),
                                     AIErrors::CanonicalRestoreStale);
            const auto diagnostic = runtime.ReadDecisionFailureAtSafePoint(scene.Value()->View());
            REQUIRE(diagnostic.HasValue());
            REQUIRE(diagnostic.Value().has_value() == advisory);
            if (advisory) {
                const auto &failure = *diagnostic.Value();
                CHECK(failure.tick == failureTick);
                CHECK(failure.origin.agent == agent.handle);
                CHECK(failure.origin.identity == agent.agent.agent);
                CHECK(failure.origin.phase == AiSchedulingFailurePhase::Evaluate);
                CHECK(failure.origin.advisory);
                CHECK(failure.origin.asset == Graph(11));
                CHECK(failure.origin.node == Node(3));
                CHECK(failure.entity == agent.owner);
                CHECK(failure.error.code.Value() == providerError.code.Value());
                CHECK(failure.error.message == providerError.message);
            }
            REQUIRE(scheduler.Value()->EvaluateAtDecision(failureTick + 1).HasValue());
            REQUIRE(scheduler.Value()->CommitAtIntentDispatch(failureTick + 1).HasValue());
            CHECK_FALSE(runtime.ReadDecisionFailureAtSafePoint(scene.Value()->View()).Value());
        }

        TEST_CASE("An outgoing decision cannot overwrite the newest Scene perception publication during teardown",
                  "[unit][ai][scene][decision_reservation][perception]") {
            Fixture fixture;
            auto source = TaskTree(11);
            source.executionTask = MakeIdentity<TaskId>(9000);
            const auto plan = fixture.Compile(std::span{&source, 1}, 11);
            auto first = SceneFixture(fixture, *plan);
            first.descriptor.cookedPlan = plan;
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {}}).Value();
            auto publication = TestSupport::Publish(runtime, first);
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            REQUIRE(scheduler->EvaluateAtDecision(1).Value().evaluated == 1);
            REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());
            REQUIRE(fixture.probe.continuation.IsCurrent());

            const auto definition = Runtime::SceneDefinitionBuilder{{31}, {1}}.Build();
            REQUIRE(definition.HasValue());
            const auto second = Runtime::RuntimeScene::Create(definition.Value(), {31});
            const auto third = Runtime::RuntimeScene::Create(definition.Value(), {32});
            REQUIRE(second.HasValue());
            REQUIRE(third.HasValue());
            PerceptionSpatialBroadphase spatial;
            const AiScenePerceptionActivationInput perception{spatial, {}, [](const Runtime::RuntimeSceneView &) {
                return Result<std::vector<AiScenePerceptionPosition>>::Success({});
            }};
            AiSceneActivationParticipant participant{runtime, {}, perception};
            auto next = participant.Prepare(definition.Value(), second.Value()->View());
            auto newest = participant.Prepare(definition.Value(), third.Value()->View());
            REQUIRE(next.HasValue());
            REQUIRE(newest.HasValue());
            REQUIRE(next.Value()->ValidatePublication().HasValue());
            REQUIRE(newest.Value()->ValidatePublication().HasValue());
            fixture.probe.onAbort = [&] {
                newest.Value()->Publish();
            };
            next.Value()->Publish();
            fixture.probe.onAbort = {};
            CHECK(fixture.probe.aborts == 1);
            REQUIRE(runtime.ActiveBinding(third.Value()->View()).HasValue());
            CHECK_FALSE(spatial.CurrentFor(second.Value()->View()));
            CHECK(spatial.CurrentFor(third.Value()->View()));
            next.Value()->Shutdown();
            CHECK(spatial.CurrentFor(third.Value()->View()));
        }

        TEST_CASE("Canonical restore publishes the population before retiring scheduler callbacks",
                  "[unit][ai][scene][scheduler][restore]") {
            Fixture fixture;
            auto source = TaskTree(11);
            source.executionTask = MakeIdentity<TaskId>(9000);
            const auto plan = fixture.Compile(std::span{&source, 1}, 11);
            auto selected = SceneFixture(fixture, *plan);
            selected.descriptor.cookedPlan = plan;
            Runtime::SceneDefinitionBuilder builder{{7}, {1}};
            builder.Add({.object = {1}, .components = {.aiAgent = selected.agent.agent, .aiController = selected.agent.controller}});
            const auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());
            const auto scene = Runtime::RuntimeScene::Create(definition.Value(), {8});
            REQUIRE(scene.HasValue());
            const auto view = scene.Value()->View();
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {}}).Value();
            const std::array descriptors{selected.descriptor};
            AiSceneActivationParticipant participant{runtime, descriptors};
            auto publication = participant.Prepare(definition.Value(), view);
            REQUIRE(publication.HasValue());
            REQUIRE(publication.Value()->ValidatePublication().HasValue());
            publication.Value()->Publish();
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            REQUIRE(scheduler->EvaluateAtDecision(1).Value().evaluated == 1);
            REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());
            REQUIRE(fixture.probe.continuation.IsCurrent());

            const auto saved = runtime.CaptureCanonicalState(view);
            REQUIRE(saved.HasValue());
            auto staged = runtime.PrepareRestoreAtSafePoint(view, runtime.ActiveBinding().Value(), saved.Value());
            REQUIRE(staged.HasValue());
            bool detached{};
            bool disabled{};
            fixture.probe.onAbort = [&] {
                detached = runtime.TaskSchedulerAtSafePoint().HasError();
                disabled = runtime.DisableAtSafePoint(agent).HasValue();
            };
            const auto committed = runtime.CommitRestoreAtSafePoint(std::move(staged).Value());
            fixture.probe.onAbort = {};
            REQUIRE(committed.HasValue());
            CHECK(detached);
            CHECK(disabled);
            CHECK(runtime.Find(agent).Value().state == AiAgentActivationState::Disabled);
            CHECK_FALSE(fixture.probe.continuation.IsCurrent());
            CHECK(fixture.probe.aborts == 1);
            CHECK(fixture.probe.cleanups == 1);
        }

        TEST_CASE("Restored manual AI receives its saved Blackboard before its cooked scheduler starts",
                  "[unit][ai][scene][scheduler][restore]") {
            Fixture fixture;
            auto source = TaskTree(11);
            source.executionTask = MakeIdentity<TaskId>(9000);
            const auto plan = fixture.Compile(std::span{&source, 1}, 11);
            auto selected = SceneFixture(fixture, *plan);
            selected.agent.agent.startupPolicy = AiStartupPolicy::Manual;
            selected.descriptor.cookedPlan = plan;
            auto blackboard = fixture.blackboard->CaptureCanonical();
            REQUIRE(blackboard.HasValue());
            auto values = std::move(blackboard).Value();
            values.entries.front().value = BlackboardValue{BlackboardScalarValue{false}};
            const AiCanonicalState saved{.agents = {{selected.agent.agent, AiCanonicalAgentState::Active,
                                                     AiBaseControllerCanonicalState{*selected.agent.controller, std::move(values)}}}};
            Runtime::SceneDefinitionBuilder builder{{7}, {1}};
            builder.Add({.object = {1}, .components = {.aiAgent = selected.agent.agent, .aiController = selected.agent.controller}});
            const auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());
            const auto scene = Runtime::RuntimeScene::Create(definition.Value(), {8});
            REQUIRE(scene.HasValue());
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {}}).Value();
            auto candidate = runtime.PrepareRestoredScene(scene.Value()->View(), std::array{selected.descriptor}, saved);
            REQUIRE(candidate.HasValue());
            CHECK(fixture.probe.starts == 0);
            REQUIRE(candidate.Value()->ValidatePublication().HasValue());
            candidate.Value()->Publish();
            CHECK(runtime.CaptureCanonicalState(scene.Value()->View()).Value() == saved);
            const auto scheduler = runtime.TaskSchedulerAtSafePoint();
            REQUIRE(scheduler.HasValue());
            REQUIRE(scheduler.Value()->EvaluateAtDecision(1).HasValue());
            REQUIRE(scheduler.Value()->CommitAtIntentDispatch(1).HasValue());
            CHECK(fixture.probe.starts == 1);
        }

        /** @brief Uses a real admitted native query and observes the Scene scheduler's exact owner operation. */
        class PointQueryOwner final : public IDecisionQueryTaskBinder, public IDecisionQueryTaskHost {
        public:
            PointQueryOwner(const Runtime::RuntimeScene &scene, Runtime::EntityRef entity, EnvironmentQueryPlan plan,
                            QuerySchemaRegistry schema)
                : scene_(scene), entity_(entity), plan_(std::move(plan)), schema_(std::move(schema)) {}

            Result<std::unique_ptr<IBehaviorTreeExecutor>> BindQueryTask(const BehaviorTreeExecutionPlan &tree,
                                                                         const DecisionNodeConfiguration &configuration) override {
                using Executor = Result<std::unique_ptr<IBehaviorTreeExecutor>>;
                auto bound = DecisionQueryTask::BindAuthored(configuration, plan_, schema_, tree, *this);
                if (bound.HasError())
                    return Executor::Failure(bound.ErrorValue());
                ++bindings;
                task = bound.Value().get();
                return Executor::Success(std::move(bound).Value());
            }

            Result<std::unique_ptr<QueryExecution>> Admit(const DecisionQueryTaskDescriptor &, const AiTaskOperationContext &operation,
                                                          std::uint64_t tick, std::uint64_t deadline) override {
                using Execution = Result<std::unique_ptr<QueryExecution>>;
                const auto providers = QueryContextProviderRegistry::Capture({}, schema_);
                if (providers.HasError())
                    return Execution::Failure(providers.ErrorValue());
                QueryContextCapture capture;
                const auto current = scene_.View();
                const auto contexts =
                    capture.Capture(plan_, schema_, providers.Value(), current, {.querier = entity_, .executionRevision = tick});
                if (contexts.HasError())
                    return Execution::Failure(contexts.ErrorValue());
                auto admitted =
                    AdmitBuiltinPointQuery(plan_, schema_, current, {operation.agent, contexts.Value(), operation.ownerCancellation},
                                           {.submittedTick = tick, .deadlineTick = deadline, .maximumCandidates = 9, .bestCount = 1});
                if (admitted.HasValue()) {
                    ++admissions;
                    observed = operation;
                }
                return admitted;
            }

            std::size_t bindings{};
            std::size_t admissions{};
            std::optional<AiTaskOperationContext> observed;
            DecisionQueryTask *task{};

        private:
            const Runtime::RuntimeScene &scene_;
            Runtime::EntityRef entity_;
            EnvironmentQueryPlan plan_;
            QuerySchemaRegistry schema_;
        };

        struct PointDecision final {
            BlackboardKeyId key;
            std::shared_ptr<const CookedDecisionPlan> decision;
            EnvironmentQueryPlan query;
            QuerySchemaRegistry registry;
            Sha256Digest queryContent;
        };

        /** @brief Declares the same typed write on every graph family tested below. */
        DecisionBlackboardRequirement PointOutput(BlackboardKeyId key) {
            return {.key = key,
                    .kind = BlackboardValueKind::WorldCoordinate,
                    .access = BlackboardKeyAccess::ReadWrite,
                    .source = Location()};
        }

        /** @brief Binds the authored query to a task with its own execution plan. */
        DecisionGraphSource PointDecisionSource(DecisionPlanKind family, BlackboardKeyId key, const DecisionNodeContract &contract) {
            if (family == DecisionPlanKind::Utility) {
                auto source = UtilitySource();
                auto &action = std::get<UtilityDecisionSource>(source.body).options.front();
                action.properties = contract.properties;
                action.provider.requirements = {PointOutput(key)};
                return source;
            }
            auto task = TreeNode(2, DecisionControlKind::Task);
            task.properties = contract.properties;
            task.requirements = {PointOutput(key)};
            return Tree(11, {TreeNode(1, DecisionControlKind::Root), task}, {Edge(1, 1, 2)});
        }

        /** @brief Admits one reference-free Scene-owned query and its authored cooked decision. */
        PointDecision PreparePointDecision(Fixture &fixture, DecisionPlanKind family = DecisionPlanKind::BehaviorTree) {
            const auto key = MakeIdentity<BlackboardKeyId>(22);
            std::vector<BlackboardKeyDescriptor> keys{
                {.key = key, .kind = BlackboardValueKind::WorldCoordinate, .presence = BlackboardKeyPresence::Optional}};
            if (family == DecisionPlanKind::Utility)
                keys.push_back({.key = MakeIdentity<BlackboardKeyId>(101),
                                .kind = BlackboardValueKind::Scalar,
                                .defaultValue = BlackboardValue{BlackboardScalarValue{1.0}}});
            auto schema = BlackboardSchema::Capture({.identity = SchemaId(), .keys = keys});
            REQUIRE(schema.HasValue());
            fixture.schema = std::make_shared<const BlackboardSchema>(std::move(schema).Value());
            auto registry = CaptureBuiltinQuerySchema();
            REQUIRE(registry.HasValue());
            const auto query =
                CreateBuiltinLatticeQuery(MakeIdentity<QueryId>(23), MakeIdentity<QueryStageId>(24), MakeIdentity<QueryResultSchemaId>(25),
                                          "Guard points", {.stepMillimeters = 500, .outerSteps = 1}, 8);
            REQUIRE(query.HasValue());
            const auto cookedQuery = EnvironmentQueryCookedCodec::Encode(query.Value(), registry.Value());
            REQUIRE(cookedQuery.HasValue());
            auto queryPlan = EnvironmentQueryPlan::Compile(query.Value(), registry.Value());
            REQUIRE(queryPlan.HasValue());
            const auto &result = queryPlan.Value().ResultSchema();
            const BehaviorTreeQueryOutput output{queryPlan.Value().Id(), result.id, result.version, result.itemType, key, 16};
            auto registration = Registration(fixture.probe);
            registration.contract.properties.emplace_back(MakeIdentity<BehaviorTreePropertyId>(26), "query output",
                                                          BehaviorTreePropertyKind::QueryOutput, output);
            auto providers = DecisionNodeGeneration::Capture({&registration, 1}, fixture.admission);
            REQUIRE(providers.HasValue());
            fixture.providers = std::move(providers).Value();
            auto graph = PointDecisionSource(family, key, registration.contract);
            graph.executionTask = MakeIdentity<TaskId>(9000);
            return {key, fixture.Compile(std::span{&graph, 1}, graph.asset.Value()), std::move(queryPlan).Value(),
                    std::move(registry).Value(), ComputeSha256(std::as_bytes(std::span{cookedQuery.Value()}))};
        }

        TEST_CASE("Direct state actions reject query bindings before publishing a decision plan", "[unit][ai][decision_reservation][eqs]") {
            Fixture fixture;
            const auto prepared = PreparePointDecision(fixture);
            auto graph = TerminalMachine(11);
            auto &state = std::get<StateMachineAssetDescriptor>(graph.body).states.front();
            state.entry = MakeIdentity<TaskId>(5002);
            state.entryProvider = StateMachineProviderAction{{.id = Node(2),
                                                              .type = Type(501),
                                                              .descriptorVersion = {1, 1},
                                                              .requirements = {PointOutput(prepared.key)},
                                                              .source = Location()},
                                                             fixture.providers->Contracts().front().properties};
            const auto rejected = DecisionGraphCompiler::Compile(graph.asset, std::span{&graph, 1}, fixture.Environment());
            REQUIRE(rejected.HasValue());
            CHECK_FALSE(rejected.Value().plan);
            CHECK(rejected.Value().validation.HasErrors());
            CHECK(fixture.probe.factories == 0);
        }

        TEST_CASE("Cooked Scene query tasks wake on both publication boundaries and inherit agent retirement",
                  "[unit][ai][scene][decision_reservation][scheduler][eqs]") {
            const auto family = GENERATE(DecisionPlanKind::BehaviorTree, DecisionPlanKind::Utility);
            const bool eventOnly = GENERATE(false, true);
            bool replaceBeforeOutput = false;
            SECTION("current result reaches BlackboardSync") {}
            SECTION("a structural replacement cancels an already-ready output") {
                replaceBeforeOutput = true;
            }
            Fixture fixture;
            auto preparedDecision = PreparePointDecision(fixture, family);
            const auto &plan = preparedDecision.decision;
            const auto key = preparedDecision.key;
            auto scene = SceneFixture(fixture, *plan);
            scene.descriptor.cookedPlan = plan;
            Runtime::SceneDefinitionBuilder builder{{7}, {1}};
            builder.Add({.object = {1}, .components = {.aiAgent = scene.agent.agent, .aiController = scene.agent.controller}});
            const auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());
            const auto live = Runtime::RuntimeScene::Create(definition.Value(), scene.binding.scene);
            REQUIRE(live.HasValue());
            const auto view = live.Value()->View();
            const auto foreign = Runtime::RuntimeScene::Create(definition.Value(), view.RuntimeId());
            REQUIRE(foreign.HasValue());
            const auto foreignView = foreign.Value()->View();
            REQUIRE(foreignView.Find({1}) == view.Find({1}));
            REQUIRE_FALSE(view.SameIncarnation(foreignView));
            auto owner = std::make_shared<PointQueryOwner>(*live.Value(), scene.owner, std::move(preparedDecision.query),
                                                           std::move(preparedDecision.registry));
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            const std::array descriptors{scene.descriptor};
            AiSceneActivationParticipant participant{runtime, descriptors};
            auto publication = participant.Prepare(definition.Value(), view);
            REQUIRE(publication.HasValue());
            REQUIRE(publication.Value()->ValidatePublication().HasValue());
            publication.Value()->Publish();

            TestSupport::ExpectError(runtime.ActivateCookedDecisionsAtSafePoint({jobs, {}, {}}), AIErrors::CapabilityUnavailable);
            CHECK(runtime.TaskSchedulerAtSafePoint().HasError());
            CHECK(fixture.probe.factories == 0);
            AiSceneCookedDecisionExecution execution{jobs, {}, {}, owner};
            if (eventOnly) {
                execution.scheduler.mode = AiSchedulingMode::BestEffort;
                execution.scheduler.evaluationsPerTick = 1;
                execution.agent.intervalTicks = 0;
                execution.timing = AiCookedDecisionTiming::BestEffortReactive;
            }
            REQUIRE(runtime.ActivateCookedDecisionsAtSafePoint(std::move(execution)).HasValue());
            CHECK(owner->bindings == 1);
            CHECK(owner->admissions == 0);
            const auto scheduler = runtime.TaskSchedulerAtSafePoint();
            REQUIRE(scheduler.HasValue());
            REQUIRE(scheduler.Value()->EvaluateAtDecision(1).HasValue());
            REQUIRE(scheduler.Value()->CommitAtIntentDispatch(1).HasValue());
            CHECK(owner->admissions == 1);
            CHECK(fixture.probe.factories == 0);
            REQUIRE(owner->observed);
            CHECK_FALSE(owner->observed->IsCancellationRequested());
            REQUIRE(owner->task);
            const auto agent = owner->observed->agent;
            bool published = false;
            std::size_t resultPublications{};
            std::size_t resumedSlices{};
            for (std::uint64_t tick = 1; tick < 16 && !published; ++tick) {
                if (replaceBeforeOutput && resultPublications == 1) {
                    Runtime::SceneCommandBuffer commands;
                    REQUIRE(commands.Create({}).IsValid());
                    REQUIRE(live.Value()->Commit(std::move(commands)).HasValue());
                    const auto current = live.Value()->View();
                    REQUIRE(current.SameIncarnation(view));
                    REQUIRE_FALSE(view.IsCurrent());
                    REQUIRE(current.Get(scene.owner).HasValue());

                    std::optional<DecisionQueryPublication> observed;
                    TestSupport::ExpectError(runtime.SyncDecisionQueryAtBlackboardSync(*owner->task, current, tick, &observed),
                                             AIErrors::EnvironmentQueryContextStale);
                    CHECK_FALSE(observed);
                    CHECK(owner->task->ActiveAgent() == agent);

                    if (eventOnly) {
                        const AgentHandle urgent{agent.incarnation, {1, 1}};
                        auto blocker = std::make_shared<SchedulerTestSupport::Probe>();
                        REQUIRE(scheduler.Value()
                                    ->Register(urgent, MakeIdentity<AgentId>(99), {.priority = AiTaskPriority::Urgent}, plan, blocker)
                                    .HasValue());
                        const auto saturated = scheduler.Value()->EvaluateAtDecision(tick);
                        REQUIRE(saturated.HasValue());
                        CHECK(saturated.Value().deferred == 1);
                        CHECK(blocker->evaluations == 1);
                        REQUIRE(scheduler.Value()->CommitAtIntentDispatch(tick).HasValue());
                        REQUIRE(scheduler.Value()->Unregister(urgent).HasValue());
                        ++tick;
                        CHECK_FALSE(runtime.SyncDecisionQueryAtBlackboardSync(*owner->task, current, tick, &observed).Value());
                    }
                    const auto cancelled = scheduler.Value()->EvaluateAtDecision(tick);
                    REQUIRE(cancelled.HasValue());
                    CHECK(cancelled.Value().evaluated == 1);
                    CHECK(cancelled.Value().failed == 0);
                    REQUIRE(scheduler.Value()->CommitAtIntentDispatch(tick).HasValue());
                    CHECK_FALSE(owner->task->ActiveAgent().IsValid());
                    const auto snapshot = runtime.CaptureDecisionSnapshotAtSafePoint(agent);
                    REQUIRE(snapshot.HasValue());
                    CHECK_FALSE(snapshot.Value().Read(key).Value());
                    CHECK_FALSE(observed);
                    CHECK(owner->admissions == 1);
                    if (eventOnly) {
                        const auto idle = scheduler.Value()->EvaluateAtDecision(tick + 1);
                        REQUIRE(idle.HasValue());
                        CHECK(idle.Value().evaluated == 0);
                        REQUIRE(scheduler.Value()->CommitAtIntentDispatch(tick + 1).HasValue());
                    }
                    return;
                }
                if (tick != 1) {
                    std::optional<DecisionQueryPublication> rejectedPublication;
                    const auto rejected = runtime.SyncDecisionQueryAtBlackboardSync(*owner->task, foreignView, tick, &rejectedPublication);
                    CHECK(rejected.HasError());
                    if (rejected.HasError())
                        TestSupport::ExpectError(rejected, AIErrors::EnvironmentQueryContextStale);
                    CHECK_FALSE(rejectedPublication);
                    std::optional<DecisionQueryPublication> observed;
                    const auto sync = runtime.SyncDecisionQueryAtBlackboardSync(*owner->task, view, tick, &observed);
                    REQUIRE(sync.HasValue());
                    published = sync.Value();
                    if (observed) {
                        CHECK(observed->status == QueryExecutionStatus::Completed);
                        CHECK(observed->blackboardCommitted == published);
                        if (!observed->blackboardCommitted)
                            ++resultPublications;
                    }
                    if (published)
                        CHECK(observed);
                    const auto snapshot = runtime.CaptureDecisionSnapshotAtSafePoint(agent);
                    REQUIRE(snapshot.HasValue());
                    const auto value = snapshot.Value().Read(key);
                    REQUIRE(value.HasValue());
                    CHECK(value.Value().has_value() == published);
                    if (published)
                        CHECK(std::holds_alternative<Math::WorldCoordinate64>(std::get<BlackboardScalarValue>(*value.Value())));
                    const auto decision = scheduler.Value()->EvaluateAtDecision(tick);
                    REQUIRE(decision.HasValue());
                    CHECK(decision.Value().failed == 0);
                    if (eventOnly && tick <= 3)
                        CHECK(decision.Value().evaluated == 0);
                    resumedSlices += decision.Value().evaluated;
                    REQUIRE(scheduler.Value()->CommitAtIntentDispatch(tick).HasValue());
                }
                AiWorkBudget budget{tick < 3 ? 0U : 128U};
                owner->task->AdvanceQuery(tick, {budget, budget, budget});
            }
            CHECK(resultPublications == 1);
            REQUIRE(published);
            if (eventOnly)
                CHECK(resumedSlices == 2);
            CHECK_FALSE(owner->task->ActiveAgent().IsValid());
            runtime.BeginShutdown();
            CHECK(owner->observed->IsCancellationRequested());
        }

        /** @brief Rejects the detached resource transaction after its AI identity phase prepared. */
        class RejectReplayResourceReplacement final : public Runtime::SceneStructuralParticipant {
        public:
            Runtime::SceneStructuralOwner Owner() const noexcept override {
                return Runtime::SceneStructuralOwner::Gameplay;
            }

            Result<std::unique_ptr<Runtime::SceneStructuralCandidate>> Prepare(const Runtime::RuntimeSceneView &,
                                                                               std::span<const Runtime::RuntimeEntityView>,
                                                                               std::span<const Runtime::EntityRef>) override {
                return Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>::Failure(MakeError(AIErrors::SceneActivationInvalid));
            }
        };

        TEST_CASE("Cooked decision replay cannot adopt a resource transaction published after evaluation starts",
                  "[unit][ai][scene][decision_reservation][replay]") {
            enum class Boundary {
                Observed,
                Evaluating,
                Armed,
                Inspection,
                Rejected
            };
            const auto boundary =
                GENERATE(Boundary::Observed, Boundary::Evaluating, Boundary::Armed, Boundary::Inspection, Boundary::Rejected);
            Fixture fixture;
            auto source = TaskTree(11);
            source.executionTask = MakeIdentity<TaskId>(9000);
            const auto plan = fixture.Compile(std::span{&source, 1}, 11);
            auto authored = SceneFixture(fixture, *plan);
            authored.descriptor.cookedPlan = plan;
            const std::array descriptors{authored.descriptor};
            Runtime::SceneDefinitionBuilder builder{{7}, {1}};
            builder.Add({.object = {1}, .components = {.aiAgent = authored.agent.agent, .aiController = authored.agent.controller}});
            builder.Add({.object = {2}});
            const auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());

            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {}}).Value();
            Assets::AssetRegistry registry;
            REQUIRE(registry.Publish(std::vector<Assets::AssetRecord>{}).status == Assets::AssetRegistryBuildStatus::Complete);
            Assets::MemoryAssetProvider bytes;
            Assets::AssetLoadService loads{jobs, bytes};
            Runtime::RuntimeSceneService scenes{registry, loads, {}, authored.binding.scene};
            REQUIRE(scenes.AddActivationParticipant(std::make_unique<AiSceneActivationParticipant>(runtime, descriptors)).HasValue());
            REQUIRE(scenes.AddStructuralParticipant(runtime.MakeStructuralParticipant(descriptors)).HasValue());
            if (boundary == Boundary::Rejected)
                REQUIRE(scenes.AddStructuralParticipant(std::make_unique<RejectReplayResourceReplacement>()).HasValue());
            REQUIRE(scenes.Startup({}).HasValue());
            REQUIRE(scenes.QueuePreparation(definition.Value()).HasValue());
            const CancellationToken cancellation;
            const auto cutoff = [&](const std::uint64_t frame) {
                REQUIRE(scenes
                            .OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges,
                                     {.frameNumber = frame, .cancellation = cancellation})
                            .HasValue());
            };
            cutoff(1);
            const auto original = scenes.ActiveScene();
            REQUIRE(original);
            const auto unrelated = original->Find({2});
            REQUIRE(unrelated);
            const auto agent = runtime.CapabilityAtSafePoint().ResolveAgent(authored.agent.agent.agent).Value();
            const auto scheduler = runtime.TaskSchedulerAtSafePoint().Value();

            constexpr std::uint64_t tick = 1;
            constexpr std::size_t canonicalBudget = 4096;
            if (boundary == Boundary::Inspection)
                REQUIRE(runtime.ArmDecisionTraceAtSafePoint(agent, tick).HasValue());
            else
                REQUIRE(runtime.ArmDecisionReplayAtSafePoint(agent, tick).HasValue());
            const auto evaluate = [&](const std::uint64_t fixedTick) {
                REQUIRE(scheduler->EvaluateAtDecision(fixedTick).Value().evaluated == 1);
                REQUIRE(scheduler->CommitAtIntentDispatch(fixedTick).HasValue());
            };
            if (boundary != Boundary::Armed && boundary != Boundary::Evaluating)
                evaluate(tick);

            const auto revision = original->StructuralRevision();
            const Runtime::SceneStructuralAdmission admission{original->RuntimeId(), registry.Snapshot().Revision()};
            Runtime::SceneCommandBuffer replacement;
            replacement.Destroy(*unrelated);
            REQUIRE(replacement.CreateGroup({{.info = {.authoredObject = Runtime::SceneObjectId{2}}}}, {}, admission).HasValue());
            const auto tracked = scenes.QueueTrackedStructuralCommands(std::move(replacement));
            REQUIRE(tracked.HasValue());
            if (boundary == Boundary::Evaluating) {
                fixture.probe.onStart = [&] {
                    cutoff(2);
                };
                evaluate(tick);
                fixture.probe.onStart = {};
            } else {
                cutoff(2);
            }
            const auto current = scenes.ActiveScene();
            REQUIRE(current);
            REQUIRE(current->SameIncarnation(*original));
            REQUIRE(tracked.Value()->Complete());
            if (boundary == Boundary::Rejected) {
                REQUIRE(tracked.Value()->Failure());
                CHECK(tracked.Value()->Failure()->code.Value() == AIErrors::SceneActivationInvalid.code.Value());
                CHECK(current->StructuralRevision() == revision);
                CHECK(current->Find({2}) == unrelated);
            } else {
                REQUIRE(tracked.Value()->ResultValue());
                CHECK(current->StructuralRevision() > revision);
                REQUIRE(current->Find({2}));
                CHECK(current->Find({2}) != unrelated);
            }
            CHECK(runtime.CapabilityAtSafePoint().ResolveAgent(authored.agent.agent.agent).Value() == agent);

            if (boundary == Boundary::Armed)
                evaluate(tick);
            if (boundary == Boundary::Observed || boundary == Boundary::Evaluating) {
                TestSupport::ExpectError(runtime.CaptureDecisionReplayAtSafePoint(*current, tick, canonicalBudget),
                                         AIErrors::CanonicalRestoreStale);
                REQUIRE(runtime.TakeDecisionTraceAtSafePoint(*current, agent, tick).HasValue());
                REQUIRE(runtime.ArmDecisionReplayAtSafePoint(agent, tick + 1).HasValue());
                evaluate(tick + 1);
                const auto next = runtime.CaptureDecisionReplayAtSafePoint(*current, tick + 1, canonicalBudget);
                REQUIRE(next.HasValue());
                CHECK(next.Value().sceneStructureRevision == current->StructuralRevision());
            } else if (boundary == Boundary::Inspection) {
                const auto trace = runtime.TakeDecisionTraceAtSafePoint(*current, agent, tick);
                REQUIRE(trace.HasValue());
                CHECK(trace.Value()->Header().tick == tick);
            } else {
                const auto replay = runtime.CaptureDecisionReplayAtSafePoint(*current, tick, canonicalBudget);
                REQUIRE(replay.HasValue());
                CHECK(replay.Value().sceneStructureRevision == current->StructuralRevision());
            }
        }

        /** @brief Hashes explicitly selected fixture values without serializing host memory layout. */
        Sha256Digest HashReplayValues(std::initializer_list<std::uint64_t> values) {
            Sha256Builder builder;
            for (const auto value : values) {
                std::array<std::byte, sizeof(value)> bytes{};
                for (std::size_t i = 0; i < bytes.size(); ++i)
                    bytes[i] = static_cast<std::byte>((value >> (i * 8)) & 0xffU);
                REQUIRE(builder.Update(bytes));
            }
            return builder.Finalize();
        }

        constexpr std::size_t BoundaryIndex(const AiReplayBoundary boundary) noexcept {
            return static_cast<std::size_t>(boundary);
        }

        struct PointReplay final {
            static constexpr std::size_t TickCount = 6;
            AiReplayManifest manifest;
            std::array<AiReplayTick, TickCount> ticks;
            std::array<std::shared_ptr<const DecisionStepTrace>, TickCount> traces;
            std::array<std::size_t, TickCount> evaluatedWork{};
            std::size_t committedQueries{};
        };

        /** @brief Projects the actual owner-issued coordinate or explicit absence at query publication. */
        Sha256Digest HashPointQueryOutput(const BlackboardSnapshot &snapshot, const BlackboardKeyId key, const bool committed) {
            const auto value = snapshot.Read(key);
            REQUIRE(value.HasValue());
            if (!value.Value())
                return HashReplayValues({false, committed});
            const auto point = std::get<Math::WorldCoordinate64>(std::get<BlackboardScalarValue>(*value.Value()));
            const auto [x, y, z] = point.Millimeters();
            return HashReplayValues(
                {true, committed, static_cast<std::uint64_t>(x), static_cast<std::uint64_t>(y), static_cast<std::uint64_t>(z)});
        }

        /** @brief Runs fixed sync, query advance and decision phases on independent real Scene and AI owners. */
        PointReplay ReplayPointDecision(const bool captureDecisionEvidence, const bool changeLastSceneInput = false,
                                        const std::uint64_t runtimeIdentity = 7) {
            Fixture fixture;
            auto setup = PreparePointDecision(fixture);
            auto selected = SceneFixture(fixture, *setup.decision);
            selected.descriptor.cookedPlan = setup.decision;
            selected.binding.incarnation = AiRuntimeIncarnation::Create(runtimeIdentity).Value();
            selected.binding.scene = Runtime::SceneRuntimeId{runtimeIdentity};
            selected.owner.runtime = selected.binding.scene;
            selected.agent.owner = selected.owner;
            Runtime::SceneDefinitionBuilder builder{{7}, {1}};
            builder.Add({.object = {1}, .components = {.aiAgent = selected.agent.agent, .aiController = selected.agent.controller}});
            const auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());
            auto live = Runtime::RuntimeScene::Create(definition.Value(), selected.binding.scene);
            REQUIRE(live.HasValue());
            using enum AiReplayBoundary;
            constexpr auto Captured = AiReplayCoverage::Deterministic;
            const auto source = live.Value()->View();
            PointReplay replay;
            auto &profile = replay.manifest.boundaries;
            profile[BoundaryIndex(SceneInput)] = {Captured, 1,
                                                  HashReplayValues({source.DefinitionId().value, source.DefinitionRevision().value})};
            const auto queryVersion = setup.query.ResultSchema().version;
            profile[BoundaryIndex(QueryPublication)] = {Captured, queryVersion, setup.queryContent};
            profile[BoundaryIndex(CanonicalAi)] = {Captured, AiCanonicalRecordVersion, setup.decision->Digest()};
            if (captureDecisionEvidence) {
                replay.manifest.decisionSubject = selected.agent.agent.agent;
                profile[BoundaryIndex(Decision)] = {Captured, DecisionTraceHeader::CurrentVersion, setup.decision->Digest()};
            }
            auto owner =
                std::make_shared<PointQueryOwner>(*live.Value(), selected.owner, std::move(setup.query), std::move(setup.registry));
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = AiSceneRuntime::Create({}, AiSceneCookedDecisionExecution{jobs, {}, {}, owner}).Value();
            auto publication = TestSupport::Publish(runtime, selected);
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            REQUIRE(owner->task);
            constexpr std::size_t CanonicalBudget = 4096;
            for (std::size_t index = 0; index < replay.ticks.size(); ++index) {
                auto &frame = replay.ticks[index];
                frame.tick = index + 1;
                if (changeLastSceneInput && frame.tick == replay.ticks.size()) {
                    Runtime::SceneCommandBuffer commands;
                    commands.SetLocalTransform(selected.owner, {.translation = {4, 0, 0}});
                    REQUIRE(live.Value()->Commit(commands).HasValue());
                }
                const auto scene = live.Value()->View();
                const auto translation = scene.Get(selected.owner).Value().localTransform->translation;
                frame.observations[BoundaryIndex(SceneInput)] =
                    AiReplayObservation{{scene.DefinitionRevision().value, scene.StructuralRevision()},
                                        HashReplayValues({std::bit_cast<std::uint32_t>(translation.x),
                                                          std::bit_cast<std::uint32_t>(translation.y),
                                                          std::bit_cast<std::uint32_t>(translation.z)})};
                const auto sync = runtime.SyncDecisionQueryAtBlackboardSync(*owner->task, scene, frame.tick);
                REQUIRE(sync.HasValue());
                replay.committedQueries += sync.Value() ? 1 : 0;
                AiWorkBudget budget{128};
                owner->task->AdvanceQuery(frame.tick, {budget, budget, budget});
                const auto snapshot = runtime.CaptureDecisionSnapshotAtSafePoint(agent);
                REQUIRE(snapshot.HasValue());
                const auto revision = snapshot.Value().CapturedRevision();
                frame.observations[BoundaryIndex(QueryPublication)] =
                    AiReplayObservation{{queryVersion, revision}, HashPointQueryOutput(snapshot.Value(), setup.key, sync.Value())};
                if (captureDecisionEvidence)
                    REQUIRE(runtime.ArmDecisionReplayAtSafePoint(agent, frame.tick).HasValue());
                const auto evaluated = scheduler->EvaluateAtDecision(frame.tick);
                REQUIRE(evaluated.HasValue());
                REQUIRE(evaluated.Value().failed == 0);
                replay.evaluatedWork[index] = evaluated.Value().workUnits;
                if (captureDecisionEvidence) {
                    TestSupport::ExpectError(runtime.CaptureDecisionReplayAtSafePoint(scene, frame.tick, CanonicalBudget),
                                             AIErrors::SchedulerPhaseInvalid);
                }
                REQUIRE(scheduler->CommitAtIntentDispatch(frame.tick).HasValue());
                const auto digest = [&]() {
                    if (!captureDecisionEvidence) {
                        const auto state = runtime.CaptureCanonicalState(scene, CanonicalBudget);
                        REQUIRE(state.HasValue());
                        return HashAiReplayCanonicalState(state.Value(), CanonicalBudget);
                    }
                    TestSupport::ExpectError(runtime.CaptureDecisionReplayAtSafePoint({}, frame.tick, CanonicalBudget),
                                             AIErrors::CanonicalRestoreStale);
                    TestSupport::ExpectError(runtime.CaptureDecisionReplayAtSafePoint(scene, frame.tick, 0),
                                             AIErrors::CanonicalStateInvalid);
                    const auto capture = runtime.CaptureDecisionReplayAtSafePoint(scene, frame.tick, CanonicalBudget);
                    REQUIRE(capture.HasValue());
                    frame.decision = capture.Value().Decision();
                    replay.traces[index] = capture.Value().trace;
                    TestSupport::ExpectError(runtime.CaptureDecisionReplayAtSafePoint(scene, frame.tick, CanonicalBudget),
                                             AIErrors::CanonicalRestoreStale);
                    return HashAiReplayCanonicalState(capture.Value().canonical, CanonicalBudget);
                }();
                REQUIRE(digest.HasValue());
                frame.observations[BoundaryIndex(CanonicalAi)] =
                    AiReplayObservation{{scene.DefinitionRevision().value, frame.tick}, digest.Value()};
            }
            CHECK(owner->admissions == 1);
            return replay;
        }

        TEST_CASE("Scene query and decision replay diagnoses the first changed boundary", "[unit][ai][qualification][replay]") {
            using enum AiReplayBoundary;
            const auto baseline = ReplayPointDecision(true);
            const auto repeated = ReplayPointDecision(true, false, 8);
            const auto withoutTrace = ReplayPointDecision(false, false, 9);
            const auto compare = [&](const PointReplay &other) {
                return CompareAiReplayEvidence(baseline.manifest, baseline.ticks, other.manifest, other.ticks);
            };
            REQUIRE(compare(repeated).HasValue());
            CHECK_FALSE(compare(repeated).Value());
            CHECK(baseline.traces.front()->Header().blackboard.agent != repeated.traces.front()->Header().blackboard.agent);
            auto noEvidence = baseline.ticks;
            for (auto &tick : noEvidence)
                tick.decision.reset();
            const auto timing = CompareAiReplayEvidence(withoutTrace.manifest, noEvidence, withoutTrace.manifest, withoutTrace.ticks);
            REQUIRE(timing.HasValue());
            CHECK_FALSE(timing.Value());
            CHECK(baseline.evaluatedWork == withoutTrace.evaluatedWork);
            CHECK(baseline.committedQueries == 1);
            CHECK(baseline.traces.back()->Header().outcome == AiTaskState::Succeeded);
            CHECK(baseline.ticks.front().observations[BoundaryIndex(CanonicalAi)]->canonical !=
                  baseline.ticks.back().observations[BoundaryIndex(CanonicalAi)]->canonical);

            SECTION("first difference identifies the changed committed Scene boundary") {
                const auto changedInput = compare(ReplayPointDecision(true, true));
                REQUIRE(changedInput.HasValue());
                REQUIRE(changedInput.Value());
                CHECK(changedInput.Value()->boundary == SceneInput);
                CHECK(changedInput.Value()->tick == PointReplay::TickCount);
                REQUIRE(changedInput.Value()->recorded);
                CHECK(changedInput.Value()->recorded->generation ==
                      baseline.ticks.back().observations[BoundaryIndex(SceneInput)]->stamp.generation);
            }
            SECTION("stale traces and undeclared observations reject before comparison") {
                auto malformed = repeated;
                ++malformed.ticks.back().decision->blackboardRevision;
                TestSupport::ExpectError(compare(malformed), AIErrors::CanonicalStateInvalid);
                malformed = repeated;
                malformed.ticks.front().observations[BoundaryIndex(Physics)] =
                    *malformed.ticks.front().observations[BoundaryIndex(SceneInput)];
                TestSupport::ExpectError(compare(malformed), AIErrors::CanonicalStateInvalid);
            }
            SECTION("valid unequal windows report the exact first missing tick") {
                const auto incomplete = CompareAiReplayEvidence(baseline.manifest, baseline.ticks, repeated.manifest,
                                                                std::span{repeated.ticks}.first(PointReplay::TickCount - 1));
                REQUIRE(incomplete.HasValue());
                REQUIRE(incomplete.Value());
                CHECK(incomplete.Value()->tick == PointReplay::TickCount);
                CHECK_FALSE(incomplete.Value()->boundary);
            }
            SECTION("manifest versions and content must agree before any tick comparison") {
                auto incompatible = repeated;
                ++incompatible.manifest.boundaries[BoundaryIndex(Decision)].schemaVersion;
                TestSupport::ExpectError(compare(incompatible), AIErrors::CanonicalSchemaUnsupported);
                TestSupport::ExpectError(CompareAiReplayEvidence(incompatible.manifest, incompatible.ticks, incompatible.manifest,
                                                                 incompatible.ticks),
                                         AIErrors::CanonicalSchemaUnsupported);
                incompatible = repeated;
                incompatible.manifest.boundaries[BoundaryIndex(QueryPublication)].content = HashReplayValues({12});
                TestSupport::ExpectError(compare(incompatible), AIErrors::CanonicalSchemaUnsupported);
            }
            SECTION("nondeterministic boundaries remain explicitly excluded") {
                auto profile = baseline.manifest;
                profile.boundaries[BoundaryIndex(Navigation)] = {AiReplayCoverage::Nondeterministic, 1, HashReplayValues({17})};
                const auto excluded = CompareAiReplayEvidence(profile, baseline.ticks, profile, repeated.ticks);
                REQUIRE(excluded.HasValue());
                CHECK_FALSE(excluded.Value());
                auto falselyClaimed = repeated.ticks;
                falselyClaimed.front().observations[BoundaryIndex(Navigation)] =
                    *repeated.ticks.front().observations[BoundaryIndex(SceneInput)];
                TestSupport::ExpectError(CompareAiReplayEvidence(profile, baseline.ticks, profile, falselyClaimed),
                                         AIErrors::CanonicalStateInvalid);
            }
        }

        TEST_CASE("Cooked controller publication rejects a provider retired after Scene preparation",
                  "[unit][ai][scene][decision_reservation][composition]") {
            Fixture fixture;
            const std::array sources{TaskTree(1)};
            const auto plan = fixture.Compile(sources, 1);
            auto scene = SceneFixture(fixture, *plan);
            scene.descriptor.cookedPlan = plan;
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto prepared = runtime.PrepareScene(scene.binding, std::array{scene.agent}, std::array{scene.descriptor});
            REQUIRE(prepared.HasValue());
            REQUIRE(prepared.Value()->ValidatePublication().HasValue());
            fixture.admission->store(false);
            TestSupport::ExpectError(prepared.Value()->ValidatePublication(), AIErrors::ControllerDescriptorIncompatible);
            CHECK(runtime.Snapshot().HasError());
            CHECK(fixture.probe.factories == 0);
        }

        /** @brief Builds the two-option plan and gives the learned task an optional eligibility requirement. */
        auto BuildUtilityPolicyPlan(Fixture &fixture, TaskId learned, bool eligible, BlackboardKeyId feature = {}) {
            auto source = UtilitySource();
            auto &utility = std::get<UtilityDecisionSource>(source.body);
            const auto scalar = utility.requirements.front().key;
            const auto absent = MakeIdentity<BlackboardKeyId>(102);
            std::vector keys{BlackboardKeyDescriptor{.key = scalar,
                                                     .kind = BlackboardValueKind::Scalar,
                                                     .defaultValue = BlackboardValue{BlackboardScalarValue{0.5}}},
                             BlackboardKeyDescriptor{.key = absent,
                                                     .kind = BlackboardValueKind::Scalar,
                                                     .presence = BlackboardKeyPresence::Optional}};
            if (feature.IsValid()) {
                source.executionTask = MakeIdentity<TaskId>(9000);
                keys.push_back({.key = feature,
                                .kind = BlackboardValueKind::SignedInteger,
                                .defaultValue = BlackboardValue{BlackboardScalarValue{std::int64_t{12}}}});
            }
            auto schema = BlackboardSchema::Capture({.identity = SchemaId(), .keys = keys});
            REQUIRE(schema.HasValue());
            fixture.schema = std::make_shared<const BlackboardSchema>(std::move(schema).Value());
            const auto fallback = utility.options.front().option.action;
            auto preference = utility.options.front();
            preference.option.id = preference.provider.id = Node(3);
            preference.option.action = learned;
            preference.option.priority = 0.5;
            if (!eligible) {
                auto requirement = utility.requirements.front();
                requirement.key = absent;
                utility.requirements.push_back(requirement);
                preference.option.considerations.front().key = absent;
            }
            utility.options.push_back(std::move(preference));
            return std::pair{fixture.Compile(std::span{&source, 1}, 1), fallback};
        }

        /** @brief Prepares one model row and its exact registered task declaration. */
        auto CookUtilityPolicy(TaskId modelTask) {
            AiCapabilityDescriptorRegistry declarations;
            REQUIRE(declarations.Register({modelTask, SchemaId()}).HasValue());
            const auto tasks = declarations.Freeze();
            const auto target = MakeIdentity<LocalPolicyTargetId>(1);
            const std::array targets{target};
            const std::array features{MakeIdentity<LocalPolicyFeatureId>(1)};
            const std::array<std::int16_t, 1> weights{1};
            const std::array rows{LocalPolicyRowSource{modelTask, 0, weights}};
            auto model = LocalLearnedPolicy::Cook({MakeIdentity<LocalPolicyModelId>(1), 1, targets, features, rows},
                                                  {target, true, sizeof(LocalLearnedPolicy), 3}, tasks, SchemaId());
            REQUIRE(model.HasValue());
            return std::pair{std::move(model).Value(), tasks};
        }

        /** @brief Verifies selection and continuation without allowing inference to replace a running task. */
        void CheckUtilityPolicySteps(const auto &step, const auto &probe, TaskId expectedTask, const AiWorkBudget &modelBudget) {
            const auto first = step(1);
            REQUIRE(first.HasValue());
            CHECK(first.Value() == AiTaskState::Running);
            REQUIRE(probe.calls.size() == 1);
            CHECK(probe.calls.front() == "start:" + std::to_string(expectedTask.Value()));
            const auto spent = modelBudget.Remaining();
            const auto next = step(2);
            REQUIRE(next.HasValue());
            CHECK(next.Value() == AiTaskState::Succeeded);
            CHECK(modelBudget.Remaining() == spent);
            CHECK(probe.starts == 1);
            CHECK(probe.resumes == 1);
        }

        /** @brief Binds the Utility plan to a real Scene task and keeps its reservation alive in the instance. */
        auto BindUtilityPolicy(Fixture &fixture, AiSceneRuntime &runtime, AgentHandle agent,
                               const std::shared_ptr<const CookedDecisionPlan> &plan) {
            const auto parentTask = MakeIdentity<TaskId>(9000);
            const auto parent = runtime.StartTaskAtSafePoint(agent, parentTask);
            REQUIRE(parent.HasValue());
            auto reserved = runtime.ReserveDecisionTaskSlotsAtSafePoint(agent, static_cast<std::uint32_t>(plan->Storage().taskSlots));
            REQUIRE(reserved.HasValue());
            auto instance = DecisionGraphInstance::Create(plan, fixture.providers, std::move(reserved).Value(),
                                                          {.taskDefinition = parentTask, .task = parent.Value(), .agent = agent});
            REQUIRE(instance.HasValue());
            return std::move(instance).Value();
        }

        TEST_CASE("Scene-owned Utility runs an eligible learned task or its authored fallback",
                  "[ai][decision_reservation][local-policy]") {
            const auto scenario = GENERATE("preferred", "stale tensor", "no work", "shared work", "scheduler work", "unknown action",
                                           "cancelled", "ineligible");
            Fixture fixture;
            const std::string_view choice = scenario;
            const auto learned = MakeIdentity<TaskId>(5003);
            const auto [plan, fallback] = BuildUtilityPolicyPlan(fixture, learned, choice != "ineligible");
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            const auto publication = TestSupport::Publish(runtime, SceneFixture(fixture, *plan));
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            const auto instance = BindUtilityPolicy(fixture, runtime, agent, plan);
            const auto snapshot = runtime.CaptureDecisionSnapshotAtSafePoint(agent);
            REQUIRE(snapshot.HasValue());

            const auto modelTask = choice == "unknown action" ? MakeIdentity<TaskId>(7000) : learned;
            const auto [model, tasks] = CookUtilityPolicy(modelTask);
            const std::array tensor{LocalPolicyFeature{model.Features().front(), 10}};
            const auto revision = snapshot.Value().CapturedRevision();
            AiWorkBudget modelBudget{choice == "no work" ? 0U : 3U};
            AiWorkBudget agentBudget{100};
            AiWorkBudget globalBudget{100};
            const auto graphWork = plan->MaximumDecisionWorkUnits();
            REQUIRE(graphWork);
            AiWorkBudget schedulerBudget{2 * *graphWork + 3};
            auto &utilityModelBudget = choice == "shared work" ? agentBudget : modelBudget;
            CancellationSource inference;
            if (choice == "cancelled")
                inference.RequestCancellation();
            const LocalPolicyUtilityInput policy{model,
                                                 tasks,
                                                 tensor,
                                                 model.Digest(),
                                                 model.Target(),
                                                 1,
                                                 revision + (choice == "stale tensor" ? 1 : 0),
                                                 choice == "scheduler work" ? schedulerBudget : utilityModelBudget,
                                                 inference.Token()};
            const auto step = [&](const std::uint64_t tick) {
                const DecisionGraphStepInput input{tick, snapshot.Value().Binding(), snapshot.Value(), {}, &agentBudget, &globalBudget};
                if (choice != "scheduler work")
                    return instance->StepWithLocalPolicy(input, policy);
                const auto stepped = instance->StepBudgetedWithLocalPolicy(input, schedulerBudget, policy);
                REQUIRE(stepped.HasValue());
                REQUIRE(stepped.Value());
                return Result<AiTaskState>::Success(*stepped.Value());
            };
            CheckUtilityPolicySteps(step, fixture.probe, choice == "preferred" ? learned : fallback, modelBudget);
            if (choice == "scheduler work")
                CHECK(schedulerBudget.Remaining() == 3);
        }

        TEST_CASE("Scene Utility falls back when only the graph fits the remaining work allowance",
                  "[ai][decision_reservation][local-policy]") {
            const auto graphFits = GENERATE(true, false);
            Fixture fixture;
            const auto learned = MakeIdentity<TaskId>(5003);
            const auto feature = MakeIdentity<BlackboardKeyId>(104);
            const auto [plan, fallback] = BuildUtilityPolicyPlan(fixture, learned, true, feature);
            auto scene = SceneFixture(fixture, *plan);
            scene.descriptor.cookedPlan = plan;
            auto next = scene.agent;
            next.agent.agent = MakeIdentity<AgentId>(2);
            ++next.owner.entity.index;

            auto [model, tasks] = CookUtilityPolicy(learned);
            const auto graphWork = plan->MaximumDecisionWorkUnits().value();
            const auto modelWork = model.RequiredWork() + std::bit_width(MaximumBlackboardKeys);
            const auto binding = std::make_shared<const AiSceneLocalPolicyBinding>(
                AiSceneLocalPolicyBinding{std::make_shared<const LocalLearnedPolicy>(std::move(model)), tasks, {feature}});
            const auto policies =
                std::make_shared<const AiSceneLocalPolicyCatalog>(AiSceneLocalPolicyCatalog{{scene.descriptor.controller, binding}});
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto publication = runtime.PrepareScene(scene.binding, std::array{scene.agent, next}, std::array{scene.descriptor});
            REQUIRE(publication.HasValue());
            REQUIRE(publication.Value()->ValidatePublication().HasValue());
            publication.Value()->Publish();
            const auto globalWork = graphWork + modelWork + (graphFits ? graphWork : graphWork - 1);
            REQUIRE(runtime
                        .ActivateCookedDecisionsAtSafePoint(
                            {.jobs = jobs,
                             .scheduler = {.workUnitsPerTick = globalWork, .mode = AiSchedulingMode::BestEffort},
                             .agent = {.workUnitsPerTick = graphWork + modelWork},
                             .timing = AiCookedDecisionTiming::BestEffortReactive,
                             .localPolicies = policies})
                        .HasValue());
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            const auto tick = scheduler->EvaluateAtDecision(1);
            REQUIRE(tick.HasValue());
            CHECK(tick.Value().failed == 0);
            CHECK(tick.Value().exhausted == (graphFits ? 0 : 1));
            REQUIRE(fixture.probe.calls.size() == (graphFits ? 2 : 1));
            CHECK(fixture.probe.calls.front() == "start:" + std::to_string(learned.Value()));
            if (graphFits)
                CHECK(fixture.probe.calls.back() == "start:" + std::to_string(fallback.Value()));
            REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());

            if (graphFits) {
                const auto resumed = scheduler->EvaluateAtDecision(2);
                REQUIRE(resumed.HasValue());
                CHECK(resumed.Value().failed == 0);
                CHECK(resumed.Value().exhausted == 0);
                CHECK(resumed.Value().workUnits == 2 * graphWork);
                REQUIRE(scheduler->CommitAtIntentDispatch(2).HasValue());
            }
        }

        TEST_CASE("Scene fixed ticks feed a verified model from the current integer Blackboard",
                  "[ai][decision_reservation][local-policy]") {
            const bool outOfRange = GENERATE(false, true);
            enum class Callback {
                Normal,
                DiscardTrace,
                Fail
            };
            const auto callback = GENERATE(Callback::Normal, Callback::DiscardTrace, Callback::Fail);
            const bool discardFromProvider = callback == Callback::DiscardTrace;
            Fixture fixture;
            auto source = UtilitySource();
            source.executionTask = MakeIdentity<TaskId>(9000);
            auto &utility = std::get<UtilityDecisionSource>(source.body);
            const auto scalar = utility.requirements.front().key;
            const auto feature = MakeIdentity<BlackboardKeyId>(104);
            const std::array keys{BlackboardKeyDescriptor{.key = scalar,
                                                          .kind = BlackboardValueKind::Scalar,
                                                          .defaultValue = BlackboardValue{BlackboardScalarValue{0.5}}},
                                  BlackboardKeyDescriptor{.key = feature,
                                                          .kind = BlackboardValueKind::SignedInteger,
                                                          .defaultValue = BlackboardValue{
                                                              BlackboardScalarValue{std::int64_t{outOfRange ? 32768 : 12}}}}};
            auto schema = BlackboardSchema::Capture({.identity = SchemaId(), .keys = keys});
            REQUIRE(schema.HasValue());
            fixture.schema = std::make_shared<const BlackboardSchema>(std::move(schema).Value());
            const auto fallback = utility.options.front().option.action;
            const auto learned = MakeIdentity<TaskId>(5003);
            auto preference = utility.options.front();
            preference.option.id = preference.provider.id = Node(3);
            preference.option.action = learned;
            preference.option.priority = 0.5;
            utility.options.push_back(std::move(preference));
            const auto plan = fixture.Compile(std::span{&source, 1}, 1);
            auto scene = SceneFixture(fixture, *plan);
            scene.descriptor.cookedPlan = plan;
            const auto graphWork = plan->MaximumDecisionWorkUnits();
            REQUIRE(graphWork);

            AiCapabilityDescriptorRegistry declarations;
            REQUIRE(declarations.Register({learned, SchemaId()}).HasValue());
            const auto tasks = declarations.Freeze();
            const auto target = MakeIdentity<LocalPolicyTargetId>(1);
            const std::array targets{target};
            const std::array features{MakeIdentity<LocalPolicyFeatureId>(1)};
            const std::array<std::int16_t, 1> weights{1};
            const std::array rows{LocalPolicyRowSource{learned, 0, weights}};
            auto model = LocalLearnedPolicy::Cook({MakeIdentity<LocalPolicyModelId>(1), 1, targets, features, rows},
                                                  {target, true, sizeof(LocalLearnedPolicy), 3}, tasks, SchemaId());
            REQUIRE(model.HasValue());
            const auto binding = std::make_shared<const AiSceneLocalPolicyBinding>(
                AiSceneLocalPolicyBinding{std::make_shared<const LocalLearnedPolicy>(std::move(model).Value()), tasks, {feature}});
            const auto policies =
                std::make_shared<const AiSceneLocalPolicyCatalog>(AiSceneLocalPolicyCatalog{{scene.descriptor.controller, binding}});
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            const auto publication = TestSupport::Publish(runtime, scene);
            TestSupport::ExpectError(runtime.ActivateCookedDecisionsAtSafePoint(
                                         {.jobs = jobs, .agent = {.workUnitsPerTick = *graphWork}, .localPolicies = policies}),
                                     AIErrors::SchedulerBudgetExhausted);
            CHECK(fixture.probe.factories == 0);
            TestSupport::ExpectError(runtime.ActivateCookedDecisionsAtSafePoint(
                                         {.jobs = jobs, .scheduler = {.workUnitsPerTick = *graphWork}, .localPolicies = policies}),
                                     AIErrors::SchedulerBudgetExhausted);
            CHECK(fixture.probe.factories == 0);
            CHECK(runtime.TaskSchedulerAtSafePoint().HasError());
            REQUIRE(runtime.ActivateCookedDecisionsAtSafePoint({.jobs = jobs, .localPolicies = policies}).HasValue());
            auto *scheduler = runtime.TaskSchedulerAtSafePoint().Value();
            Runtime::SceneDefinitionBuilder builder{Runtime::SceneDefinitionId{7}, Runtime::SceneDefinitionRevision{1}};
            builder.Add(Runtime::RuntimeEntityDefinition{.object = Runtime::SceneObjectId{1}});
            const auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());
            const auto live = Runtime::RuntimeScene::Create(definition.Value(), scene.binding.scene);
            REQUIRE(live.HasValue());
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            const auto expected = outOfRange ? fallback : learned;
            TestSupport::ExpectError(runtime.ArmDecisionReplayAtSafePoint(agent, 1), AIErrors::DecisionAssetActivationInvalid);
            REQUIRE(runtime.ArmDecisionTraceAtSafePoint(agent, 1).HasValue());
            if (callback == Callback::Fail) {
                const auto error = MakeError(AIErrors::CapabilityUnavailable, "Fixture Utility task callback failed.");
                fixture.probe.startOutcome = Result<AiTaskState>::Failure(error);
                const auto evaluated = scheduler->EvaluateAtDecision(1);
                REQUIRE(evaluated.HasValue());
                CHECK_FALSE(evaluated.Value().firstFailure);
                REQUIRE(evaluated.Value().firstAdvisoryFailure);
                REQUIRE(scheduler->CommitAtIntentDispatch(1).HasValue());
                const auto diagnostic = runtime.ReadDecisionFailureAtSafePoint(live.Value()->View());
                REQUIRE(diagnostic.HasValue());
                REQUIRE(diagnostic.Value());
                CHECK(diagnostic.Value()->origin.asset == plan->Root());
                CHECK(diagnostic.Value()->origin.node == (outOfRange ? Node(2) : Node(3)));
                CHECK(diagnostic.Value()->error.code.Value() == error.code.Value());
                CHECK(diagnostic.Value()->error.message == error.message);
                REQUIRE_FALSE(fixture.probe.calls.empty());
                CHECK(fixture.probe.calls.front() == "start:" + std::to_string(expected.Value()));
                CHECK(fixture.probe.cleanups == 1);
                return;
            }
            if (discardFromProvider)
                fixture.probe.onStart = [&] {
                    runtime.DiscardDecisionReplayAtSafePoint(agent, 1);
                };
            for (const std::uint64_t tick : {1, 2}) {
                REQUIRE(scheduler->EvaluateAtDecision(tick).Value().failed == 0);
                REQUIRE(scheduler->CommitAtIntentDispatch(tick).HasValue());
                if (tick == 1) {
                    const auto view = live.Value()->View();
                    if (discardFromProvider) {
                        TestSupport::ExpectError(runtime.TakeDecisionTraceAtSafePoint(view, agent, tick), AIErrors::CanonicalRestoreStale);
                        continue;
                    }
                    TestSupport::ExpectError(runtime.CaptureDecisionReplayAtSafePoint(view, tick, 4096), AIErrors::CanonicalStateInvalid);
                    const auto captured = runtime.TakeDecisionTraceAtSafePoint(view, agent, tick);
                    REQUIRE(captured.HasValue());
                    CHECK(captured.Value()->Header().tick == tick);
                    CHECK(captured.Value()->Header().planDigest == plan->Digest());
                    CHECK(captured.Value()->DroppedRecords() == 0);
                    CHECK(std::ranges::any_of(captured.Value()->Records(), [expected](const DecisionStepRecord &record) {
                        return record.kind == DecisionStepRecordKind::BehaviorNode && record.task == expected;
                    }));
                    CHECK(std::ranges::none_of(captured.Value()->Records(), [feature](const DecisionStepRecord &record) {
                        return record.key == feature;
                    }));
                }
            }
            REQUIRE_FALSE(fixture.probe.calls.empty());
            CHECK(fixture.probe.calls.front() == "start:" + std::to_string(expected.Value()));
            CHECK(fixture.probe.starts == 1);
            CHECK(fixture.probe.resumes == 1);
        }

        TEST_CASE("Scene-owned composed decisions retire tasks before reading revoked snapshots",
                  "[unit][ai][scene][decision_reservation][composition]") {
            Fixture fixture;
            const auto family = GENERATE(DecisionPlanKind::BehaviorTree, DecisionPlanKind::StateMachine, DecisionPlanKind::Utility);
            std::vector sources{TaskTree(1)};
            if (family == DecisionPlanKind::StateMachine)
                sources = {CallingMachine(1, 2, DecisionPlanKind::BehaviorTree), TaskTree(2)};
            if (family == DecisionPlanKind::Utility) {
                fixture.schema = TestSupport::MakeSchema(100, 1, BlackboardValueKind::Scalar, BlackboardScalarValue{0.5});
                sources = {UtilitySource()};
            }
            auto plan = fixture.Compile(sources, 1);
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto scene = SceneFixture(fixture, *plan);
            auto publication = TestSupport::Publish(runtime, scene);
            const auto agent = runtime.Snapshot().Value().Agents().front().handle;
            const auto task = TestSupport::MakeIdentity<TaskId>(9000);
            auto native = runtime.StartTaskAtSafePoint(agent, task);
            REQUIRE(native.HasValue());
            auto reserved = runtime.ReserveDecisionTaskSlotsAtSafePoint(agent, static_cast<std::uint32_t>(plan->Storage().taskSlots));
            REQUIRE(reserved.HasValue());
            const auto first = reserved.Value().FirstSlot();
            const auto token = reserved.Value().Cancellation();
            CancellationSource operation;
            CancellationSource capability;
            AiTaskOperationContext parent{task, native.Value(), agent, operation.Token(), capability.Token()};
            auto created = DecisionGraphInstance::Create(plan, fixture.providers, std::move(reserved).Value(), parent);
            REQUIRE(created.HasValue());
            auto instance = std::move(created).Value();
            auto snapshot = runtime.CaptureDecisionSnapshotAtSafePoint(agent);
            REQUIRE(snapshot.HasValue());
            AiWorkBudget agentBudget{100};
            AiWorkBudget globalBudget{100};
            auto started = instance->Step({1, snapshot.Value().Binding(), snapshot.Value(), {}, &agentBudget, &globalBudget});
            REQUIRE(started.HasValue());
            CHECK(started.Value() == AiTaskState::Running);
            REQUIRE(fixture.probe.tasks.size() == 1);
            CHECK(fixture.probe.tasks.front().slot.index >= first);
            CHECK(fixture.probe.tasks.front() != native.Value());
            SECTION("actual agent disable") {
                REQUIRE(runtime.DisableAtSafePoint(agent).HasValue());
                CHECK(snapshot.Value().Revision().HasError());
            }
            SECTION("operation ancestor") {
                operation.RequestCancellation();
            }
            SECTION("module capability ancestor") {
                capability.RequestCancellation();
            }
            auto cancelled = instance->Step({2, snapshot.Value().Binding(), snapshot.Value(), {}, &agentBudget, &globalBudget});
            REQUIRE(cancelled.HasValue());
            CHECK(cancelled.Value() == AiTaskState::Cancelled);
            CHECK(fixture.probe.starts == 1);
            CHECK(fixture.probe.resumes == 0);
            CHECK(fixture.probe.aborts == 1);
            CHECK(fixture.probe.cleanups == 1);
            instance.reset();
            CHECK(token.IsCancellationRequested());
        }

        TEST_CASE("Scene graph schema rejection consumes its reservation without invoking provider factories",
                  "[unit][ai][scene][decision_reservation][composition]") {
            Fixture fixture;
            const std::array sources{TaskTree(1)};
            auto plan = fixture.Compile(sources, 1);
            TestSupport::RestoreHarness h;
            auto reserved = h.runtime.ReserveDecisionTaskSlotsAtSafePoint(h.handle, 4);
            REQUIRE(reserved.HasValue());
            const auto token = reserved.Value().Cancellation();
            const auto task = TestSupport::MakeIdentity<TaskId>(9000);
            auto native = h.runtime.StartTaskAtSafePoint(h.handle, task);
            REQUIRE(native.HasValue());
            AiTaskOperationContext operation{task, native.Value(), h.handle};
            auto rejected = DecisionGraphInstance::Create(plan, fixture.providers, std::move(reserved).Value(), operation);
            TestSupport::ExpectError(rejected, AIErrors::DecisionAssetSchemaIncompatible);
            CHECK(fixture.probe.factories == 0);
            CHECK(token.IsCancellationRequested());
            auto next = h.runtime.ReserveDecisionTaskSlotsAtSafePoint(h.handle, 1);
            REQUIRE(next.HasValue());
            CHECK(next.Value().FirstSlot() == 5);
        }
    }  // namespace
}  // namespace Horo::AI
