#include "AITaskSchedulerTestSupport.h"
#include "AiSceneTestSupport.h"
#include "Horo/AI/PerceptionSpatialBroadphase.h"
#include "Horo/Foundation/JobSystem.h"

#include <thread>

namespace Horo::AI {
    namespace {
        using TestSupport::ExpectError;
        using TestSupport::MakeFixture;
        using TestSupport::MakeIdentity;
        using TestSupport::Publish;

        TEST_CASE("AI Scene creation validates the cooked scheduler profile before retaining it", "[unit][ai][scene][activation]") {
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 2}};
            AiSceneCookedDecisionExecution execution{.jobs = jobs,
                                                     .scheduler = {.mode = AiSchedulingMode::BestEffort,
                                                                   .simulationProfile = AiDecisionSimulationProfile{10, 20, 30, 2, 1}},
                                                     .timing = AiCookedDecisionTiming::BestEffortRelevance};
            REQUIRE(AiSceneRuntime::Create({}, execution).HasValue());
            SECTION("overlapping distance bands") {
                execution.scheduler.simulationProfile->reducedDistanceMillimeters = 10;
            }
            SECTION("deterministic timing with a relevance profile") {
                execution.scheduler.mode = AiSchedulingMode::Deterministic;
                execution.timing = AiCookedDecisionTiming::Deterministic;
            }
            SECTION("empty command budget") {
                execution.scheduler.commandsPerTick = 0;
            }
            REQUIRE(execution.HasMatchingTiming());
            ExpectError(AiSceneRuntime::Create({}, execution), AIErrors::SchedulerPolicyInvalid);
        }

        TEST_CASE("AI Scene owner keeps live task and restore authority off worker threads", "[unit][ai][scene][activation]") {
            TestSupport::RestoreHarness harness;
            auto &runtime = harness.runtime;
            const auto view = harness.scene->View();
            const auto binding = runtime.ActiveBinding().Value();
            const auto canonical = harness.Capture();
            const auto &fixture = harness.fixtures.front();
            const auto task = MakeIdentity<TaskId>(41);
            auto restore = runtime.PrepareRestoreAtSafePoint(view, binding, canonical);
            REQUIRE(restore.HasValue());
            const auto replacement = MakeFixture(1, 11, 8, 0, 2);
            auto activation = runtime.PrepareScene(replacement.binding, std::array{replacement.agent}, std::array{replacement.descriptor});
            REQUIRE(activation.HasValue());
            const auto capability = runtime.CapabilityAtSafePoint();
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 2}};

            const auto unavailable = [](const auto &result) {
                return result.HasError() && result.ErrorValue().code.Value() == AIErrors::RuntimeUnavailable.code.Value();
            };
            std::array<bool, 15> refused{};
            std::jthread worker{[&] {
                refused = {unavailable(runtime.CapabilityAtSafePoint().ValidateAtSafePoint()),
                           unavailable(capability.ValidateAtSafePoint()),
                           unavailable(runtime.StartTaskAtSafePoint(harness.handle, task)),
                           unavailable(runtime.DisableAtSafePoint(harness.handle)),
                           unavailable(runtime.RetireOwnerAtSafePoint(fixture.owner)),
                           unavailable(runtime.ConfigureTaskSchedulerAtSafePoint(jobs, {})),
                           unavailable(runtime.Snapshot()),
                           unavailable(runtime.Find(harness.handle)),
                           unavailable(runtime.ActiveBinding()),
                           unavailable(runtime.CaptureCanonicalState(view)),
                           unavailable(runtime.PrepareRestoreAtSafePoint(view, binding, canonical)),
                           unavailable(runtime.CommitRestoreAtSafePoint(std::move(restore).Value())),
                           unavailable(activation.Value()->ValidatePublication()),
                           unavailable(runtime.PrepareScene(fixture.binding, std::array{fixture.agent}, std::array{fixture.descriptor})),
                           runtime.MakeStructuralParticipant(std::array{fixture.descriptor}) == nullptr};
                activation.Value()->Publish();
                activation.Value()->Shutdown();
                runtime.BeginShutdown();
            }};
            worker.join();

            for (std::size_t index = 0; index < refused.size(); ++index) {
                CAPTURE(index);
                CHECK(refused[index]);
            }
            REQUIRE(runtime.Find(harness.handle).HasValue());
            CHECK(harness.Capture() == canonical);
            CHECK_FALSE(runtime.IsShutdown());
            REQUIRE(activation.Value()->ValidatePublication().HasValue());
            REQUIRE(capability.ValidateAtSafePoint().HasValue());
            REQUIRE(runtime.ConfigureTaskSchedulerAtSafePoint(jobs, {}).HasValue());
            const auto started = runtime.StartTaskAtSafePoint(harness.handle, task);
            REQUIRE(started.HasValue());
            CHECK(started.Value().slot.index == 0);
            runtime.BeginShutdown();
        }

        TEST_CASE("AI activation rejects a failed controller admission without publishing an agent or task",
                  "[unit][ai][scene][activation]") {
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto missing = MakeFixture(1, 11, 7, 0);
            const auto failed = runtime.PrepareScene(missing.binding, std::array{missing.agent}, std::array<AiControllerDescriptor, 0>{});
            ExpectError(failed, AIErrors::ControllerDescriptorMissing);
            ExpectError(runtime.Snapshot(), AIErrors::RuntimeUnavailable);
            ExpectError(runtime.ActiveBinding(), AIErrors::RuntimeUnavailable);
        }

        TEST_CASE("AI activation rejects duplicate controller descriptors before publication", "[unit][ai][scene][activation][identity]") {
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto fixture = MakeFixture(1, 11, 7, 0);
            const std::array descriptors{fixture.descriptor, fixture.descriptor};

            const auto rejected = runtime.PrepareScene(fixture.binding, std::array{fixture.agent}, descriptors);

            ExpectError(rejected, AIErrors::DescriptorConflict);
            ExpectError(runtime.Snapshot(), AIErrors::RuntimeUnavailable);
            ExpectError(runtime.ActiveBinding(), AIErrors::RuntimeUnavailable);
        }

        TEST_CASE("AI activation is transactional and leaves the prior publication running on replacement failure",
                  "[unit][ai][scene][activation]") {
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto first = MakeFixture(21, 31, 17, 0);
            auto published = Publish(runtime, first);
            REQUIRE(published != nullptr);
            const auto snapshot = runtime.Snapshot();
            REQUIRE(snapshot.HasValue());
            REQUIRE(snapshot.Value().Agents().size() == 1);
            const AgentHandle handle = snapshot.Value().Agents().front().handle;
            REQUIRE(runtime.StartTaskAtSafePoint(handle, MakeIdentity<TaskId>(41)).HasValue());

            auto failed = MakeFixture(22, 32, 17, 1);
            const auto rejected = runtime.PrepareScene(failed.binding, std::array{failed.agent}, std::array{first.descriptor});
            ExpectError(rejected, AIErrors::ControllerDescriptorMissing);

            const auto retained = runtime.Find(handle);
            REQUIRE(retained.HasValue());
            CHECK(retained.Value().state == AiAgentActivationState::Active);
            CHECK(retained.Value().hasBlackboard);
            CHECK(retained.Value().hasRunningTask);
        }

        TEST_CASE("AI older staged activations cannot replace a published generation", "[unit][ai][scene][activation]") {
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            const auto older = MakeFixture(51, 61, 27, 0);
            const auto newer = MakeFixture(52, 62, 28, 0);
            auto staged = runtime.PrepareScene(older.binding, std::array{older.agent}, std::array{older.descriptor});
            REQUIRE(staged.HasValue());
            REQUIRE(staged.Value()->ValidatePublication().HasValue());
            auto current = Publish(runtime, newer);
            REQUIRE(current);

            bool retired = false;
            SECTION("the newer publication still owns the runtime") {}
            SECTION("the newer publication has already retired") {
                current->Shutdown();
                retired = true;
            }
            CHECK(staged.Value()->ValidatePublication().HasError());
            staged.Value()->Publish();
            if (retired) {
                ExpectError(runtime.Snapshot(), AIErrors::RuntimeUnavailable);
            } else {
                const auto snapshot = runtime.Snapshot();
                REQUIRE(snapshot.HasValue());
                CHECK(snapshot.Value().Binding() == newer.binding);
            }
        }

        TEST_CASE("AI publication cannot recycle a retired agent and task incarnation", "[unit][ai][scene][activation][identity]") {
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            const auto first = MakeFixture(51, 61, 27, 0);
            auto original = Publish(runtime, first);
            const auto staleAgent = runtime.Snapshot().Value().Agents().front().handle;
            const auto staleTask = runtime.StartTaskAtSafePoint(staleAgent, MakeIdentity<TaskId>(41));
            REQUIRE(staleTask.HasValue());
            original->Shutdown();

            const auto next = MakeFixture(51, 61, 28, 0);
            auto fresh = Publish(runtime, next);
            auto attempted = next;
            SECTION("previous incarnation") {
                attempted = first;
            }
            SECTION("same incarnation with a later publication token") {}
            auto reused = runtime.PrepareScene(attempted.binding, std::array{attempted.agent}, std::array{attempted.descriptor});
            REQUIRE(reused.HasValue());
            ExpectError(reused.Value()->ValidatePublication(), AIErrors::SceneActivationInvalid);
            reused.Value()->Publish();

            CHECK(runtime.ActiveBinding().Value() == next.binding);
            ExpectError(runtime.Find(staleAgent), AIErrors::HandleInvalid);
            const auto currentAgent = runtime.Snapshot().Value().Agents().front().handle;
            const auto currentTask = runtime.StartTaskAtSafePoint(currentAgent, MakeIdentity<TaskId>(41));
            REQUIRE(currentTask.HasValue());
            CHECK(currentTask.Value() != staleTask.Value());
        }

        TEST_CASE("AI preview preserves only missing controller descriptors and still rejects incompatible bindings",
                  "[unit][ai][scene][activation]") {
            auto runtime = std::move(AiSceneRuntime::Create({.missingController = AiMissingControllerPolicy::PreserveInactive})).Value();
            auto fixture = MakeFixture(21, 31, 17, 0);
            SECTION("Missing descriptor publishes an inert record") {
                auto prepared = runtime.PrepareScene(fixture.binding, std::array{fixture.agent}, {});
                REQUIRE(prepared.HasValue());
                auto candidate = std::move(prepared).Value();
                REQUIRE(candidate->ValidatePublication().HasValue());
                candidate->Publish();
                const auto snapshot = runtime.Snapshot();
                REQUIRE(snapshot.HasValue());
                REQUIRE(snapshot.Value().Agents().size() == 1);
                const auto &agent = snapshot.Value().Agents().front();
                CHECK(agent.state == AiAgentActivationState::Degraded);
                CHECK(agent.agent == fixture.agent.agent);
                CHECK(agent.controller == fixture.agent.controller);
                CHECK_FALSE(agent.hasBlackboard);
                ExpectError(runtime.StartTaskAtSafePoint(agent.handle, MakeIdentity<TaskId>(41)), AIErrors::HandleInvalid);
            }
            SECTION("Existing descriptor with an incompatible authored plan is an error") {
                fixture.agent.controller->decisionAsset = MakeIdentity<DecisionGraphAssetId>(999);
                const auto prepared = runtime.PrepareScene(fixture.binding, std::array{fixture.agent}, std::array{fixture.descriptor});
                ExpectError(prepared, AIErrors::ControllerDescriptorIncompatible);
                ExpectError(runtime.Snapshot(), AIErrors::RuntimeUnavailable);
            }
        }

        TEST_CASE("Disabling an AI agent cancels owned task state before revoking capabilities", "[unit][ai][scene][activation]") {
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto fixture = MakeFixture(51, 61, 27, 0);
            auto published = Publish(runtime, fixture);
            REQUIRE(published != nullptr);
            const auto snapshot = runtime.Snapshot();
            REQUIRE(snapshot.HasValue());
            REQUIRE(snapshot.Value().Agents().size() == 1);
            const AgentHandle handle = snapshot.Value().Agents().front().handle;
            REQUIRE(runtime.StartTaskAtSafePoint(handle, MakeIdentity<TaskId>(71)).HasValue());

            REQUIRE(runtime.DisableAtSafePoint(handle).HasValue());
            const auto disabled = runtime.Find(handle);
            REQUIRE(disabled.HasValue());
            CHECK(disabled.Value().state == AiAgentActivationState::Disabled);
            CHECK_FALSE(disabled.Value().hasBlackboard);
            CHECK_FALSE(disabled.Value().hasRunningTask);
            CHECK(disabled.Value().stagedCapabilities.bits == 0);
            ExpectError(runtime.StartTaskAtSafePoint(handle, MakeIdentity<TaskId>(72)), AIErrors::HandleInvalid);
        }

        TEST_CASE("Non-scene AI startup policies retain a disabled generation-fenced agent slot", "[unit][ai][scene][activation]") {
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto fixture = MakeFixture(75, 85, 30, 0);
            fixture.agent.agent.startupPolicy = AiStartupPolicy::Manual;
            fixture.agent.controller->startupPolicy = AiStartupPolicy::Manual;

            auto prepared = runtime.PrepareScene(fixture.binding, std::array{fixture.agent}, std::array{fixture.descriptor});
            REQUIRE(prepared.HasValue());
            auto candidate = std::move(prepared).Value();
            REQUIRE(candidate->ValidatePublication().HasValue());
            candidate->Publish();

            const auto snapshot = runtime.Snapshot();
            REQUIRE(snapshot.HasValue());
            REQUIRE(snapshot.Value().Agents().size() == 1);
            const auto &record = snapshot.Value().Agents().front();
            CHECK(record.handle.IsValid());
            CHECK(record.state == AiAgentActivationState::Disabled);
            CHECK_FALSE(record.hasBlackboard);
            CHECK_FALSE(record.hasRunningTask);
            CHECK(record.stagedCapabilities.bits == 0);

            const auto found = snapshot.Value().Find(record.handle);
            REQUIRE(found.HasValue());
            CHECK(found.Value().handle == record.handle);
            AgentHandle stale = record.handle;
            ++stale.slot.generation;
            ExpectError(snapshot.Value().Find(stale), AIErrors::HandleInvalid);
        }

        TEST_CASE("Entity destruction and scene replacement fence AI handles and release old work", "[unit][ai][scene][activation]") {
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            auto first = MakeFixture(81, 91, 37, 0);
            auto firstPublished = Publish(runtime, first);
            REQUIRE(firstPublished != nullptr);
            const auto firstSnapshot = runtime.Snapshot();
            REQUIRE(firstSnapshot.HasValue());
            const AgentHandle stale = firstSnapshot.Value().Agents().front().handle;
            REQUIRE(runtime.StartTaskAtSafePoint(stale, MakeIdentity<TaskId>(101)).HasValue());

            REQUIRE(runtime.RetireOwnerAtSafePoint(first.owner).Value() == 1);
            const auto retiredSnapshot = runtime.Snapshot();
            REQUIRE(retiredSnapshot.HasValue());
            CHECK(retiredSnapshot.Value().Agents().empty());
            ExpectError(retiredSnapshot.Value().Find(stale), AIErrors::HandleInvalid);
            ExpectError(runtime.Find(stale), AIErrors::HandleInvalid);

            auto replacement = MakeFixture(82, 92, 38, 0);
            auto replacementPublished = Publish(runtime, replacement);
            REQUIRE(replacementPublished != nullptr);
            const auto replacementSnapshot = runtime.Snapshot();
            REQUIRE(replacementSnapshot.HasValue());
            REQUIRE(replacementSnapshot.Value().Agents().size() == 1);
            CHECK(replacementSnapshot.Value().Binding() == replacement.binding);
            CHECK(replacementSnapshot.Value().Agents().front().handle.incarnation != stale.incarnation);
            ExpectError(runtime.Find(stale), AIErrors::HandleInvalid);
        }

        TEST_CASE("Agent teardown withdraws task authority before cancellation can replace the Scene",
                  "[unit][ai][scene][activation][lifetime]") {
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            const auto first = MakeFixture(81, 91, 37, 0);
            auto firstPublished = Publish(runtime, first);
            REQUIRE(firstPublished);
            const auto old = runtime.CapabilityAtSafePoint();
            const auto agent = old.ResolveAgent(first.agent.agent.agent).Value();
            const auto lifetime = old.CaptureAgentLifetime(agent).Value();
            const auto task = runtime.StartTaskAtSafePoint(agent, MakeIdentity<TaskId>(101)).Value();
            REQUIRE(runtime.ConfigureTaskSchedulerAtSafePoint(jobs).HasValue());
            const auto executor = std::make_shared<SchedulerTestSupport::Probe>();
            REQUIRE(runtime.RegisterDecisionAtSafePoint(agent, {}, std::make_shared<int>(1), executor).HasValue());

            const auto replacement = MakeFixture(81, 91, 38, 0);
            auto next = runtime.PrepareScene(replacement.binding, std::array{replacement.agent}, std::array{replacement.descriptor});
            REQUIRE(next.HasValue());
            REQUIRE(next.Value()->ValidatePublication().HasValue());
            bool cancelled{}, refused{};
            executor->onCancel = [&] {
                cancelled = lifetime.IsCancellationRequested();
                refused = old.CompleteTask(agent, task).HasError();
                next.Value()->Publish();
            };
            SECTION("the owner unloads") {
                REQUIRE(runtime.RetireOwnerAtSafePoint(first.owner).Value() == 1);
            }
            SECTION("the owner is disabled") {
                REQUIRE(runtime.DisableAtSafePoint(agent).HasValue());
            }
            CHECK(cancelled);
            CHECK(refused);
            CHECK(executor->cancelled == 1);
            const auto current = runtime.CapabilityAtSafePoint();
            const auto live = current.ResolveAgent(first.agent.agent.agent);
            REQUIRE(live.HasValue());
            CHECK(live.Value().incarnation == replacement.binding.incarnation);
            CHECK_FALSE(current.CaptureAgentLifetime(live.Value()).Value().IsCancellationRequested());
            CHECK(current.CompleteTask(live.Value(), task).HasError());
        }

        TEST_CASE("AI shutdown drains every decision when cancellation retires the Scene publication",
                  "[unit][ai][scene][activation][lifetime]") {
            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            TestSupport::RestoreHarness scene;
            auto &runtime = scene.runtime;
            const auto capability = runtime.CapabilityAtSafePoint();
            const auto second = capability.ResolveAgent(scene.fixtures[1].agent.agent.agent).Value();
            const auto lifetime = capability.CaptureAgentLifetime(second).Value();
            REQUIRE(runtime.ConfigureTaskSchedulerAtSafePoint(jobs).HasValue());
            const auto firstExecutor = std::make_shared<SchedulerTestSupport::Probe>();
            const auto secondExecutor = std::make_shared<SchedulerTestSupport::Probe>();
            const auto image = std::make_shared<int>(1);
            REQUIRE(runtime.RegisterDecisionAtSafePoint(scene.handle, {}, image, firstExecutor).HasValue());
            REQUIRE(runtime.RegisterDecisionAtSafePoint(second, {}, image, secondExecutor).HasValue());
            REQUIRE(runtime.TaskSchedulerAtSafePoint().Value()->EvaluateAtDecision(1).HasValue());
            REQUIRE(firstExecutor->intents == 1);
            REQUIRE(secondExecutor->intents == 1);
            const auto retire = [&] {
                scene.publication->Shutdown();
            };
            firstExecutor->onCancel = retire;
            secondExecutor->onCancel = retire;

            runtime.BeginShutdown();
            runtime.BeginShutdown();

            CHECK(firstExecutor->cancelled == 1);
            CHECK(secondExecutor->cancelled == 1);
            CHECK(firstExecutor->intents == 0);
            CHECK(secondExecutor->intents == 0);
            CHECK(lifetime.IsCancellationRequested());
            ExpectError(capability.ValidateAtSafePoint(), AIErrors::RuntimeUnavailable);
            ExpectError(runtime.TaskSchedulerAtSafePoint(), AIErrors::RuntimeUnavailable);
        }

        TEST_CASE("Root Scene replacement cancels AI work and reconstructs the same authored agent",
                  "[unit][ai][scene][activation][lifetime]") {
            auto fixture = MakeFixture(111, 121, 47, 0);
            Runtime::SceneDefinitionBuilder builder{{47}, {1}};
            builder.Add({.object = {900}, .components = {.aiAgent = fixture.agent.agent, .aiController = fixture.agent.controller}});
            const auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());

            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            Runtime::RuntimeSceneService scenes{{47}};
            const auto descriptors = std::array{fixture.descriptor};
            REQUIRE(scenes.AddActivationParticipant(std::make_unique<AiSceneActivationParticipant>(runtime, descriptors)).HasValue());
            const CancellationToken cancellation;
            REQUIRE(scenes.Startup(cancellation).HasValue());
            const auto publish = [&](const std::uint64_t frame) {
                REQUIRE(scenes.QueuePreparation(definition.Value()).HasValue());
                const Runtime::FrameContext context{.frameNumber = frame, .cancellation = cancellation};
                REQUIRE(scenes.OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges, context).HasValue());
                REQUIRE_FALSE(scenes.TakeOperationError());
                REQUIRE(scenes.ActiveScene());
            };

            publish(1);
            const auto oldScene = *scenes.ActiveScene();
            const auto authoredAgent = fixture.agent.agent.agent;
            const auto old = runtime.CapabilityAtSafePoint();
            const auto agent = old.ResolveAgent(authoredAgent);
            REQUIRE(agent.HasValue());
            const auto lifetime = old.CaptureAgentLifetime(agent.Value());
            REQUIRE(lifetime.HasValue());
            const auto task = runtime.StartTaskAtSafePoint(agent.Value(), MakeIdentity<TaskId>(41));
            REQUIRE(task.HasValue());
            REQUIRE(runtime.ConfigureTaskSchedulerAtSafePoint(jobs).HasValue());
            const auto executor = std::make_shared<SchedulerTestSupport::Probe>();
            REQUIRE(runtime.RegisterDecisionAtSafePoint(agent.Value(), {}, std::make_shared<int>(1), executor).HasValue());
            const auto scheduler = runtime.TaskSchedulerAtSafePoint();
            REQUIRE(scheduler.HasValue());
            REQUIRE(scheduler.Value()->EvaluateAtDecision(1).HasValue());
            REQUIRE(executor->intents == 1);

            publish(2);
            CHECK_FALSE(oldScene.SameIncarnation(*scenes.ActiveScene()));
            CHECK(lifetime.Value().IsCancellationRequested());
            CHECK(executor->cancelled == 1);
            CHECK(executor->committed == 0);
            CHECK(old.ResolveAgent(authoredAgent).HasError());
            const auto current = runtime.CapabilityAtSafePoint();
            const auto replacement = current.ResolveAgent(authoredAgent);
            REQUIRE(replacement.HasValue());
            CHECK(replacement.Value().incarnation != agent.Value().incarnation);
            CHECK_FALSE(runtime.Find(replacement.Value()).Value().hasRunningTask);
            CHECK(current.CompleteTask(replacement.Value(), task.Value()).HasError());
            scenes.Shutdown();
            CHECK(executor->cancelled == 1);
        }

        TEST_CASE("AI activation participant projects RuntimeScene entities into the generation-bound lifecycle",
                  "[unit][ai][scene][activation]") {
            auto fixture = MakeFixture(111, 121, 47, 0);
            Runtime::SceneDefinitionBuilder builder{Runtime::SceneDefinitionId{47}, Runtime::SceneDefinitionRevision{1}};
            builder.Add(
                Runtime::RuntimeEntityDefinition{.object = Runtime::SceneObjectId{900},
                                                 .parent = std::nullopt,
                                                 .localTransform = {},
                                                 .primitiveMesh = std::nullopt,
                                                 .components = {.aiAgent = fixture.agent.agent, .aiController = fixture.agent.controller}});
            auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());
            auto scene = Runtime::RuntimeScene::Create(definition.Value(), Runtime::SceneRuntimeId{47});
            REQUIRE(scene.HasValue());

            JobSystem jobs{{.workerCount = 1, .maxQueuedJobs = 4}};
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            const auto descriptors = std::array{fixture.descriptor};
            AiSceneActivationParticipant participant{runtime, descriptors};
            auto prepared = participant.Prepare(definition.Value(), scene.Value()->View());
            REQUIRE(prepared.HasValue());
            auto candidate = std::move(prepared).Value();
            REQUIRE(candidate->ValidatePublication().HasValue());
            candidate->Publish();

            const auto snapshot = runtime.Snapshot();
            REQUIRE(snapshot.HasValue());
            REQUIRE(snapshot.Value().Agents().size() == 1);
            CHECK(snapshot.Value().Agents().front().owner.runtime == Runtime::SceneRuntimeId{47});
            CHECK(snapshot.Value().Agents().front().owner.entity.generation == 1);

            SECTION("Agent inspection owns only explicitly disclosed values and rejects stale generations") {
                const auto &record = snapshot.Value().Agents().front();
                const auto key = fixture.schema->Keys().front().key;
                const auto task = MakeIdentity<TaskId>(41);
                const auto started = runtime.StartTaskAtSafePoint(record.handle, task);
                REQUIRE(started.HasValue());
                const auto hidden = runtime.CaptureAgentInspectionAtSafePoint(scene.Value()->View(), record.handle, {});
                REQUIRE(hidden.HasValue());
                REQUIRE(hidden.Value().keys.size() == 1);
                CHECK(hidden.Value().keys.front().key == key);
                CHECK(hidden.Value().keys.front().status == AiInspectionValueStatus::Redacted);
                CHECK_FALSE(hidden.Value().keys.front().value);
                REQUIRE(hidden.Value().task);
                CHECK(hidden.Value().task->definition == task);
                CHECK(hidden.Value().task->occurrence == started.Value());
                CHECK(hidden.Value().task->state == AiTaskState::Running);

                const auto visible = runtime.CaptureAgentInspectionAtSafePoint(scene.Value()->View(), record.handle, std::array{key});
                REQUIRE(visible.HasValue());
                CHECK(visible.Value().blackboardRevision == hidden.Value().blackboardRevision);
                CHECK(visible.Value().keys.front().status == AiInspectionValueStatus::Present);
                CHECK(visible.Value().keys.front().value == fixture.schema->Keys().front().defaultValue);
                const auto foreign = Runtime::RuntimeScene::Create(definition.Value(), Runtime::SceneRuntimeId{48});
                REQUIRE(foreign.HasValue());
                ExpectError(runtime.CaptureAgentInspectionAtSafePoint(foreign.Value()->View(), record.handle, {}), AIErrors::HandleInvalid);
                const auto view = scene.Value()->View();
                const auto colliding = Runtime::RuntimeScene::Create(definition.Value(), view.RuntimeId());
                REQUIRE(colliding.HasValue());
                const auto collidingView = colliding.Value()->View();
                REQUIRE(collidingView.Get(record.owner).HasValue());
                REQUIRE_FALSE(collidingView.SameIncarnation(view));
                ExpectError(runtime.CaptureAgentInspectionAtSafePoint(collidingView, record.handle, std::array{key}),
                            AIErrors::HandleInvalid);
                REQUIRE(runtime.RetireOwnerAtSafePoint(record.owner).Value() == 1);
                ExpectError(runtime.CaptureAgentInspectionAtSafePoint(scene.Value()->View(), record.handle, {}), AIErrors::HandleInvalid);
                CHECK(visible.Value().keys.front().value == fixture.schema->Keys().front().defaultValue);
            }

            SECTION("A failed Decision callback is attributable only to its exact live entity generation") {
                const auto &agent = snapshot.Value().Agents().front();
                REQUIRE(runtime.ConfigureTaskSchedulerAtSafePoint(jobs).HasValue());
                auto decision = std::make_shared<SchedulerTestSupport::Probe>();
                decision->fail = true;
                REQUIRE(runtime.RegisterDecisionAtSafePoint(agent.handle, {}, std::make_shared<int>(1), decision).HasValue());
                const auto scheduler = runtime.TaskSchedulerAtSafePoint();
                REQUIRE(scheduler.HasValue());
                CHECK_FALSE(runtime.ReadDecisionFailureAtSafePoint(scene.Value()->View()).Value());
                REQUIRE(scheduler.Value()->EvaluateAtDecision(1).HasValue());
                CHECK_FALSE(runtime.ReadDecisionFailureAtSafePoint(scene.Value()->View()).Value());
                REQUIRE(scheduler.Value()->CommitAtIntentDispatch(1).HasValue());

                const auto failure = runtime.ReadDecisionFailureAtSafePoint(scene.Value()->View());
                REQUIRE(failure.HasValue());
                REQUIRE(failure.Value());
                CHECK(failure.Value()->tick == 1);
                CHECK(failure.Value()->origin.agent == agent.handle);
                CHECK(failure.Value()->origin.identity == agent.agent.agent);
                CHECK(failure.Value()->entity == agent.owner);
                CHECK(failure.Value()->error.code.Value() == AIErrors::CapabilityUnavailable.code.Value());
                const auto inspection = runtime.CaptureAgentInspectionAtSafePoint(scene.Value()->View(), agent.handle, {});
                REQUIRE(inspection.HasValue());
                REQUIRE(inspection.Value().decisionFailure);
                CHECK(inspection.Value().decisionTick == 1);
                CHECK(inspection.Value().decisionFailure->code.Value() == AIErrors::CapabilityUnavailable.code.Value());
                auto foreign = Runtime::RuntimeScene::Create(definition.Value(), Runtime::SceneRuntimeId{48});
                REQUIRE(foreign.HasValue());
                ExpectError(runtime.ReadDecisionFailureAtSafePoint(foreign.Value()->View()), AIErrors::TaskContextInvalid);

                REQUIRE(runtime.RetireOwnerAtSafePoint(agent.owner).Value() == 1);
                const auto retired = runtime.ReadDecisionFailureAtSafePoint(scene.Value()->View());
                REQUIRE(retired.HasValue());
                REQUIRE(retired.Value());
                CHECK_FALSE(retired.Value()->entity);
                CHECK(retired.Value()->error.code.Value() == failure.Value()->error.code.Value());
            }
        }

        TEST_CASE("AI scene activation stages and retires its exact Perception authorization",
                  "[unit][ai][scene][activation][perception]") {
            auto runtime = std::move(AiSceneRuntime::Create()).Value();
            PerceptionSpatialBroadphase spatial;
            bool capturePositions = true;
            bool retireDuringCapture = false;
            const AiScenePerceptionPositionSource positions = [&](const Runtime::RuntimeSceneView &) {
                if (!capturePositions)
                    return Result<std::vector<AiScenePerceptionPosition>>::Failure(MakeError(AIErrors::PerceptionDependencyMissing));
                if (retireDuringCapture)
                    runtime.BeginShutdown();
                return Result<std::vector<AiScenePerceptionPosition>>::Success({});
            };
            AiSceneActivationParticipant participant{runtime, {}, AiScenePerceptionActivationInput{spatial, {}, positions}};
            Runtime::SceneDefinitionBuilder builder{{71}, {1}};
            builder.Add({.object = {1}});
            auto definition = std::move(builder).Build();
            REQUIRE(definition.HasValue());
            const auto first = Runtime::RuntimeScene::Create(definition.Value(), {31});
            const auto second = Runtime::RuntimeScene::Create(definition.Value(), {32});
            REQUIRE(first.HasValue());
            REQUIRE(second.HasValue());

            auto initial = participant.Prepare(definition.Value(), first.Value()->View());
            REQUIRE(initial.HasValue());
            CHECK_FALSE(spatial.Current());
            REQUIRE(initial.Value()->ValidatePublication().HasValue());
            initial.Value()->Publish();
            auto previous = spatial.Current();
            REQUIRE(previous);
            CHECK(previous->Scene() == Runtime::SceneRuntimeId{31});
            CHECK(previous->ReadAuthorization()->IsCurrent());

            SECTION("failed position capture retains the published predecessor") {
                capturePositions = false;
                ExpectError(participant.Prepare(definition.Value(), second.Value()->View()), AIErrors::PerceptionDependencyMissing);
                CHECK(spatial.Current() == previous);
                CHECK(previous->ReadAuthorization()->IsCurrent());
            }
            SECTION("retirement during position capture refuses detached Perception staging") {
                retireDuringCapture = true;
                ExpectError(participant.Prepare(definition.Value(), second.Value()->View()), AIErrors::RuntimeUnavailable);
                CHECK(runtime.IsShutdown());
                CHECK(spatial.Current() == previous);
            }
            SECTION("abandoning a staged replacement has no publication effect") {
                auto abandoned = participant.Prepare(definition.Value(), second.Value()->View());
                REQUIRE(abandoned.HasValue());
                CHECK(spatial.Current() == previous);
                abandoned.Value()->Shutdown();
                CHECK(spatial.Current() == previous);
                CHECK(previous->ReadAuthorization()->IsCurrent());
            }
            SECTION("changed candidate Scene invalidates the detached spatial proof") {
                auto stale = participant.Prepare(definition.Value(), second.Value()->View());
                REQUIRE(stale.HasValue());
                Runtime::SceneCommandBuffer commands;
                REQUIRE(commands.Create({}).IsValid());
                REQUIRE(second.Value()->Commit(commands).HasValue());
                ExpectError(stale.Value()->ValidatePublication(), AIErrors::PerceptionSpatialStale);
                stale.Value()->Shutdown();
                CHECK(spatial.Current() == previous);
                CHECK(previous->ReadAuthorization()->IsCurrent());
            }
            SECTION("stale predecessor fences the detached replacement until it is staged again") {
                auto stale = participant.Prepare(definition.Value(), second.Value()->View());
                REQUIRE(stale.HasValue());
                const auto refreshed = spatial.Publish(first.Value()->View(), 2, {}, {});
                REQUIRE(refreshed.HasValue());
                ExpectError(stale.Value()->ValidatePublication(), AIErrors::PerceptionSpatialStale);
                stale.Value()->Shutdown();
                CHECK(spatial.Current() == refreshed.Value());
                CHECK(refreshed.Value()->ReadAuthorization()->IsCurrent());

                auto replacement = participant.Prepare(definition.Value(), second.Value()->View());
                REQUIRE(replacement.HasValue());
                REQUIRE(replacement.Value()->ValidatePublication().HasValue());
                replacement.Value()->Publish();
                auto current = spatial.Current();
                REQUIRE(current);
                CHECK(current->Scene() == Runtime::SceneRuntimeId{32});
                CHECK_FALSE(refreshed.Value()->ReadAuthorization()->IsCurrent());
                initial.Value()->Shutdown();
                CHECK(spatial.Current() == current);
                CHECK(current->ReadAuthorization()->IsCurrent());
                replacement.Value()->Shutdown();
                CHECK_FALSE(current->ReadAuthorization()->IsCurrent());
            }
            SECTION("retirement preserves a foreign spatial publication with the same Scene ID") {
                const auto firstView = first.Value()->View();
                const auto foreign = Runtime::RuntimeScene::Create(definition.Value(), firstView.RuntimeId());
                REQUIRE(foreign.HasValue());
                const auto foreignView = foreign.Value()->View();
                REQUIRE_FALSE(firstView.SameIncarnation(foreignView));
                const auto current = spatial.Publish(foreignView, 2, {}, {});
                REQUIRE(current.HasValue());
                const auto authorization = current.Value()->ReadAuthorization();
                REQUIRE(authorization->IsCurrent());
                initial.Value()->Shutdown();
                CHECK(spatial.CurrentFor(foreignView) == current.Value());
                CHECK(authorization->IsCurrent());
                CHECK(current.Value()->ReadPolicyAuthorization()->IsCurrent());
                CHECK_FALSE(previous->ReadAuthorization()->IsCurrent());
                return;
            }
            SECTION("retirement revokes a later publication of the same Scene incarnation") {
                const auto originalView = first.Value()->View();
                Runtime::SceneCommandBuffer commands;
                REQUIRE(commands.Create({}).IsValid());
                REQUIRE(first.Value()->Commit(commands).HasValue());
                const auto currentView = first.Value()->View();
                REQUIRE_FALSE(originalView.IsCurrent());
                REQUIRE(originalView.SameIncarnation(currentView));
                const auto current = spatial.Publish(currentView, 2, {}, {});
                REQUIRE(current.HasValue());
                CHECK(current.Value()->ReadAuthorization()->IsCurrent());
                initial.Value()->Shutdown();
                CHECK_FALSE(spatial.Current());
                CHECK_FALSE(current.Value()->ReadAuthorization()->IsCurrent());
                CHECK_FALSE(current.Value()->ReadPolicyAuthorization()->IsCurrent());
            }

            initial.Value()->Shutdown();
            CHECK_FALSE(spatial.Current());
            CHECK_FALSE(previous->ReadAuthorization()->IsCurrent());
        }

    }  // namespace
}  // namespace Horo::AI
