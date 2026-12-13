#include "AITaskSchedulerTestSupport.h"
#include "AiSceneTestSupport.h"
#include "BehaviorTreeAsyncTestSupport.h"
#include "DecisionGraphCompilerTestSupport.h"
#include "Horo/AI/AINavigationIntentDispatch.h"
#include "Horo/AI/AINavigationMovementTask.h"
#include "navigation/NavigationCoordinatorTestFixtures.h"

#include <catch2/generators/catch_generators.hpp>
#include <stdexcept>

namespace Horo::AI {
    namespace {
        using namespace Navigation;
        using namespace Navigation::CoordinatorTestSupport;

        /** @brief Provider returning a complete route or a valid unreachable result. */
        class TaskProvider final : public INavigationQueryBackend {
        public:
            explicit TaskProvider(bool unreachable) : unreachable_(unreachable) {}

            NavigationProviderCapabilities Capabilities() const noexcept override {
                return MakeAvailablePathQueryCapabilities(1, Request().requirement.limits, 1);
            }

            Result<NavigationPath> FindPath(const NavigationPathRequest &request, const CancellationToken &) const override {
                NavigationPath result;
                result.sourceGeneration = request.topology;
                result.status = unreachable_ ? NavigationPathStatus::Unreachable : NavigationPathStatus::Reachable;
                if (!unreachable_) {
                    const auto polygon = NavigationQueryProvenance{.world = request.world, .topology = request.topology};
                    result.waypoints = {{request.start, {.kind = NavigationPathWaypointKind::Start, .polygon = polygon}},
                                        {request.destination, {.kind = NavigationPathWaypointKind::Destination, .polygon = polygon}}};
                }
                return Result<NavigationPath>::Success(std::move(result));
            }

        private:
            bool unreachable_;
        };

        /** @brief Owns the actual AI execution, query coordinator and separately registered Navigation movement owner. */
        struct Fixture final {
            JobSystem jobs{{.workerCount = 0}};
            NavigationWorldLifecycle world{NavigationWorldLifecycle::Create(4).Value()};
            NavigationCoordinator coordinator{NavigationCoordinator::Create(jobs, Limits()).Value()};
            NavigationAgentRegistry registry{NavigationAgentRegistry::Create({.maximumAgents = 2}).Value()};
            NavigationAgentSceneBinding binding{World(), Activation().scene, Activation().sceneGeneration};
            AiSceneRuntime ai{AiSceneRuntime::Create().Value()};
            std::unique_ptr<AiSceneActivationCandidate> scene;
            std::unique_ptr<NavigationAgentSceneCandidate> agents;
            std::unique_ptr<NavigationMovementController> movement;
            AiRuntimeCapability capability;
            AgentHandle agent;
            TaskHandle task;

            explicit Fixture(bool unreachable = false, std::uint32_t navEntity = 1) {
                Activate(world, std::make_unique<TaskProvider>(unreachable));
                const auto source = TestSupport::MakeFixture(1, 10, binding.scene.Value(), 1);
                scene = TestSupport::Publish(ai, source);
                capability = ai.CapabilityAtSafePoint();
                agent = capability.ResolveAgent(source.agent.agent.agent).Value();
                task = capability.StartTask(agent, {TestSupport::MakeIdentity<TaskId>(55)}).Value();
                const NavigationAgentDescriptor desc{.owner = {binding.scene, navEntity, 1},
                                                     .profile = NavigationAgentProfileId::Create(1).Value(),
                                                     .filter = Request().filter};
                agents = std::move(registry.PrepareScene(binding, std::array{desc})).Value();
                agents->Publish();
                const auto handle = registry.Snapshot().Value().Agents().front().handle;
                movement = std::move(NavigationMovementController::Create(registry, world, coordinator, handle, Caller())).Value();
            }

            NavigationMovementObservation At(std::uint64_t tick) const {
                return {.binding = binding,
                        .position = {},
                        .stepSeconds = 0.1F,
                        .path = {.provenance = Source(), .linkRevision = 1, .goalRevision = 1, .tick = tick}};
            }

            NavigationMovementRequest Move() const {
                return {.destination = {10, 0, 0}, .query = Request().requirement, .capabilityRevision = 1};
            }

            void PublishPath(const std::uint64_t submittedTick = 0) {
                REQUIRE(coordinator.Dispatch(submittedTick) == 1);
                jobs.Shutdown(ShutdownPolicy::Drain);
                const std::array callers{Caller()};
                REQUIRE(coordinator.Commit(Current(callers, submittedTick + 1)) == 1);
            }
        };
    }  // namespace

    TEST_CASE("AI MoveTo completes only after exact achieved movement feedback", "[ai][navigation][movement]") {
        Fixture fixture;
        auto bound = AiNavigationMovementTask::Start(fixture.capability, fixture.agent, fixture.task, *fixture.movement, fixture.Move(),
                                                     fixture.At(0));
        REQUIRE(bound.HasValue());
        auto task = std::move(bound).Value();
        REQUIRE(task.Advance(fixture.At(0)).Value()->state == NavigationMovementState::Querying);
        fixture.PublishPath();
        const auto following = task.Advance(fixture.At(1));
        REQUIRE(following.HasValue());
        REQUIRE(following.Value()->state == NavigationMovementState::Following);
        auto atGoal = fixture.At(2);
        atGoal.position = fixture.Move().destination;
        const auto latest = task.Advance(atGoal);
        REQUIRE(latest.HasValue());
        CHECK(fixture.capability.InspectTask(fixture.agent, fixture.task).Value().state == AiTaskState::Running);
        ++atGoal.path.tick;
        atGoal.feedback = NavigationMovementFeedback{latest.Value()->operation, latest.Value()->path, latest.Value()->tick, 0.0F};
        REQUIRE(task.Advance(atGoal).Value()->state == NavigationMovementState::Arrived);
        CHECK(fixture.capability.InspectTask(fixture.agent, fixture.task).Value().state == AiTaskState::Succeeded);
    }

    TEST_CASE("AI delayed motion checks the latest Navigation intent before accepting solver results", "[ai][navigation][movement]") {
        Fixture fixture;
        auto bound = AiNavigationMovementTask::Start(fixture.capability, fixture.agent, fixture.task, *fixture.movement, fixture.Move(),
                                                     fixture.At(0));
        REQUIRE(bound.HasValue());
        auto task = std::move(bound).Value();
        const auto first = task.Advance(fixture.At(0));
        REQUIRE(first.HasValue());
        REQUIRE(first.Value());
        const NavigationVelocityWork work{.preferred = *first.Value()};
        REQUIRE(task.ValidateSafeMotionAuthority(work).HasValue());

        SECTION("another tick within the same operation retires the first intent") {
            const auto next = task.Advance(fixture.At(1));
            REQUIRE(next.HasValue());
            REQUIRE(next.Value());
            CHECK(next.Value()->operation == work.preferred.operation);
            TestSupport::ExpectError(task.ValidateSafeMotionAuthority(work), NavigationErrors::StaleSnapshot);
            CHECK(task.ValidateSafeMotionAuthority({.preferred = *next.Value()}).HasValue());
            CHECK(fixture.capability.InspectTask(fixture.agent, fixture.task).Value().state == AiTaskState::Running);
        }
        SECTION("cancellation during the solve reaches the original execution") {
            REQUIRE(fixture.movement->Cancel(work.preferred.operation));
            TestSupport::ExpectError(task.ValidateSafeMotionAuthority(work), NavigationErrors::StaleSnapshot);
            const auto snapshot = fixture.capability.InspectTask(fixture.agent, fixture.task).Value();
            REQUIRE(snapshot.terminal);
            CHECK(snapshot.terminal->cancellationReason == AiTaskCancellationReason::ContextCancelled);
        }
        SECTION("a prepared terminal stop does not survive replacement") {
            REQUIRE(fixture.movement->Cancel(work.preferred.operation));
            const auto stop = task.Advance(fixture.At(1));
            REQUIRE(stop.HasValue());
            REQUIRE(stop.Value());
            REQUIRE(stop.Value()->state == NavigationMovementState::Cancelled);
            const NavigationVelocityWork stopped{.preferred = *stop.Value()};
            REQUIRE(task.ValidateSafeMotionAuthority(stopped).HasValue());
            const auto replacement = fixture.movement->Start(fixture.Move(), fixture.At(1));
            REQUIRE(replacement.HasValue());
            TestSupport::ExpectError(task.ValidateSafeMotionAuthority(stopped), NavigationErrors::StaleSnapshot);
            CHECK(fixture.movement->Status().id == replacement.Value().accepted);
            CHECK(fixture.movement->Status().state == NavigationMovementState::Querying);
        }
    }

    TEST_CASE("AI motion failure retains Navigation retirement at safe publication", "[ai][navigation][movement]") {
        Fixture fixture;
        CancellationSource caller;
        auto request = fixture.Move();
        request.cancellation = caller.Token();
        const auto current = fixture.At(1);
        auto bound = AiNavigationMovementTask::Start(fixture.capability, fixture.agent, fixture.task, *fixture.movement, request, current);
        REQUIRE(bound.HasValue());
        auto task = std::move(bound).Value();
        const auto intent = task.Advance(current);
        REQUIRE(intent.HasValue());
        REQUIRE(intent.Value());

        SECTION("caller cancellation reaches the task as cancellation") {
            caller.RequestCancellation();
            const auto checked = fixture.movement->ValidateIntentAtSafePoint(*intent.Value(), current);
            TestSupport::ExpectError(checked, NavigationErrors::QueryCancelled);
            CHECK(task.FailMotion(checked.ErrorValue()).code.Value() == NavigationErrors::QueryCancelled.code.Value());
            const auto snapshot = fixture.capability.InspectTask(fixture.agent, fixture.task).Value();
            REQUIRE(snapshot.terminal);
            CHECK(snapshot.state == AiTaskState::Cancelled);
            CHECK(snapshot.terminal->cancellationReason == AiTaskCancellationReason::ContextCancelled);
            CHECK_FALSE(snapshot.terminal->failure);
        }
        SECTION("a late failure cannot replace supersession or cancel the new operation") {
            const auto replacement = fixture.movement->Start(fixture.Move(), current);
            REQUIRE(replacement.HasValue());
            (void)task.FailMotion(MakeError(NavigationErrors::StaleSnapshot));
            const auto snapshot = fixture.capability.InspectTask(fixture.agent, fixture.task).Value();
            REQUIRE(snapshot.terminal);
            CHECK(snapshot.terminal->cancellationReason == AiTaskCancellationReason::Superseded);
            CHECK(fixture.movement->Status().id == replacement.Value().accepted);
            CHECK(fixture.movement->Status().state == NavigationMovementState::Querying);
        }
        SECTION("a live operation receives the original solver failure") {
            (void)task.FailMotion(MakeError(NavigationErrors::ProviderFailed));
            const auto snapshot = fixture.capability.InspectTask(fixture.agent, fixture.task).Value();
            REQUIRE(snapshot.terminal);
            REQUIRE(snapshot.terminal->failure);
            CHECK(snapshot.terminal->failure->kind == AiTaskFailureKind::Execution);
            CHECK(snapshot.terminal->failure->cause.code.Value() == NavigationErrors::ProviderFailed.code.Value());
        }
    }

    TEST_CASE("AI movement retains a typed unreachable result on the exact execution", "[ai][navigation][movement]") {
        Fixture fixture(true);
        auto bound = AiNavigationMovementTask::Start(fixture.capability, fixture.agent, fixture.task, *fixture.movement, fixture.Move(),
                                                     fixture.At(0));
        REQUIRE(bound.HasValue());
        auto movementTask = std::move(bound).Value();
        REQUIRE(movementTask.Advance(fixture.At(0)).HasValue());
        fixture.PublishPath();
        const auto result = movementTask.Advance(fixture.At(1));
        REQUIRE(result.HasError());
        CHECK(result.ErrorValue().code.Value() == AIErrors::NavigationTaskUnreachable.code.Value());
        const auto task = fixture.capability.InspectTask(fixture.agent, fixture.task).Value();
        REQUIRE(task.terminal.has_value());
        REQUIRE(task.terminal->failure.has_value());
        CHECK(task.state == AiTaskState::Failed);
        CHECK(task.terminal->failure->cause.code.Value() == result.ErrorValue().code.Value());
    }

    TEST_CASE("AI Follow cannot borrow another entity or retarget a superseding operation", "[ai][navigation][movement]") {
        const bool foreign = GENERATE(false, true);
        Fixture fixture(false, foreign ? 2U : 1U);
        auto follow = fixture.Move();
        follow.mode = NavigationMovementMode::Follow;
        follow.entity = NavigationAgentOwner{fixture.binding.scene, 7, 1};
        auto now = fixture.At(0);
        now.target = NavigationMovementTarget{*follow.entity, follow.destination, 1};
        auto bound = AiNavigationMovementTask::Start(fixture.capability, fixture.agent, fixture.task, *fixture.movement, follow, now);
        if (foreign) {
            REQUIRE(bound.HasError());
            CHECK(bound.ErrorValue().code.Value() == AIErrors::TaskContextInvalid.code.Value());
            CHECK(fixture.movement->Status().state == NavigationMovementState::Idle);
            return;
        }
        REQUIRE(bound.HasValue());
        const auto replacement = fixture.movement->Start(fixture.Move(), now);
        REQUIRE(replacement.HasValue());
        auto movementTask = std::move(bound).Value();
        CHECK_FALSE(movementTask.Advance(now).Value().has_value());
        const auto task = fixture.capability.InspectTask(fixture.agent, fixture.task).Value();
        REQUIRE(task.terminal.has_value());
        CHECK(task.terminal->cancellationReason == AiTaskCancellationReason::Superseded);
        CHECK(fixture.movement->Status().id == replacement.Value().accepted);
        CHECK(fixture.movement->Status().state == NavigationMovementState::Querying);
    }

    TEST_CASE("Retiring an active movement binding cancels its Navigation operation and AI execution", "[ai][navigation][movement]") {
        Fixture fixture;
        {
            const auto bound = AiNavigationMovementTask::Start(fixture.capability, fixture.agent, fixture.task, *fixture.movement,
                                                               fixture.Move(), fixture.At(0));
            REQUIRE(bound.HasValue());
            REQUIRE(fixture.movement->Status().state == NavigationMovementState::Querying);
        }
        CHECK(fixture.movement->Status().state == NavigationMovementState::Cancelled);
        const auto snapshot = fixture.capability.InspectTask(fixture.agent, fixture.task).Value();
        REQUIRE(snapshot.terminal.has_value());
        CHECK(snapshot.state == AiTaskState::Cancelled);
        CHECK(snapshot.terminal->cancellationReason == AiTaskCancellationReason::OwnerShutdown);
    }

    TEST_CASE("Binding teardown delivers prior Navigation cancellation or replacement to AI", "[ai][navigation][movement]") {
        const bool replace = GENERATE(false, true);
        Fixture fixture;
        NavigationMovementId expected;
        {
            const auto bound = AiNavigationMovementTask::Start(fixture.capability, fixture.agent, fixture.task, *fixture.movement,
                                                               fixture.Move(), fixture.At(0));
            REQUIRE(bound.HasValue());
            expected = fixture.movement->Status().id;
            if (replace) {
                const auto replacement = fixture.movement->Start(fixture.Move(), fixture.At(0));
                REQUIRE(replacement.HasValue());
                expected = replacement.Value().accepted;
            } else {
                REQUIRE(fixture.movement->Cancel(expected));
            }
        }
        const auto snapshot = fixture.capability.InspectTask(fixture.agent, fixture.task).Value();
        REQUIRE(snapshot.terminal.has_value());
        CHECK(snapshot.state == AiTaskState::Cancelled);
        CHECK(snapshot.terminal->cancellationReason ==
              (replace ? AiTaskCancellationReason::Superseded : AiTaskCancellationReason::ContextCancelled));
        CHECK(fixture.movement->Status().id == expected);
        CHECK(fixture.movement->Status().state == (replace ? NavigationMovementState::Querying : NavigationMovementState::Cancelled));
    }

    TEST_CASE("AI movement cancels a queued path before dispatch when either scope retires", "[ai][navigation][movement]") {
        Fixture fixture;
        CancellationSource caller;
        auto request = fixture.Move();
        request.cancellation = caller.Token();
        auto bound =
            AiNavigationMovementTask::Start(fixture.capability, fixture.agent, fixture.task, *fixture.movement, request, fixture.At(0));
        REQUIRE(bound.HasValue());
        auto task = std::move(bound).Value();
        REQUIRE(task.Advance(fixture.At(0)).Value()->state == NavigationMovementState::Querying);
        SECTION("retiring the agent cancels its queued path") {
            REQUIRE(fixture.ai.DisableAtSafePoint(fixture.agent).HasValue());
            CHECK_FALSE(caller.Token().IsCancellationRequested());
        }
        SECTION("cancelling the caller leaves agent admission intact") {
            caller.RequestCancellation();
            REQUIRE(fixture.capability.ResolveAgentOwner(fixture.agent).HasValue());
        }
        CHECK(fixture.coordinator.Dispatch(0) == 0);
        const std::array callers{Caller()};
        CHECK(fixture.coordinator.Commit(Current(callers, 1)) == 1);
    }

    TEST_CASE("Behavior tree consumes the original Navigation failure only on its next evaluation", "[ai][navigation][movement]") {
        namespace BT = BehaviorTreeTestSupport;
        namespace Async = BehaviorTreeAsyncTestSupport;
        Fixture fixture(true);
        BT::Fixture tree({BT::Node(1, BehaviorTreeOperation::Task)});
        tree.agent = fixture.agent;
        tree.blackboard =
            BlackboardInstance::Create({tree.agent, tree.schema->Identity(), tree.schema->Version(), 1, 1}, tree.schema).Value();
        tree.probe->outcome[1] = AiTaskState::Running;
        Async::StartedInstance active(tree);
        const auto continuation = active.async->continuations[1];
        auto admitted = AiNavigationMovementTask::Start(fixture.capability, continuation, *fixture.movement, fixture.Move(), fixture.At(1));
        REQUIRE(admitted.HasValue());
        auto movementTask = std::move(admitted).Value();
        REQUIRE(movementTask.Advance(fixture.At(1)).HasValue());
        fixture.PublishPath(1);
        const auto outcome = movementTask.Advance(fixture.At(2));
        REQUIRE(outcome.HasError());
        CHECK_FALSE(tree.probe->terminals[1]);

        CHECK(tree.Evaluate(*active.instance, 2) == AiTaskState::Failed);
        REQUIRE(tree.probe->terminals[1]);
        REQUIRE(tree.probe->terminals[1]->failure);
        CHECK(tree.probe->terminals[1]->failure->cause.code.Value() == AIErrors::NavigationTaskUnreachable.code.Value());
        CHECK(tree.probe->resumes[1] == 0);
        const auto retired = movementTask.Advance(fixture.At(3));
        REQUIRE(retired.HasValue());
        CHECK_FALSE(retired.Value().has_value());
        CHECK(fixture.capability.InspectTask(fixture.agent, fixture.task).Value().state == AiTaskState::Running);
    }

    TEST_CASE("Navigation dispatch retains a replacement staged during host admission", "[ai][navigation][scheduler]") {
        const bool rejected = GENERATE(false, true);
        BehaviorTreeAsyncTestSupport::StartedTask running;
        const auto task = running.async->continuations[1];
        const auto agent = task.Operation().agent;
        const AiDecisionSliceContext first{.agent = agent, .tick = 1, .dispatchTick = 1};
        const AiDecisionSliceContext second{.agent = agent, .tick = 2, .dispatchTick = 2};
        std::shared_ptr<AiNavigationIntentDispatch> dispatch;
        unsigned admissions{};
        dispatch = AiNavigationIntentDispatch::Create(agent.slot.index + 1, [&](const AiTaskContinuation &admitted,
                                                                                NavigationMovementRequest request, std::uint64_t tick) {
            ++admissions;
            if (tick == 1 && admissions == 1) {
                CHECK(request.destination.x == 1);
                AiWorkBudget nestedBudget{1};
                const auto nested = dispatch->Commit(first, nestedBudget);
                CHECK(nested.HasValue());
                if (nested.HasValue())
                    CHECK_FALSE(nested.Value());
                CHECK(nestedBudget.Remaining() == 1);
                dispatch->Discard(agent);
                CHECK(admitted.Operation().task == task.Operation().task);
                REQUIRE(dispatch->Stage(task, 2, {.destination = {2, 0, 0}}).HasValue());
                if (rejected)
                    return Result<void>::Failure(MakeError(NavigationErrors::AdmissionRejected));
            } else if (tick == 2) {
                CHECK(request.destination.x == 2);
                CHECK(admitted.Operation().task == task.Operation().task);
            }
            return Result<void>::Success();
        }).Value();
        REQUIRE(dispatch->Stage(task, 1, {.destination = {1, 0, 0}}).HasValue());
        AiWorkBudget budget{2};
        REQUIRE(dispatch->Commit(first, budget).Value());
        REQUIRE(dispatch->Commit(second, budget).Value());
        CHECK(admissions == 2);
        CHECK(budget.Remaining() == 0);
        CHECK(running.fixture.Evaluate(*running.instance, 2) == AiTaskState::Running);
    }

    TEST_CASE("Cooked decisions stage navigation during evaluation and admit it within intent dispatch", "[ai][navigation][scheduler]") {
        namespace Cook = DecisionGraphTestSupport;
        enum class Admission {
            Accept,
            Reject,
            Throw,
            CancelThenThrow
        };
        const auto outcome = GENERATE(Admission::Accept, Admission::Reject, Admission::Throw, Admission::CancelThenThrow);
        const bool defer = GENERATE(false, true);
        const bool throws = outcome == Admission::Throw || outcome == Admission::CancelThenThrow;
        Fixture navigation;
        Cook::Fixture decision;
        decision.probe.succeedTick = 100;
        auto authored = Cook::TaskTree(11);
        authored.executionTask = TestSupport::MakeIdentity<TaskId>(9000);
        const auto plan = decision.Compile(std::span{&authored, 1}, 11);

        AiRuntimeCapability capability;
        std::optional<AiNavigationMovementTask> active;
        std::uint64_t currentTick{1};
        std::uint64_t admittedTick{};
        std::size_t admissions{};
        std::optional<AiTaskPublicationDisposition> cancellation;
        auto dispatch = AiNavigationIntentDispatch::Create(8, [&](const AiTaskContinuation &task, NavigationMovementRequest request,
                                                                  std::uint64_t tick) {
            ++admissions;
            admittedTick = tick;
            if (tick != currentTick)
                return Result<void>::Failure(MakeError(NavigationErrors::StaleSnapshot));
            if (outcome == Admission::CancelThenThrow) {
                AiTaskTerminalResult cancelled{.state = AiTaskState::Cancelled, .cancellationReason = AiTaskCancellationReason::Requested};
                const auto offered = task.PublishTerminal(cancelled);
                if (offered.HasValue())
                    cancellation = offered.Value();
            }
            if (throws)
                throw std::runtime_error("Navigation admission failure");
            auto admitted =
                AiNavigationMovementTask::Start(capability, task, *navigation.movement, std::move(request), navigation.At(tick));
            if (admitted.HasError())
                return Result<void>::Failure(admitted.ErrorValue());
            active.emplace(std::move(admitted).Value());
            return Result<void>::Success();
        }).Value();
        bool staged{};
        decision.probe.onStart = [&] {
            auto request = navigation.Move();
            if (outcome == Admission::Reject)
                request.speedMetersPerSecond = -1;
            staged = dispatch->Stage(decision.probe.continuation, 1, std::move(request)).HasValue();
        };

        JobSystem jobs{{.workerCount = 0}};
        AiSceneCookedDecisionExecution execution{jobs, {}, {}, {}, dispatch};
        if (defer) {
            execution.scheduler.mode = AiSchedulingMode::BestEffort;
            execution.scheduler.commandsPerTick = 1;
            execution.agent.commandsPerTick = 1;
            execution.timing = AiCookedDecisionTiming::BestEffortExternalFeedback;
        }
        auto ai = AiSceneRuntime::Create({}, execution).Value();
        auto source = TestSupport::MakeFixture(1, 10, navigation.binding.scene.Value(), 1);
        source.schema = decision.schema;
        source.plan = plan->Graphs().front().bindings;
        source.descriptor.blackboardSchema = source.schema;
        source.descriptor.decisionPlan = source.plan;
        source.descriptor.decisionAsset = plan->Root();
        source.descriptor.cookedPlan = plan;
        source.agent.controller->blackboardSchema = source.schema->Identity();
        source.agent.controller->decisionAsset = plan->Root();
        const auto published = TestSupport::Publish(ai, source);
        capability = ai.CapabilityAtSafePoint();
        auto &scheduler = *ai.TaskSchedulerAtSafePoint().Value();

        const auto competing = std::make_shared<SchedulerTestSupport::Probe>();
        const AgentHandle competingAgent{source.binding.incarnation, {4, 1}};
        if (defer || throws) {
            const AiAgentSchedulePolicy policy{.priority = AiTaskPriority::Urgent, .intervalTicks = defer ? 0U : 1U, .commandsPerTick = 1};
            REQUIRE(scheduler.Register(competingAgent, TestSupport::MakeIdentity<AgentId>(90), policy, competing, competing).HasValue());
        }

        REQUIRE(scheduler.EvaluateAtDecision(currentTick).HasValue());
        REQUIRE(staged);
        CHECK(navigation.movement->Status().state == NavigationMovementState::Idle);
        REQUIRE(scheduler.CommitAtIntentDispatch(currentTick).Value().failed == 0);
        if (defer) {
            CHECK(competing->committed == 1);
            CHECK(admittedTick == 0);
            CHECK(navigation.movement->Status().state == NavigationMovementState::Idle);
            ++currentTick;
            REQUIRE(scheduler.EvaluateAtDecision(currentTick).HasValue());
            REQUIRE(scheduler.CommitAtIntentDispatch(currentTick).Value().failed == 0);
        }
        CHECK(admittedTick == currentTick);
        if (outcome != Admission::Accept) {
            CHECK_FALSE(active.has_value());
            CHECK(navigation.movement->Status().state == NavigationMovementState::Idle);
            CHECK(decision.probe.cleanups == 0);
            if (throws) {
                CHECK(competing->committed == 1);
                competing->remaining = 1;
                REQUIRE(scheduler.Wake(competingAgent, {.explicitRequest = true}).HasValue());
            }
            REQUIRE(scheduler.EvaluateAtDecision(currentTick + 1).HasValue());
            CHECK(decision.probe.cleanups == 1);
            CHECK(decision.probe.resumes == 0);
            if (outcome == Admission::CancelThenThrow) {
                CHECK(cancellation == AiTaskPublicationDisposition::Accepted);
                CHECK(decision.probe.lastTerminal == AiTaskState::Cancelled);
                CHECK_FALSE(decision.probe.lastFailure);
            }
            if (outcome == Admission::Throw) {
                CHECK(decision.probe.lastTerminal == AiTaskState::Failed);
                REQUIRE(decision.probe.lastFailure);
                CHECK(decision.probe.lastFailure->code.Value() == NavigationErrors::ProviderFailed.code.Value());
            }
            if (throws) {
                REQUIRE(scheduler.CommitAtIntentDispatch(currentTick + 1).Value().failed == 0);
                CHECK(competing->committed == 2);
                CHECK(admissions == 1);
            }
            return;
        }
        REQUIRE(active.has_value());
        CHECK(navigation.movement->Status().state == NavigationMovementState::Querying);
    }
}  // namespace Horo::AI
