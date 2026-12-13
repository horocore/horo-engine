#include "DecisionGraphCompilerTestSupport.h"
#include "Horo/AI/AIReplayEvidence.h"

#include <algorithm>
#include <catch2/generators/catch_generators.hpp>
#include <limits>
#include <thread>

namespace Horo::AI {
    namespace {
        using namespace DecisionGraphTestSupport;

        /** @brief Uses descending transition identities to distinguish execution order from registry order. */
        DecisionGraphSource TransitionChain(const std::uint64_t graph) {
            auto source = TerminalMachine(graph);
            StateMachineAssetDescriptor machine{.initial = Node(1)};
            for (std::uint64_t index = 1; index <= StateMachineLimits::TransitionsPerStep + 1; ++index)
                machine.states.push_back({.id = Node(index), .source = Location()});
            machine.states.back().terminal = DecisionStateTerminal::Succeeded;
            for (std::uint64_t index = 0; index < StateMachineLimits::TransitionsPerStep; ++index)
                machine.transitions.push_back(
                    {.id = Node(200 - index), .source = Node(index + 1), .target = Node(index + 2), .location = Location()});
            machine.maximumTransitionsPerStep = StateMachineLimits::TransitionsPerStep;
            source.body = std::move(machine);
            return source;
        }

        /** @brief Replays the same deterministic inputs through an independently owned fixture. */
        void CheckTraceReplay(const std::span<const DecisionGraphSource> sources, const DecisionStepTrace &retained,
                              const std::vector<TaskHandle> &tracedTasks) {
            Fixture replay;
            auto twin = replay.Instance(replay.Compile(sources, 1));
            const auto replayInput = replay.blackboard->Snapshot();
            REQUIRE(replayInput.HasValue());
            DecisionStepTrace replayed;
            REQUIRE(twin->StepWithTrace({1, replay.binding, replayInput.Value(), {}}, replayed).HasValue());
            CHECK(retained.Header().MatchesObservation(replayed.Header().planDigest, replayed.Header().tick, replayInput.Value().Binding(),
                                                       replayInput.Value().CapturedRevision()));
            CHECK(std::ranges::equal(replayed.Records(), retained.Records()));
            CHECK(replay.probe.tasks == tracedTasks);
        }

        TEST_CASE("HSM traces retain the complete committed chain and replay its execution order", "[ai][decision-graph-runtime][trace]") {
            Fixture fixture;
            const std::array sources{TransitionChain(1)};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            DecisionStepTrace trace;
            REQUIRE(instance->StepWithTrace({1, fixture.binding, snapshot.Value(), {}}, trace).Value() == AiTaskState::Succeeded);
            REQUIRE(trace.Records().size() == StateMachineLimits::TransitionsPerStep + 1);
            for (std::uint32_t index = 0; index < StateMachineLimits::TransitionsPerStep; ++index) {
                const auto &record = trace.Records()[index];
                CHECK(record.kind == DecisionStepRecordKind::StateMachineTransition);
                CHECK(record.node == Node(200 - index));
                CHECK(record.transitionCount == index + 1);
                CHECK(record.occurrence.graph == Graph(1));
            }
            const auto &terminal = trace.Records().back();
            CHECK(terminal.kind == DecisionStepRecordKind::StateMachineStep);
            CHECK(terminal.node == Node(StateMachineLimits::TransitionsPerStep + 1));
            CHECK(terminal.state == AiTaskState::Succeeded);
            CHECK(trace.DroppedRecords() == 0);
            CheckTraceReplay(sources, trace, {});
        }

        TEST_CASE("Nondeterministic AI replay boundaries still require supported schemas", "[ai][decision-graph-runtime][replay]") {
            constexpr auto scene = static_cast<std::size_t>(AiReplayBoundary::SceneInput);
            constexpr auto decision = static_cast<std::size_t>(AiReplayBoundary::Decision);
            constexpr auto canonical = static_cast<std::size_t>(AiReplayBoundary::CanonicalAi);
            const auto digest = ComputeSha256(std::as_bytes(std::span{"replay fixture"}));
            AiReplayManifest manifest;
            manifest.boundaries[scene] = {AiReplayCoverage::Deterministic, 1, digest};
            manifest.boundaries[decision] = {AiReplayCoverage::Nondeterministic, DecisionTraceHeader::CurrentVersion, digest};
            manifest.boundaries[canonical] = {AiReplayCoverage::Nondeterministic, AiCanonicalReferenceRecordVersion, digest};
            std::array ticks{AiReplayTick{.tick = 1}};
            ticks.front().observations[scene] = AiReplayObservation{{1, 1}, digest};
            const auto supported = CompareAiReplayEvidence(manifest, ticks, manifest, ticks);
            REQUIRE(supported.HasValue());
            CHECK_FALSE(supported.Value());

            SECTION("an unsupported decision trace version is rejected even when both manifests agree") {
                ++manifest.boundaries[decision].schemaVersion;
            }
            SECTION("an unsupported canonical record version is rejected even when both manifests agree") {
                ++manifest.boundaries[canonical].schemaVersion;
            }
            TestSupport::ExpectError(CompareAiReplayEvidence(manifest, ticks, manifest, ticks), AIErrors::CanonicalSchemaUnsupported);
        }

        TEST_CASE("Decision replay locates the first changed operation in the original trace", "[ai][decision-graph-runtime][replay]") {
            Fixture fixture;
            auto source = TransitionChain(1);
            auto &machine = std::get<StateMachineAssetDescriptor>(source.body);
            const std::array events{MakeIdentity<StateMachineEventId>(1)};
            // External events apply only to the first transition of a step.
            auto alternative = machine.transitions.front();
            alternative.id = Node(500);
            alternative.event = events.front();
            alternative.priority = 1;
            machine.transitions.push_back(alternative);
            const auto plan = fixture.Compile(std::span{&source, 1}, 1);

            AiReplayManifest manifest;
            manifest.decisionSubject = MakeIdentity<AgentId>(1);
            manifest.boundaries[static_cast<std::size_t>(AiReplayBoundary::Decision)] = {AiReplayCoverage::Deterministic,
                                                                                         DecisionTraceHeader::CurrentVersion,
                                                                                         plan->Digest()};
            const auto capture = [&](DecisionStepTrace &trace, std::span<const StateMachineEventId> input, bool cancel = false) {
                auto instance = fixture.Instance(plan);
                const auto snapshot = fixture.blackboard->Snapshot();
                REQUIRE(snapshot.HasValue());
                if (cancel)
                    fixture.cancellation.RequestCancellation();
                REQUIRE(instance->StepWithTrace({1, fixture.binding, snapshot.Value(), input}, trace).HasValue());
                AiReplayTick tick{.tick = 1};
                tick.decision =
                    AiReplayDecisionObservation{manifest.decisionSubject, fixture.binding, snapshot.Value().CapturedRevision(), &trace};
                return tick;
            };
            DecisionStepTrace baseline, candidate;
            const std::array recorded{capture(baseline, {})};
            const auto compare = [&](const AiReplayTick &tick) {
                const auto difference = CompareAiReplayEvidence(manifest, recorded, manifest, std::span{&tick, 1});
                REQUIRE(difference.HasValue());
                REQUIRE(difference.Value());
                CHECK(difference.Value()->boundary == AiReplayBoundary::Decision);
                return difference.Value()->decisionRecordIndex;
            };
            SECTION("a different committed edge reaches the same terminal state") {
                const auto index = compare(capture(candidate, events));
                REQUIRE(index == 0);
                CHECK(baseline.Header().outcome == candidate.Header().outcome);
                CHECK(baseline.Records()[*index].node == Node(200));
                CHECK(candidate.Records()[*index].node == alternative.id);
            }
            SECTION("cancelled evaluation has no first record") {
                CHECK(compare(capture(candidate, {}, true)) == 0);
                CHECK(candidate.Records().empty());
            }
            SECTION("different owner generation with identical operations has no record mismatch") {
                ++fixture.binding.schemaGeneration;
                auto replacement = BlackboardInstance::Create(fixture.binding, fixture.schema);
                REQUIRE(replacement.HasValue());
                fixture.blackboard = std::move(replacement).Value();
                CHECK_FALSE(compare(capture(candidate, {})));
            }
        }

        TEST_CASE("Decision traces retain an initially terminal HSM leaf after its path closes", "[ai][decision-graph-runtime][trace]") {
            Fixture fixture;
            auto source = TerminalMachine(1, DecisionStateTerminal::Failed);
            auto &machine = std::get<StateMachineAssetDescriptor>(source.body);
            machine.initial = Node(2);
            machine.states.front().parent = machine.initial;
            machine.states.push_back({.id = machine.initial, .initialChild = Node(1), .source = Location()});
            const std::array sources{source};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            DecisionStepTrace trace;
            REQUIRE(instance->StepWithTrace({1, fixture.binding, snapshot.Value(), {}}, trace).Value() == AiTaskState::Failed);
            REQUIRE(trace.Records().size() == 1);
            const auto &record = trace.Records().front();
            CHECK(record.kind == DecisionStepRecordKind::StateMachineStep);
            CHECK(record.node == Node(1));
            CHECK(record.state == AiTaskState::Failed);
            CHECK(record.task == source.executionTask);
            CHECK(record.handle.IsValid());
            CHECK(record.transitionCount == 0);
            CheckTraceReplay(sources, trace, fixture.probe.tasks);
        }

        TEST_CASE("HSM chain trace overflow preserves all independent call outcomes", "[ai][decision-graph-runtime][trace]") {
            Fixture fixture;
            const std::array sources{ParallelCalls(1, 2, DecisionPlanKind::BehaviorTree),
                                     ParallelCalls(2, 3, DecisionPlanKind::BehaviorTree),
                                     ParallelCalls(3, 4, DecisionPlanKind::BehaviorTree),
                                     ParallelCalls(4, 5, DecisionPlanKind::StateMachine), TransitionChain(5)};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            DecisionStepTrace trace;
            REQUIRE(instance->StepWithTrace({1, fixture.binding, snapshot.Value(), {}}, trace).Value() == AiTaskState::Succeeded);
            CHECK(trace.Records().size() == DecisionStepTrace::MaximumRecords);
            CHECK(trace.DroppedRecords() > 0);
            Fixture untraced;
            auto twin = untraced.Instance(untraced.Compile(sources, 1));
            CHECK(untraced.Step(*twin, 1) == AiTaskState::Succeeded);
            CHECK(fixture.probe.factories == 0);
        }

        TEST_CASE("HSM traces retain committed evidence when a later entry provider fails", "[ai][decision-graph-runtime][trace]") {
            Fixture fixture;
            auto source = TransitionChain(1);
            auto &state = std::get<StateMachineAssetDescriptor>(source.body).states[2];
            state.entry = MakeIdentity<TaskId>(6001);
            state.entryProvider = StateMachineProviderAction{{.id = Node(500), .type = Type(501), .source = Location()}, {}};
            const std::array sources{source};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            DecisionStepTrace trace;
            REQUIRE(instance->StepWithTrace({1, fixture.binding, snapshot.Value(), {}}, trace).HasError());
            REQUIRE(trace.Records().size() == 1);
            CHECK(trace.Records()[0].kind == DecisionStepRecordKind::StateMachineTransition);
            CHECK(trace.Records()[0].node == Node(200));
            CHECK(trace.Header().outcome == AiTaskState::Failed);
            CHECK(fixture.probe.aborts == 1);
            CHECK(fixture.probe.cleanups == 1);
        }

        TEST_CASE("Decision diagnostics locate condition and service callback errors", "[ai][decision-graph-runtime]") {
            Fixture fixture;
            std::array registrations{Registration(fixture.probe), Registration(fixture.probe, 502), Registration(fixture.probe, 503)};
            registrations[1].contract.role = DecisionNodeRole::Condition;
            registrations[2].contract.role = DecisionNodeRole::Service;
            auto generation = DecisionNodeGeneration::Capture(registrations, fixture.admission);
            REQUIRE(generation.HasValue());
            fixture.providers = std::move(generation).Value();
            auto condition = TreeNode(2, DecisionControlKind::Condition);
            condition.kind = BehaviorTreeNodeKind::Decorator;
            condition.type = MakeIdentity<BehaviorTreeNodeTypeId>(502);
            condition.minimumChildren = condition.maximumChildren = 1;
            auto service = TreeNode(4, DecisionControlKind::Service);
            service.kind = BehaviorTreeNodeKind::Service;
            service.type = MakeIdentity<BehaviorTreeNodeTypeId>(503);
            service.control.intervalTicks = 2;
            auto attached = Edge(3, 2, 4);
            attached.kind = BehaviorTreeEdgeKind::ServiceAttachment;
            const std::array sources{Tree(1, {TreeNode(1, DecisionControlKind::Root), condition, TreeNode(3, DecisionControlKind::Task), service},
                                          {Edge(1, 1, 2), Edge(2, 2, 3), attached})};
            const auto plan = fixture.Compile(sources, 1);
            auto instance = fixture.Instance(plan);
            const auto snapshot = fixture.blackboard->Snapshot().Value();
            const auto error = MakeError(AIErrors::CapabilityUnavailable, "Behavior provider failed.");
            const bool failService = GENERATE(false, true);
            (failService ? fixture.probe.serviceFailure : fixture.probe.conditionFailure) = error;
            AiWorkBudget budget{plan->MaximumDecisionWorkUnits().value()};
            std::optional<DecisionProviderFailure> failure;
            const auto step = instance->StepBudgeted({1, fixture.binding, snapshot, {}}, budget, &failure);
            REQUIRE(step.HasError());
            CHECK(step.ErrorValue().code.Value() == error.code.Value());
            REQUIRE(failure);
            CHECK(failure->asset == Graph(1));
            CHECK(failure->node == Node(failService ? 4 : 2));
            CHECK(failure->error.message == error.message);
            CHECK(fixture.probe.starts == 0);
        }

        TEST_CASE("Nested HSM action failures identify the authored provider in budgeted decision diagnostics",
                  "[ai][decision-graph-runtime]") {
            Fixture fixture;
            auto machine = TransitionChain(2);
            auto &state = std::get<StateMachineAssetDescriptor>(machine.body).states[2];
            state.entry = MakeIdentity<TaskId>(6001);
            state.entryProvider = StateMachineProviderAction{{.id = Node(500), .type = Type(501), .source = Location()}, {}};
            const std::array sources{CallTree(1, 2, DecisionPlanKind::StateMachine), machine};
            const auto plan = fixture.Compile(sources, 1);
            auto instance = fixture.Instance(plan);
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            const auto error = MakeError(AIErrors::CapabilityUnavailable, "Entry provider failed.");
            fixture.probe.startOutcome = Result<AiTaskState>::Failure(error);
            AiWorkBudget budget{plan->MaximumDecisionWorkUnits().value()};
            std::optional<DecisionProviderFailure> failure;
            const auto step = instance->StepBudgeted({1, fixture.binding, snapshot.Value(), {}}, budget, &failure);
            REQUIRE(step.HasError());
            REQUIRE(failure.has_value());
            CHECK(failure->asset == Graph(2));
            CHECK(failure->node == Node(500));
            CHECK(failure->error.code.Value() == error.code.Value());
            CHECK(failure->error.message == error.message);
            CHECK(fixture.probe.starts == 1);
            CHECK(fixture.probe.cleanups == 1);
        }

        TEST_CASE("BT to HSM to BT executes real independent parallel call occurrences across committed ticks",
                  "[ai][decision-graph-runtime]") {
            Fixture fixture;
            const std::array sources{ParallelCalls(1, 2, DecisionPlanKind::StateMachine),
                                     CallingMachine(2, 3, DecisionPlanKind::BehaviorTree), TaskTree(3)};
            auto plan = fixture.Compile(sources, 1);
            auto instance = fixture.Instance(plan);
            CHECK(fixture.probe.factories == 2);
            CHECK(fixture.Step(*instance, 1) == AiTaskState::Running);
            CHECK(fixture.probe.starts == 2);
            REQUIRE(fixture.probe.tasks.size() == 2);
            CHECK(fixture.probe.tasks[0] != fixture.probe.tasks[1]);
            CHECK(fixture.Step(*instance, 2) == AiTaskState::Succeeded);
            CHECK(fixture.probe.resumes == 2);
            CHECK(fixture.probe.cleanups == 2);
            CHECK(fixture.probe.aborts == 0);
            CHECK(fixture.Step(*instance, 3) == AiTaskState::Succeeded);
            CHECK(fixture.probe.resumes == 2);
            CHECK(fixture.probe.cleanups == 2);
        }

        TEST_CASE("Decision breakpoints see a completed sibling only on its actual visit", "[ai][decision-graph-runtime][trace]") {
            Fixture fixture;
            const std::array registrations{Registration(fixture.probe), Registration(fixture.probe, 502, true)};
            auto generation = DecisionNodeGeneration::Capture(registrations, fixture.admission);
            REQUIRE(generation.HasValue());
            fixture.providers = std::move(generation).Value();
            auto composite = TreeNode(2, DecisionControlKind::Parallel);
            composite.control.kind = GENERATE(DecisionControlKind::Sequence, DecisionControlKind::Parallel);
            composite.pins.back().cardinality = BehaviorTreePinCardinality::Multiple;
            auto immediate = TreeNode(3, DecisionControlKind::Task);
            immediate.type = MakeIdentity<BehaviorTreeNodeTypeId>(502);
            const std::array sources{Tree(1, {TreeNode(1, DecisionControlKind::Root), composite, immediate,
                                              TreeNode(4, DecisionControlKind::Task)},
                                          {Edge(1, 1, 2), Edge(2, 2, 3), Edge(3, 2, 4, 1)})};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            const auto snapshot = fixture.blackboard->Snapshot().Value();
            DecisionStepTrace trace;
            REQUIRE(instance->StepWithTrace({1, fixture.binding, snapshot, {}}, trace).Value() == AiTaskState::Running);
            const auto first = std::ranges::find(trace.Records(), Node(3), &DecisionStepRecord::node);
            REQUIRE(first != trace.Records().end());
            CHECK(first->state == AiTaskState::Succeeded);

            REQUIRE(instance->StepWithTrace({2, fixture.binding, snapshot, {}}, trace).Value() == AiTaskState::Succeeded);
            CHECK(std::ranges::find(trace.Records(), Node(3), &DecisionStepRecord::node) == trace.Records().end());
            const auto resumed = std::ranges::find(trace.Records(), Node(4), &DecisionStepRecord::node);
            REQUIRE(resumed != trace.Records().end());
            CHECK(resumed->state == AiTaskState::Succeeded);
            CHECK(fixture.probe.starts == 2);
            CHECK(fixture.probe.resumes == 1);
        }

        TEST_CASE("Decision traces retain a superseded selector task only in its cancellation tick",
                  "[ai][decision-graph-runtime][trace]") {
            Fixture fixture;
            fixture.probe.succeedTick = 3;
            fixture.probe.condition = false;
            std::array registrations{Registration(fixture.probe), Registration(fixture.probe, 502)};
            registrations[1].contract.role = DecisionNodeRole::Condition;
            auto generation = DecisionNodeGeneration::Capture(registrations, fixture.admission);
            REQUIRE(generation.HasValue());
            fixture.providers = std::move(generation).Value();

            auto selector = TreeNode(2, DecisionControlKind::Selector);
            selector.kind = BehaviorTreeNodeKind::Composite;
            selector.minimumChildren = selector.maximumChildren = 2;
            selector.pins.back().cardinality = BehaviorTreePinCardinality::Multiple;
            auto condition = TreeNode(3, DecisionControlKind::Condition);
            condition.kind = BehaviorTreeNodeKind::Decorator;
            condition.type = MakeIdentity<BehaviorTreeNodeTypeId>(502);
            condition.minimumChildren = condition.maximumChildren = 1;
            condition.control.abortMode = BehaviorTreeAbortMode::LowerPriority;
            const std::array sources{Tree(1,
                                          {TreeNode(1, DecisionControlKind::Root), selector, condition,
                                           TreeNode(4, DecisionControlKind::Task), TreeNode(5, DecisionControlKind::Task)},
                                          {Edge(1, 1, 2), Edge(2, 2, 3), Edge(3, 3, 4), Edge(4, 2, 5, 1)})};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            const auto snapshot = fixture.blackboard->Snapshot().Value();
            DecisionStepTrace trace;
            REQUIRE(instance->StepWithTrace({1, fixture.binding, snapshot, {}}, trace).Value() == AiTaskState::Running);
            REQUIRE(fixture.probe.tasks.size() == 1);
            const auto original = fixture.probe.tasks.front();
            fixture.probe.condition = true;
            REQUIRE(instance->StepWithTrace({2, fixture.binding, snapshot, {}}, trace).Value() == AiTaskState::Running);
            REQUIRE(fixture.probe.abortedTasks == std::vector{original});
            const auto retired = std::ranges::find(trace.Records(), original, &DecisionStepRecord::handle);
            REQUIRE(retired != trace.Records().end());
            CHECK(retired->node == Node(5));
            CHECK(retired->state == AiTaskState::Cancelled);
            REQUIRE(instance->StepWithTrace({3, fixture.binding, snapshot, {}}, trace).Value() == AiTaskState::Succeeded);
            CHECK(std::ranges::find(trace.Records(), original, &DecisionStepRecord::handle) == trace.Records().end());
        }

        TEST_CASE("A yielded loop traces its completed task only in the owning decision tick", "[ai][decision-graph-runtime][trace]") {
            Fixture fixture;
            fixture.probe.succeedTick = 1;
            auto timer = TreeNode(2, DecisionControlKind::TimeLimit);
            timer.kind = BehaviorTreeNodeKind::Decorator;
            timer.minimumChildren = timer.maximumChildren = 1;
            timer.control.durationTicks = GENERATE(1U, 2U);
            auto loop = TreeNode(3, DecisionControlKind::Loop);
            loop.kind = BehaviorTreeNodeKind::Decorator;
            loop.minimumChildren = loop.maximumChildren = 1;
            loop.control.iterations = 2;
            const std::array sources{Tree(1, {TreeNode(1, DecisionControlKind::Root), timer, loop, TreeNode(4, DecisionControlKind::Task)},
                                          {Edge(1, 1, 2), Edge(2, 2, 3), Edge(3, 3, 4)})};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            DecisionStepTrace trace;
            REQUIRE(instance->StepWithTrace({1, fixture.binding, snapshot.Value(), {}}, trace).Value() == AiTaskState::Running);
            REQUIRE(fixture.probe.tasks.size() == 1);
            const auto task = std::ranges::find(trace.Records(), Node(4), &DecisionStepRecord::node);
            REQUIRE(task != trace.Records().end());
            CHECK(task->handle == fixture.probe.tasks.front());
            CHECK(task->state == AiTaskState::Succeeded);
            CHECK_FALSE(fixture.probe.continuation.IsCurrent());
            CHECK(instance->NextFixedWakeTick() == 2);

            const auto next = instance->StepWithTrace({2, fixture.binding, snapshot.Value(), {}}, trace);
            REQUIRE(next.HasValue());
            const auto second = std::ranges::find(trace.Records(), Node(4), &DecisionStepRecord::node);
            if (timer.control.durationTicks == 1) {
                CHECK(next.Value() == AiTaskState::Failed);
                CHECK(second == trace.Records().end());
                CHECK(fixture.probe.tasks.size() == 1);
            } else {
                CHECK(next.Value() == AiTaskState::Succeeded);
                REQUIRE(fixture.probe.tasks.size() == 2);
                REQUIRE(second != trace.Records().end());
                CHECK(second->handle == fixture.probe.tasks.back());
                CHECK(second->handle != fixture.probe.tasks.front());
            }
        }

        TEST_CASE("A repeated tree call advances its nested state machine generation once per iteration",
                  "[ai][decision-graph-runtime][trace]") {
            Fixture fixture;
            auto loop = TreeNode(2, DecisionControlKind::Loop);
            loop.kind = BehaviorTreeNodeKind::Decorator;
            loop.minimumChildren = 1;
            loop.maximumChildren = 1;
            loop.control.iterations = 2;
            auto call = TreeNode(3, DecisionControlKind::Subplan);
            call.call = DecisionSubplanCall{Graph(2), DecisionPlanKind::BehaviorTree, {1, 1}};
            const std::array sources{Tree(1, {TreeNode(1, DecisionControlKind::Root), loop, call}, {Edge(1, 1, 2), Edge(2, 2, 3)}),
                                     CallTree(2, 3, DecisionPlanKind::StateMachine), TerminalMachine(3)};
            auto binding = fixture.RuntimeBinding();
            binding.firstTaskGeneration = std::numeric_limits<std::uint32_t>::max() - 1;
            auto instance = DecisionGraphInstance::Create(fixture.Compile(sources, 1), fixture.providers, binding);
            REQUIRE(instance.HasValue());
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            DecisionStepTrace trace;
            for (std::uint32_t iteration = 0; iteration < 2; ++iteration) {
                const auto step = instance.Value()->StepWithTrace({iteration + 1, fixture.binding, snapshot.Value(), {}}, trace);
                REQUIRE(step.HasValue());
                CHECK(step.Value() == (iteration == 0 ? AiTaskState::Running : AiTaskState::Succeeded));
                const auto records = trace.Records();
                const auto machine = std::ranges::find_if(records, [](const auto &record) {
                    return record.kind == DecisionStepRecordKind::StateMachineStep;
                });
                REQUIRE(machine != records.end());
                CHECK(machine->occurrence.graph == Graph(3));
                CHECK(machine->handle.slot.generation == binding.firstTaskGeneration + iteration);
            }
        }

        TEST_CASE("Composed decision wakes include the active descendant and expire after retirement", "[ai][decision-graph-runtime]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            auto timer = TreeNode(2, DecisionControlKind::TimeLimit);
            timer.kind = BehaviorTreeNodeKind::Decorator;
            timer.minimumChildren = 1;
            timer.maximumChildren = 1;
            timer.control.durationTicks = 4;
            const auto timedTree = Tree(3, {TreeNode(1, DecisionControlKind::Root), timer, TreeNode(3, DecisionControlKind::Task)},
                                        {Edge(1, 1, 2), Edge(2, 2, 3)});
            const std::array sources{CallTree(1, 2, DecisionPlanKind::BehaviorTree), CallTree(2, 3, DecisionPlanKind::BehaviorTree),
                                     timedTree};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            CHECK_FALSE(instance->NextFixedWakeTick().has_value());
            CHECK_FALSE(instance->HasPendingTaskWake());
            REQUIRE(fixture.Step(*instance, 1) == AiTaskState::Running);
            CHECK(instance->NextFixedWakeTick() == std::optional<std::uint64_t>{5});
            CHECK_FALSE(instance->HasPendingTaskWake());

            const auto continuation = fixture.probe.continuation;
            AiTaskTerminalResult completed{.state = AiTaskState::Succeeded};
            REQUIRE(continuation.PublishTerminal(completed).Value() == AiTaskPublicationDisposition::Accepted);
            CHECK(instance->HasPendingTaskWake());
            REQUIRE(instance->Cancel(AiTaskCancellationReason::PlanReplaced).HasValue());
            CHECK_FALSE(continuation.IsCurrent());
            CHECK_FALSE(instance->HasPendingTaskWake());
            CHECK_FALSE(instance->NextFixedWakeTick().has_value());
            CHECK(fixture.probe.cleanups == 1);
        }

        TEST_CASE("Traced graph steps preserve independent task order and report actual HSM transitions",
                  "[ai][decision-graph-runtime][trace]") {
            Fixture fixture;
            const std::array sources{ParallelCalls(1, 2, DecisionPlanKind::StateMachine),
                                     CallingMachine(2, 3, DecisionPlanKind::BehaviorTree), TaskTree(3)};
            const auto plan = fixture.Compile(sources, 1);
            auto instance = fixture.Instance(plan);
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            DecisionStepTrace trace;
            const auto first = instance->StepWithTrace({1, fixture.binding, snapshot.Value(), {}}, trace);
            REQUIRE(first.HasValue());
            CHECK(first.Value() == AiTaskState::Running);
            CHECK(trace.Header().version == DecisionTraceHeader::CurrentVersion);
            CHECK(trace.Header().tick == 1);
            CHECK(trace.Header().root == plan->Root());
            CHECK(trace.Header().planDigest == plan->Digest());
            CHECK(trace.Header().blackboard == fixture.binding);
            CHECK(trace.Header().blackboardRevision == snapshot.Value().Revision().Value());
            CHECK(trace.Header().outcome == first.Value());
            CHECK(trace.DroppedRecords() == 0);
            std::vector<TaskHandle> tracedTasks;
            for (const auto &record : trace.Records()) {
                if (record.occurrence.graph != Graph(3) || !record.handle.IsValid())
                    continue;
                CHECK(record.node == Node(2));
                CHECK(record.state == AiTaskState::Running);
                tracedTasks.push_back(record.handle);
            }
            REQUIRE(tracedTasks.size() == 2);
            CHECK(tracedTasks == fixture.probe.tasks);
            CHECK(tracedTasks[0] != tracedTasks[1]);

            const auto retained = trace;
            const auto second = instance->StepWithTrace({2, fixture.binding, snapshot.Value(), {}}, trace);
            REQUIRE(second.HasValue());
            CHECK(second.Value() == AiTaskState::Succeeded);
            CHECK(std::ranges::count_if(trace.Records(), [](const DecisionStepRecord &record) {
                return record.kind == DecisionStepRecordKind::StateMachineStep && record.lastTransition == Node(3) &&
                       record.transitionCount == 1;
            }) == 2);
            CHECK(retained.Header().tick == 1);
            CHECK(instance->StepWithTrace({2, fixture.binding, snapshot.Value(), {}}, trace).HasError());
            CHECK(trace.Header().tick == 2);

            CheckTraceReplay(sources, retained, tracedTasks);
        }

        TEST_CASE("Decision trace truncation leaves graph work and task admission unchanged", "[ai][decision-graph-runtime][trace]") {
            Fixture fixture;
            std::vector<DecisionGraphSource> sources;
            for (std::uint64_t graph = 1; graph < 6; ++graph)
                sources.push_back(ParallelCalls(graph, graph + 1, DecisionPlanKind::BehaviorTree));
            sources.push_back(TaskTree(6));
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            DecisionStepTrace trace;
            REQUIRE(instance->StepWithTrace({1, fixture.binding, snapshot.Value(), {}}, trace).Value() == AiTaskState::Running);
            CHECK(trace.Records().size() == DecisionStepTrace::MaximumRecords);
            CHECK(trace.DroppedRecords() > 0);
            CHECK(fixture.probe.starts == 32);
            CHECK(fixture.Step(*instance, 2) == AiTaskState::Succeeded);
            CHECK(fixture.probe.resumes == 32);
            CHECK(fixture.probe.cleanups == 32);
        }

        TEST_CASE("A pure terminal HSM call needs no native provider and preserves its authored result", "[ai][decision-graph-runtime]") {
            Fixture fixture;
            const std::array sources{CallTree(1, 2, DecisionPlanKind::StateMachine), TerminalMachine(2)};
            auto plan = fixture.Compile(sources, 1);
            CHECK(plan->Graphs()[0].localStorage.taskSlots == 0);
            CHECK(plan->Storage().nativeDeclaredProviders == 0);
            auto instance = fixture.Instance(plan);
            CHECK(fixture.probe.factories == 0);
            CHECK(fixture.Step(*instance, 1) == AiTaskState::Succeeded);
            CHECK(fixture.Step(*instance, 2) == AiTaskState::Succeeded);
            CHECK(fixture.probe.starts == 0);
        }

        TEST_CASE("HSM to BT cancellation preserves exactly once child abort cleanup without new state actions",
                  "[ai][decision-graph-runtime]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            const std::array sources{CallingMachine(1, 2, DecisionPlanKind::BehaviorTree), TaskTree(2)};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            REQUIRE(fixture.Step(*instance, 1) == AiTaskState::Running);
            REQUIRE(instance->Cancel(AiTaskCancellationReason::Requested).HasValue());
            CHECK(fixture.probe.starts == 1);
            CHECK(fixture.probe.aborts == 1);
            CHECK(fixture.probe.cleanups == 1);
            REQUIRE(instance->Cancel(AiTaskCancellationReason::Requested).HasValue());
            instance.reset();
            CHECK(fixture.probe.aborts == 1);
            CHECK(fixture.probe.cleanups == 1);
        }

        TEST_CASE("Decision graph provider retirement fences all later callbacks while releasing actual live child tasks",
                  "[ai][decision-graph-runtime]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            const std::array sources{CallTree(1, 2, DecisionPlanKind::StateMachine), CallingMachine(2, 3, DecisionPlanKind::BehaviorTree),
                                     TaskTree(3)};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            REQUIRE(fixture.Step(*instance, 1) == AiTaskState::Running);
            fixture.admission->store(false, std::memory_order_release);
            CHECK(fixture.Step(*instance, 2) == AiTaskState::Cancelled);
            CHECK(fixture.probe.resumes == 0);
            CHECK(fixture.probe.aborts == 1);
            CHECK(fixture.probe.cleanups == 1);
        }

        TEST_CASE("Decision graph rejects reentrant off owner and stale blackboard observations before execution",
                  "[ai][decision-graph-runtime]") {
            Fixture fixture;
            const std::array sources{TaskTree(1)};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            bool reentrantRejected{};
            fixture.probe.onStart = [&] {
                reentrantRejected = instance->Step({2, fixture.binding, snapshot.Value(), {}}).HasError();
            };
            CHECK(fixture.Step(*instance, 1) == AiTaskState::Running);
            CHECK(reentrantRejected);
            bool offOwnerRejected{};
            std::thread observer([&] {
                offOwnerRejected = instance->Step({2, fixture.binding, snapshot.Value(), {}}).HasError();
            });
            observer.join();
            CHECK(offOwnerRejected);
            auto stale = fixture.binding;
            ++stale.instanceGeneration;
            CHECK(instance->Step({2, stale, snapshot.Value(), {}}).HasError());
            CHECK(fixture.probe.resumes == 0);
            CHECK(fixture.Step(*instance, 2) == AiTaskState::Succeeded);
        }

        TEST_CASE("Decision trace rejects invalid observation admission without rewriting retained evidence",
                  "[ai][decision-graph-runtime][trace]") {
            Fixture fixture;
            const std::array sources{TaskTree(1)};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            DecisionStepTrace trace;
            REQUIRE(instance->StepWithTrace({1, fixture.binding, snapshot.Value(), {}}, trace).HasValue());
            const auto retained = trace;
            auto current = fixture.binding;
            SECTION("cancelled operation still requires exact owner metadata") {
                fixture.cancellation.RequestCancellation();
                ++current.agent.slot.index;
            }
            SECTION("live operation rejects a revoked read lease before trace publication") {
                REQUIRE(fixture.blackboard->TeardownAtBlackboardSync().HasValue());
            }
            const auto rejected = instance->StepWithTrace({2, current, snapshot.Value(), {}}, trace);
            TestSupport::ExpectError(rejected, AIErrors::BlackboardInstanceStale);
            CHECK(trace.Header().blackboard == retained.Header().blackboard);
            CHECK(trace.Header().tick == retained.Header().tick);
            CHECK(trace.Header().blackboardRevision == retained.Header().blackboardRevision);
            CHECK(std::ranges::equal(trace.Records(), retained.Records()));
            CHECK(fixture.probe.resumes == 0);
            CHECK(fixture.probe.aborts == 0);
            CHECK(fixture.probe.cleanups == 0);
            fixture.cancellation.RequestCancellation();
            auto cancelled = instance->StepWithTrace({2, fixture.binding, snapshot.Value(), {}}, trace);
            REQUIRE(cancelled.HasValue());
            CHECK(cancelled.Value() == AiTaskState::Cancelled);
            CHECK(trace.Header().blackboard == fixture.binding);
            CHECK(trace.Header().tick == 2);
            CHECK(trace.Header().blackboardRevision == snapshot.Value().CapturedRevision());
            CHECK(fixture.probe.aborts == 1);
            CHECK(fixture.probe.cleanups == 1);
        }

        TEST_CASE("Retained decision trace separates blackboard generations that reuse a revision number",
                  "[ai][decision-graph-runtime][trace]") {
            Fixture fixture;
            const std::array sources{TaskTree(1)};
            const auto plan = fixture.Compile(sources, 1);
            auto instance = fixture.Instance(plan);
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            constexpr std::uint64_t tick = 1;
            const auto revision = snapshot.Value().CapturedRevision();
            DecisionStepTrace trace;
            CHECK_FALSE(trace.Header().MatchesObservation(plan->Digest(), tick, fixture.binding, revision));
            REQUIRE(instance->StepWithTrace({tick, fixture.binding, snapshot.Value(), {}}, trace).HasValue());
            const auto retained = trace;

            auto previousVersion = retained.Header();
            --previousVersion.version;
            CHECK_FALSE(previousVersion.MatchesObservation(plan->Digest(), tick, fixture.binding, revision));
            auto write = fixture.blackboard->BeginWriteBatch();
            REQUIRE(write.HasValue());
            auto staged = std::move(write).Value();
            REQUIRE(staged.Stage({MakeIdentity<BlackboardKeyId>(1), BlackboardScalarValue{false}}).HasValue());
            const auto committed = fixture.blackboard->CommitAtBlackboardSync(std::move(staged));
            REQUIRE(committed.HasValue());
            CHECK_FALSE(retained.Header().MatchesObservation(plan->Digest(), tick, fixture.binding, committed.Value().revision));

            REQUIRE(fixture.blackboard->TeardownAtBlackboardSync().HasValue());
            CHECK(snapshot.Value().Revision().HasError());
            CHECK(retained.Header().MatchesObservation(plan->Digest(), tick, fixture.binding, revision));
            CHECK_FALSE(retained.Header().MatchesObservation(plan->Digest(), tick + 1, fixture.binding, revision));
            CHECK_FALSE(retained.Header().MatchesObservation(Sha256Digest{}, tick, fixture.binding, revision));

            auto newBinding = fixture.binding;
            SECTION("Recreated blackboard uses a new instance generation") {
                ++newBinding.instanceGeneration;
            }
            SECTION("A republished schema uses a new schema generation") {
                ++newBinding.schemaGeneration;
            }
            const auto replacement = BlackboardInstance::Create(newBinding, fixture.schema);
            REQUIRE(replacement.HasValue());
            const auto newSnapshot = replacement.Value()->Snapshot();
            REQUIRE(newSnapshot.HasValue());
            REQUIRE(newSnapshot.Value().CapturedRevision() == revision);
            CHECK_FALSE(retained.Header().MatchesObservation(plan->Digest(), tick, newSnapshot.Value().Binding(), revision));
            CHECK(retained.Header().blackboard == fixture.binding);
        }

        TEST_CASE("Decision graph requires the actual captured immutable schema lease before executing a task",
                  "[ai][decision-graph-runtime]") {
            Fixture fixture;
            const std::array sources{TaskTree(1)};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            const std::array keys{BlackboardKeyDescriptor{.key = MakeIdentity<BlackboardKeyId>(1),
                                                          .kind = BlackboardValueKind::SignedInteger,
                                                          .defaultValue = BlackboardValue{BlackboardScalarValue{std::int64_t{7}}}}};
            auto capture = BlackboardSchema::Capture({SchemaId(), 1, BlackboardUnknownValuePolicy::Reject, keys});
            REQUIRE(capture.HasValue());
            auto different = std::make_shared<const BlackboardSchema>(std::move(capture).Value());
            auto other = BlackboardInstance::Create(fixture.binding, different);
            REQUIRE(other.HasValue());
            auto snapshot = other.Value()->Snapshot();
            REQUIRE(snapshot.HasValue());
            CHECK(snapshot.Value().Schema() == different);
            CHECK(instance->Step({1, fixture.binding, snapshot.Value(), {}}).HasError());
            CHECK(fixture.probe.starts == 0);
            CHECK(fixture.Step(*instance, 1) == AiTaskState::Running);
        }

        TEST_CASE("Decision binding stops after its graph owner cancels from a factory", "[ai][decision-graph-runtime]") {
            Fixture fixture;
            struct Factory final {
                Probe &probe;
                CancellationSource cancellation;
                std::size_t destroyed{};
            } factory{fixture.probe};
            auto registration = Registration(fixture.probe);
            registration.factory.userData = &factory;
            registration.factory.create = [](void *value, std::span<const BehaviorTreeProperty>) -> IBehaviorTreeExecutor * {
                auto &owner = *static_cast<Factory *>(value);
                owner.cancellation.RequestCancellation();
                ++owner.probe.factories;
                return new Provider(owner.probe);
            };
            registration.factory.destroy = [](void *value, IBehaviorTreeExecutor *instance) noexcept {
                ++static_cast<Factory *>(value)->destroyed;
                delete instance;
            };
            auto generation = DecisionNodeGeneration::Capture({&registration, 1}, fixture.admission);
            REQUIRE(generation.HasValue());
            fixture.providers = std::move(generation).Value();
            const auto tree = Tree(1, {TreeNode(1, DecisionControlKind::Root), TreeNode(2, DecisionControlKind::Parallel),
                                       TreeNode(3, DecisionControlKind::Task), TreeNode(4, DecisionControlKind::Task)},
                                   {Edge(1, 1, 2), Edge(2, 2, 3), Edge(3, 2, 4, 1)});
            const auto plan = fixture.Compile(std::span{&tree, 1}, 1);
            auto binding = fixture.RuntimeBinding();
            const auto scope = GENERATE(&AiTaskOperationContext::cancellation, &AiTaskOperationContext::capabilityCancellation,
                                        &AiTaskOperationContext::ownerCancellation);
            binding.operation.*scope = factory.cancellation.Token();

            const auto created = DecisionGraphInstance::Create(plan, fixture.providers, binding);

            REQUIRE(created.HasError());
            CHECK(created.ErrorValue().code.Value() == AIErrors::RuntimeUnavailable.code.Value());
            CHECK(fixture.providers->CanAdmit());
            CHECK(fixture.probe.factories == 1);
            CHECK(factory.destroyed == 1);
            CHECK(fixture.probe.starts == 0);
        }

        TEST_CASE("HSM one-shot provider actions terminate or reject Running with exactly once cleanup", "[ai][decision-graph-runtime]") {
            Fixture fixture;
            auto source = TerminalMachine(1);
            auto &state = std::get<StateMachineAssetDescriptor>(source.body).states[0];
            state.entry = MakeIdentity<TaskId>(6001);
            state.entryProvider = StateMachineProviderAction{{.id = Node(10), .type = Type(501), .source = Location()}, {}};
            const std::array sources{source};
            SECTION("actual terminal success") {
                fixture.probe.succeedTick = 1;
                auto instance = fixture.Instance(fixture.Compile(sources, 1));
                CHECK(fixture.Step(*instance, 1) == AiTaskState::Succeeded);
                CHECK(fixture.probe.starts == 1);
                CHECK(fixture.probe.aborts == 0);
                CHECK(fixture.probe.cleanups == 1);
            }
            SECTION("Running cannot escape as unowned intent") {
                auto instance = fixture.Instance(fixture.Compile(sources, 1));
                auto snapshot = fixture.blackboard->Snapshot();
                REQUIRE(snapshot.HasValue());
                CHECK(instance->Step({1, fixture.binding, snapshot.Value(), {}}).HasError());
                CHECK(fixture.probe.starts == 1);
                CHECK(fixture.probe.aborts == 1);
                CHECK(fixture.probe.cleanups == 1);
            }
        }

        TEST_CASE("HSM subplan callbacks cannot publish after cancellation or blackboard retirement",
                  "[ai][decision-graph-runtime][state-machine]") {
            struct Adapter final : StateMachineActions {
                CancellationSource *cancelOnEntry{};
                CancellationSource *cancelOnUpdate{};
                BlackboardInstance *retireOnUpdate{};
                unsigned updates{};
                unsigned cancellations{};

                bool SupportsSubplans() const noexcept override {
                    return true;
                }

                Result<void> Invoke(const StateMachineActionInvocation &) noexcept override {
                    return Result<void>::Success();
                }

                Result<void> EnterState(const StateMachineStateInvocation &) noexcept override {
                    if (cancelOnEntry)
                        cancelOnEntry->RequestCancellation();
                    return Result<void>::Success();
                }

                Result<AiTaskState> UpdateState(const StateMachineStateInvocation &) noexcept override {
                    ++updates;
                    if (cancelOnUpdate)
                        cancelOnUpdate->RequestCancellation();
                    if (retireOnUpdate)
                        static_cast<void>(retireOnUpdate->TeardownAtBlackboardSync());
                    return Result<AiTaskState>::Success(AiTaskState::Running);
                }

                void CancelState(DecisionNodeId, AiTaskCancellationReason) noexcept override {
                    ++cancellations;
                }
            };

            Fixture fixture;
            const std::array sources{CallingMachine(1, 2, DecisionPlanKind::BehaviorTree), TaskTree(2)};
            const auto plan = fixture.Compile(sources, 1);
            const auto root = std::ranges::find(plan->Graphs(), plan->Root(), &DecisionCompiledGraph::asset);
            REQUIRE(root != plan->Graphs().end());
            const auto machine = std::get<std::shared_ptr<const CookedStateMachinePlan>>(root->execution);
            auto instance = StateMachineInstance::Create(machine, fixture.binding, fixture.RuntimeBinding().operation);
            REQUIRE(instance.HasValue());
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            Adapter adapter;
            SECTION("entry cancellation releases the unpublished child") {
                adapter.cancelOnEntry = &fixture.cancellation;
                REQUIRE(instance.Value()->Step(1, fixture.binding, snapshot.Value(), {}, &adapter).HasError());
                REQUIRE(instance.Value()->TerminalResult());
                CHECK(instance.Value()->TerminalResult()->state == AiTaskState::Cancelled);
                CHECK(adapter.updates == 0);
            }
            SECTION("the last running child cancels the operation") {
                adapter.cancelOnUpdate = &fixture.cancellation;
                REQUIRE(instance.Value()->Step(1, fixture.binding, snapshot.Value(), {}, &adapter).HasError());
                REQUIRE(instance.Value()->TerminalResult());
                CHECK(instance.Value()->TerminalResult()->state == AiTaskState::Cancelled);
                CHECK(adapter.updates == 1);
            }
            SECTION("the last running child retires the snapshot") {
                adapter.retireOnUpdate = fixture.blackboard.get();
                TestSupport::ExpectError(instance.Value()->Step(1, fixture.binding, snapshot.Value(), {}, &adapter),
                                         AIErrors::BlackboardInstanceStale);
                CHECK(adapter.updates == 1);
            }
            SECTION("retirement without a subplan adapter preserves the child for cleanup on retry") {
                REQUIRE(instance.Value()->Step(1, fixture.binding, snapshot.Value(), {}, &adapter).HasValue());
                const bool cancelled = GENERATE(true, false);
                if (cancelled)
                    fixture.cancellation.RequestCancellation();
                else
                    REQUIRE(fixture.blackboard->TeardownAtBlackboardSync().HasValue());

                TestSupport::ExpectError(instance.Value()->Step(2, fixture.binding, snapshot.Value()), AIErrors::TaskContextInvalid);
                CHECK(instance.Value()->ActiveState() == Node(1));
                CHECK_FALSE(instance.Value()->TerminalResult());
                CHECK(adapter.cancellations == 0);

                const auto retried = instance.Value()->Step(2, fixture.binding, snapshot.Value(), {}, &adapter);
                if (cancelled) {
                    REQUIRE(retried.HasValue());
                    CHECK(retried.Value().disposition == StateMachineStepDisposition::Terminal);
                } else {
                    TestSupport::ExpectError(retried, AIErrors::BlackboardInstanceStale);
                }
                REQUIRE(instance.Value()->TerminalResult());
                CHECK(instance.Value()->TerminalResult()->state == (cancelled ? AiTaskState::Cancelled : AiTaskState::Failed));
                CHECK(adapter.updates == 1);
            }
            CHECK(adapter.cancellations == 1);
            CHECK_FALSE(instance.Value()->ActiveState().IsValid());
            CHECK(instance.Value()->CommittedTransitions().empty());
        }

        TEST_CASE("HSM normal exit cancels a running child before invoking its actual exit provider", "[ai][decision-graph-runtime]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            const std::array registrations{Registration(fixture.probe), Registration(fixture.probe, 502, true)};
            auto captured = DecisionNodeGeneration::Capture(registrations, fixture.admission);
            REQUIRE(captured.HasValue());
            fixture.providers = std::move(captured).Value();
            auto machine = CallingMachine(1, 2, DecisionPlanKind::BehaviorTree);
            auto &body = std::get<StateMachineAssetDescriptor>(machine.body);
            body.states[0].exit = MakeIdentity<TaskId>(6001);
            body.states[0].exitProvider = StateMachineProviderAction{{.id = Node(10), .type = Type(502), .source = Location()}, {}};
            body.transitions[0].childOutcome.reset();
            body.transitions[0].event = MakeIdentity<StateMachineEventId>(77);
            const std::array sources{machine, TaskTree(2)};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            REQUIRE(fixture.Step(*instance, 1) == AiTaskState::Running);
            auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            const std::array events{MakeIdentity<StateMachineEventId>(77)};
            auto exited = instance->Step({2, fixture.binding, snapshot.Value(), events});
            REQUIRE(exited.HasValue());
            CHECK(exited.Value() == AiTaskState::Succeeded);
            const std::vector<std::string> expected{"start:5002", "abort", "cleanup", "start:6001", "cleanup"};
            CHECK(fixture.probe.calls == expected);
        }

        TEST_CASE("Hierarchical HSM call exits cancel actual descendant occurrences before ancestor occurrences",
                  "[ai][decision-graph-runtime]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            const DecisionSubplanCall call{Graph(2), DecisionPlanKind::BehaviorTree, {1, 1}};
            StateMachineAssetDescriptor body{.initial = Node(1),
                                             .states = {{.id = Node(1), .initialChild = Node(2), .call = call},
                                                        {.id = Node(2), .parent = Node(1), .call = call},
                                                        {.id = Node(3), .terminal = DecisionStateTerminal::Succeeded}},
                                             .transitions = {{.id = Node(10),
                                                              .source = Node(2),
                                                              .target = Node(3),
                                                              .event = MakeIdentity<StateMachineEventId>(77)}}};
            DecisionGraphSource machine{Graph(1), 1, SchemaId(), {1, 1}, Location(), MakeIdentity<TaskId>(10001), body};
            const std::array sources{machine, TaskTree(2)};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            REQUIRE(fixture.Step(*instance, 1) == AiTaskState::Running);
            REQUIRE(fixture.probe.tasks.size() == 2);
            auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            const std::array events{MakeIdentity<StateMachineEventId>(77)};
            auto completed = instance->Step({2, fixture.binding, snapshot.Value(), events});
            REQUIRE(completed.HasValue());
            CHECK(completed.Value() == AiTaskState::Succeeded);
            REQUIRE(fixture.probe.abortedTasks.size() == 2);
            CHECK(fixture.probe.abortedTasks[0] == fixture.probe.tasks[1]);
            CHECK(fixture.probe.abortedTasks[1] == fixture.probe.tasks[0]);
            CHECK(fixture.probe.cleanups == 2);
        }

        TEST_CASE("HSM self reentry resets only the child occurrence and advances its real task generation",
                  "[ai][decision-graph-runtime]") {
            Fixture fixture;
            fixture.probe.succeedTick = 100;
            auto machine = CallingMachine(1, 2, DecisionPlanKind::BehaviorTree);
            auto &body = std::get<StateMachineAssetDescriptor>(machine.body);
            body.states.resize(1);
            body.transitions[0].target = Node(1);
            body.transitions[0].childOutcome.reset();
            body.transitions[0].event = MakeIdentity<StateMachineEventId>(77);
            const std::array sources{machine, TaskTree(2)};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            REQUIRE(fixture.Step(*instance, 1) == AiTaskState::Running);
            auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            const std::array events{MakeIdentity<StateMachineEventId>(77)};
            auto reentered = instance->Step({2, fixture.binding, snapshot.Value(), events});
            REQUIRE(reentered.HasValue());
            REQUIRE(fixture.Step(*instance, 3) == AiTaskState::Running);
            REQUIRE(fixture.probe.tasks.size() == 2);
            CHECK(fixture.probe.tasks[0].slot.index == fixture.probe.tasks[1].slot.index);
            CHECK(fixture.probe.tasks[0].slot.generation < fixture.probe.tasks[1].slot.generation);
            CHECK(fixture.probe.aborts == 1);
            CHECK(fixture.probe.cleanups == 1);
            REQUIRE(instance->Cancel(AiTaskCancellationReason::Requested).HasValue());
            CHECK(fixture.probe.aborts == 2);
            CHECK(fixture.probe.cleanups == 2);
        }

        TEST_CASE("Decision graph reserves the entire compiled owner task range before creating callbacks",
                  "[ai][decision-graph-runtime]") {
            Fixture fixture;
            const std::array sources{ParallelCalls(1, 2, DecisionPlanKind::BehaviorTree), TaskTree(2)};
            auto plan = fixture.Compile(sources, 1);
            auto binding = fixture.RuntimeBinding();
            binding.availableTaskSlots = plan->Storage().taskSlots - 1;
            CHECK(DecisionGraphInstance::Create(plan, fixture.providers, binding).HasError());
            CHECK(fixture.probe.factories == 0);
        }
    }  // namespace
}  // namespace Horo::AI
