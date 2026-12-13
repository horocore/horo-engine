#include "DecisionGraphCompilerTestSupport.h"

#include <algorithm>
#include <catch2/generators/catch_generators.hpp>
#include <cmath>
#include <limits>

namespace Horo::AI {
    namespace {
        using namespace DecisionGraphTestSupport;

        constexpr auto DerivedUtilityKey = 900ULL;

        struct UtilityFixture final : Fixture {
            UtilityFixture() {
                const std::array keys{BlackboardKeyDescriptor{.key = MakeIdentity<BlackboardKeyId>(DerivedUtilityKey),
                                                              .kind = BlackboardValueKind::Scalar,
                                                              .defaultValue = BlackboardValue{BlackboardScalarValue{0.1}}},
                                      BlackboardKeyDescriptor{.key = MakeIdentity<BlackboardKeyId>(2),
                                                              .kind = BlackboardValueKind::Scalar,
                                                              .defaultValue = BlackboardValue{BlackboardScalarValue{0.25}}}};
                auto captured = BlackboardSchema::Capture({SchemaId(), 1, BlackboardUnknownValuePolicy::Reject, keys});
                REQUIRE(captured.HasValue());
                schema = std::make_shared<const BlackboardSchema>(std::move(captured).Value());
                auto created = BlackboardInstance::Create(binding, schema);
                REQUIRE(created.HasValue());
                blackboard = std::move(created).Value();
            }

            AiTaskState Tick(DecisionGraphInstance &instance, const std::uint64_t tick, AiWorkBudget &agent, AiWorkBudget &global,
                             DecisionStepTrace *trace = nullptr) {
                auto snapshot = blackboard->Snapshot();
                REQUIRE(snapshot.HasValue());
                const DecisionGraphStepInput input{tick, binding, snapshot.Value(), {}, &agent, &global};
                const auto result = trace ? instance.StepWithTrace(input, *trace) : instance.Step(input);
                REQUIRE(result.HasValue());
                return result.Value();
            }
        };

        DecisionGraphSource UtilitySource(const std::uint64_t graph = 1) {
            UtilityDecisionSource body;
            body.root = Node(1);
            body.requirements = {{.key = MakeIdentity<BlackboardKeyId>(2), .kind = BlackboardValueKind::Scalar, .source = Location()}};
            for (const auto id : {2ULL, 3ULL}) {
                UtilityDecisionOption option;
                option.option = {Node(id),
                                 MakeIdentity<TaskId>(5000 + id),
                                 1,
                                 0,
                                 {{.key = MakeIdentity<BlackboardKeyId>(2), .invert = id == 3}}};
                option.provider = {.id = Node(id), .type = Type(501), .descriptorVersion = {1, 1}, .source = Location()};
                body.options.push_back(std::move(option));
            }
            return {Graph(graph), 1, SchemaId(), {1, 1}, Location(), {}, std::move(body)};
        }

        TEST_CASE("Utility graph source and cooked codecs preserve executable selection and canonical identity",
                  "[ai][decision-compiler][utility]") {
            UtilityFixture fixture;
            auto source = UtilitySource();
            auto encoded = DecisionPlanCodec::EncodeSource(std::span{&source, 1}, Graph(1));
            REQUIRE(encoded.HasValue());
            std::ranges::reverse(std::get<UtilityDecisionSource>(source.body).options);
            const auto reordered = DecisionPlanCodec::EncodeSource(std::span{&source, 1}, Graph(1));
            REQUIRE(reordered.HasValue());
            CHECK(encoded.Value() == reordered.Value());
            DecisionGraphAssetId root;
            const auto decoded = DecisionPlanCodec::DecodeSource(encoded.Value(), root);
            REQUIRE(decoded.HasValue());
            const auto plan = fixture.Compile(decoded.Value(), root.Value());
            auto cooked = DecisionPlanCodec::EncodeCooked(*plan);
            REQUIRE(cooked.HasValue());
            auto loaded = DecisionPlanCodec::DecodeCooked(cooked.Value(), fixture.Environment());
            REQUIRE(loaded.HasValue());
            REQUIRE(loaded.Value().plan);
            CHECK(loaded.Value().plan->Digest() == plan->Digest());
            CHECK(plan->Storage().taskSlots == 2);
            auto instance = fixture.Instance(loaded.Value().plan);
            AiWorkBudget agent{8}, global{8};
            CHECK(fixture.Tick(*instance, 1, agent, global) == AiTaskState::Running);
            REQUIRE(fixture.probe.calls.size() == 1);
            CHECK(fixture.probe.calls.front() == "start:5003");
            CHECK(fixture.Tick(*instance, 2, agent, global) == AiTaskState::Succeeded);
            CHECK(fixture.probe.starts == 1);
            CHECK(fixture.probe.resumes == 1);
            CHECK(fixture.probe.cleanups == 1);
        }

        TEST_CASE("Utility selector rejects nonfinite policy and resolves finite ties within both budgets",
                  "[ai][decision-compiler][utility][qualification]") {
            UtilityFixture fixture;
            const auto source = UtilitySource();
            const auto &authored = std::get<UtilityDecisionSource>(source.body).options;
            std::array options{authored[1].option, authored[0].option};
            options[0].considerations.front().invert = false;

            SECTION("nonfinite coefficients cannot enter a selector") {
                options[0].priority = GENERATE(std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity());
                CHECK(UtilitySelector::Capture(fixture.schema, options).HasError());
            }
            SECTION("nonfinite, equal and reversed endpoints cannot enter a selector") {
                auto &score = options[0].considerations.front();
                score.minimum = GENERATE(std::numeric_limits<double>::quiet_NaN(), -std::numeric_limits<double>::infinity(), 1.0, 2.0);
                CHECK(UtilitySelector::Capture(fixture.schema, options).HasError());
                score.minimum = 0;
                score.maximum = std::numeric_limits<double>::infinity();
                CHECK(UtilitySelector::Capture(fixture.schema, options).HasError());
            }
            SECTION("equal scores select the lowest stable ID after complete reservation") {
                const auto selector = UtilitySelector::Capture(fixture.schema, options);
                REQUIRE(selector.HasValue());
                const auto snapshot = fixture.blackboard->Snapshot();
                REQUIRE(snapshot.HasValue());
                std::array<UtilityScoreRecord, 3> evidence{};
                const bool shortAgent = GENERATE(false, true);
                AiWorkBudget agent{shortAgent ? 3U : 4U}, global{shortAgent ? 4U : 3U};
                const auto deferred = selector.Value().Evaluate(snapshot.Value(), fixture.binding.agent, agent, global, evidence);
                REQUIRE(deferred.HasValue());
                CHECK(deferred.Value().budgetExhausted);
                CHECK_FALSE(deferred.Value().selection);
                CHECK(deferred.Value().evidenceWritten == 0);
                CHECK(agent.Remaining() == (shortAgent ? 3U : 4U));
                CHECK(global.Remaining() == (shortAgent ? 4U : 3U));

                AiWorkBudget shared{4};
                const auto evaluated = selector.Value().Evaluate(snapshot.Value(), fixture.binding.agent, shared, shared, evidence);
                REQUIRE(evaluated.HasValue());
                REQUIRE(evaluated.Value().selection);
                CHECK(evaluated.Value().selection->option == options[1].id);
                CHECK(evaluated.Value().selection->action == options[1].action);
                CHECK(evaluated.Value().selection->score == 0.25);
                CHECK(shared.Remaining() == 0);
                CHECK(evaluated.Value().evidenceWritten == evidence.size());
                CHECK(evaluated.Value().evidenceDropped == 1);
                CHECK(evidence[0].option == options[1].id);
                CHECK(evidence[2].option == options[0].id);
            }
        }

        TEST_CASE("A full-scale Utility step requires reaching the authored endpoint", "[ai][decision-compiler][utility]") {
            UtilityFixture fixture;
            const auto source = UtilitySource();
            const auto &authored = std::get<UtilityDecisionSource>(source.body).options;
            std::array options{authored[0].option, authored[1].option};
            auto &step = options[0].considerations.front();
            step.curve = UtilityResponseCurve::Step;
            step.parameter = 1;
            step.invert = GENERATE(false, true);
            constexpr double input = 0.25;
            double endpoint{};
            bool reached = true;
            SECTION("the input is one representable value short") {
                endpoint = std::nextafter(input, step.invert ? 0.0 : 1.0);
                reached = false;
            }
            SECTION("the input is exactly at the endpoint") {
                endpoint = input;
            }
            SECTION("the input exceeds the endpoint") {
                endpoint = std::nextafter(input, step.invert ? 1.0 : 0.0);
            }
            step.minimum = step.invert ? endpoint : -1.0;
            step.maximum = step.invert ? 1.0 : endpoint;

            const auto selector = UtilitySelector::Capture(fixture.schema, options);
            REQUIRE(selector.HasValue());
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            AiWorkBudget agent{4}, global{4};
            std::array<UtilityScoreRecord, 4> evidence{};
            const auto result = selector.Value().Evaluate(snapshot.Value(), fixture.binding.agent, agent, global, evidence);
            REQUIRE(result.HasValue());
            REQUIRE(result.Value().selection);
            CHECK(evidence[0].score == (reached ? 1.0 : 0.0));
            CHECK(evidence[1].score == evidence[0].score);
            CHECK(result.Value().selection->option == (reached ? options[0].id : options[1].id));
        }

        TEST_CASE("Logistic scoring preserves midpoint ties and distinguishes a positive response from zero",
                  "[ai][decision-compiler][utility]") {
            UtilityFixture fixture;
            const auto source = UtilitySource();
            const auto &authored = std::get<UtilityDecisionSource>(source.body).options;
            std::array options{authored[1].option, authored[0].option};
            auto &logistic = options[0].considerations.front();
            auto &linear = options[1].considerations.front();
            logistic.curve = UtilityResponseCurve::Logistic;
            logistic.invert = false;
            logistic.parameter = GENERATE(1.0, 4.0, 6.0, 64.0);
            bool midpoint = true;
            SECTION("both curves at the midpoint use the lowest stable ID") {
                linear.maximum = logistic.maximum = 0.5;
            }
            SECTION("a low nonzero sigmoid response beats the lower ID") {
                midpoint = false;
                linear.minimum = 0.25;
                logistic.maximum = 1e20;
            }
            const auto selector = UtilitySelector::Capture(fixture.schema, options);
            REQUIRE(selector.HasValue());
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            AiWorkBudget agent{4}, global{4};
            std::array<UtilityScoreRecord, 4> evidence{};
            const auto result = selector.Value().Evaluate(snapshot.Value(), fixture.binding.agent, agent, global, evidence);
            REQUIRE(result.HasValue());
            REQUIRE(result.Value().selection);
            CHECK(result.Value().selection->option == (midpoint ? options[1].id : options[0].id));
            REQUIRE(evidence[2].score);
            CHECK(*evidence[2].score > 0);
            CHECK(evidence[3].score == evidence[2].score);
            if (midpoint)
                CHECK(evidence[2].score == 0.5);
        }

        TEST_CASE("Utility selection preserves full-range and small inverted responses", "[ai][decision-compiler][utility]") {
            UtilityFixture fixture;
            const auto source = UtilitySource();
            const auto &authored = std::get<UtilityDecisionSource>(source.body).options;
            std::array options{authored[0].option, authored[1].option};
            auto &forward = options[0].considerations.front();
            auto &inverse = options[1].considerations.front();
            double expectedForward{};
            double expectedInverse{};
            SECTION("finite endpoints span more than a double width") {
                constexpr auto limit = std::numeric_limits<double>::max();
                forward.minimum = inverse.minimum = -limit;
                forward.maximum = inverse.maximum = limit;
                const auto position = GENERATE(-1.0, 0.0, 1.0);
                auto batch = fixture.blackboard->BeginWriteBatch();
                REQUIRE(batch.HasValue());
                auto staged = std::move(batch).Value();
                REQUIRE(staged.Stage({forward.key, BlackboardScalarValue{position * limit}}).HasValue());
                REQUIRE(fixture.blackboard->CommitAtBlackboardSync(std::move(staged)).HasValue());
                expectedForward = (position + 1) / 2;
                expectedInverse = 1 - expectedForward;
            }
            SECTION("a tiny positive inverted response beats a zero score") {
                forward.minimum = 0.25;
                inverse.minimum = -1e20;
                inverse.maximum = 0.5;
                expectedInverse = 0.25 / 1e20;
            }
            const auto selector = UtilitySelector::Capture(fixture.schema, options);
            REQUIRE(selector.HasValue());
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            AiWorkBudget agent{4}, global{4};
            std::array<UtilityScoreRecord, 4> evidence{};
            const auto evaluated = selector.Value().Evaluate(snapshot.Value(), fixture.binding.agent, agent, global, evidence);
            REQUIRE(evaluated.HasValue());
            REQUIRE(evaluated.Value().selection);
            CHECK(evaluated.Value().selection->option == (expectedForward >= expectedInverse ? options[0].id : options[1].id));
            CHECK(evaluated.Value().selection->score == std::max(expectedForward, expectedInverse));
            CHECK(evidence[0].score == expectedForward);
            CHECK(evidence[1].score == expectedForward);
            CHECK(evidence[2].score == expectedInverse);
            CHECK(evidence[3].score == expectedInverse);
        }

        TEST_CASE("Learned Utility waits for the authored selection budget before running inference", "[ai][decision-compiler][utility]") {
            UtilityFixture fixture;
            const auto source = UtilitySource();
            auto instance = fixture.Instance(fixture.Compile(std::span{&source, 1}, 1));
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());

            const auto task = MakeIdentity<TaskId>(5002);
            AiCapabilityDescriptorRegistry declarations;
            REQUIRE(declarations.Register({task, SchemaId()}).HasValue());
            const auto tasks = declarations.Freeze();
            const auto target = MakeIdentity<LocalPolicyTargetId>(1);
            const std::array targets{target};
            const std::array features{MakeIdentity<LocalPolicyFeatureId>(1)};
            const std::array<std::int16_t, 1> weights{1};
            const std::array rows{LocalPolicyRowSource{task, 0, weights}};
            const auto cooked = LocalLearnedPolicy::Cook({MakeIdentity<LocalPolicyModelId>(1), 1, targets, features, rows},
                                                         {target, true, sizeof(LocalLearnedPolicy), 3}, tasks, SchemaId());
            REQUIRE(cooked.HasValue());
            const auto &model = cooked.Value();
            const std::array tensor{LocalPolicyFeature{features.front(), 1}};
            AiWorkBudget inference{model.RequiredWork()};
            const LocalPolicyUtilityInput
                policy{model,    tasks, tensor, model.Digest(), target, model.TensorSchemaVersion(), snapshot.Value().CapturedRevision(),
                       inference};

            const bool shortAgent = GENERATE(true, false);
            AiWorkBudget agent{shortAgent ? 3U : 4U}, global{shortAgent ? 4U : 3U};
            const auto deferred = instance->StepWithLocalPolicy({1, fixture.binding, snapshot.Value(), {}, &agent, &global}, policy);
            REQUIRE(deferred.HasValue());
            CHECK(deferred.Value() == AiTaskState::Running);
            CHECK(fixture.probe.calls.empty());
            CHECK(inference.Remaining() == model.RequiredWork());

            AiWorkBudget resumed{4};
            REQUIRE(instance->StepWithLocalPolicy({2, fixture.binding, snapshot.Value(), {}, &resumed, &resumed}, policy).HasValue());
            REQUIRE_FALSE(fixture.probe.calls.empty());
            CHECK(fixture.probe.calls.front() == "start:5002");
            CHECK(fixture.probe.starts == 1);
            CHECK(inference.Remaining() == 0);
        }

        TEST_CASE("Utility graph reserves host budgets before selection and emits bounded versioned score evidence",
                  "[ai][decision-compiler][utility]") {
            UtilityFixture fixture;
            auto source = UtilitySource();
            auto instance = fixture.Instance(fixture.Compile(std::span{&source, 1}, 1));
            auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            CHECK(instance->Step({1, fixture.binding, snapshot.Value(), {}}).HasError());
            AiWorkBudget shortAgent{3}, global{12};
            DecisionStepTrace trace;
            CHECK(fixture.Tick(*instance, 1, shortAgent, global, &trace) == AiTaskState::Running);
            CHECK(shortAgent.Remaining() == 3);
            CHECK(global.Remaining() == 12);
            CHECK(fixture.probe.starts == 0);
            CHECK(trace.Records().empty());
            AiWorkBudget agent{4};
            CHECK(fixture.Tick(*instance, 2, agent, global, &trace) == AiTaskState::Succeeded);
            CHECK(agent.Remaining() == 0);
            CHECK(global.Remaining() == 8);
            CHECK(trace.Header().version == DecisionTraceHeader::CurrentVersion);
            CHECK(trace.Header().blackboardRevision == snapshot.Value().CapturedRevision());
            CHECK(std::ranges::count(trace.Records(), DecisionStepRecordKind::UtilityScore, &DecisionStepRecord::kind) == 4);
            CHECK(trace.Records().size() == 5);
            CHECK(trace.Records()[0].key == MakeIdentity<BlackboardKeyId>(2));
            CHECK(trace.Records()[0].utilityScore == 0.25);
            CHECK_FALSE(trace.Records()[1].key.IsValid());
        }

        TEST_CASE("Utility graph cancellation and repeated mixed-family calls use canonical task cleanup and generations",
                  "[ai][decision-compiler][utility]") {
            UtilityFixture fixture;
            const std::array sources{ParallelCalls(1, 2, DecisionPlanKind::Utility), UtilitySource(2)};
            const auto plan = fixture.Compile(sources, 1);
            auto instance = fixture.Instance(plan);
            AiWorkBudget agent{8}, global{8};
            CHECK(fixture.Tick(*instance, 1, agent, global) == AiTaskState::Running);
            REQUIRE(fixture.probe.tasks.size() == 2);
            CHECK(fixture.probe.tasks[0] != fixture.probe.tasks[1]);
            REQUIRE(instance->Cancel(AiTaskCancellationReason::Requested).HasValue());
            CHECK(fixture.probe.aborts == 2);
            CHECK(fixture.probe.cleanups == 2);
            REQUIRE(instance->Cancel(AiTaskCancellationReason::Requested).HasValue());
            CHECK(fixture.probe.aborts == 2);
            CHECK(fixture.probe.cleanups == 2);
        }

        TEST_CASE("A failed Utility provider preserves parallel policy and leaves a replacement graph usable",
                  "[ai][decision-compiler][utility][qualification]") {
            UtilityFixture fixture;
            const bool stopOnFailure = GENERATE(false, true);
            const auto policy =
                stopOnFailure ? BehaviorTreeParallelPolicy::StopOthersOnFailure : BehaviorTreeParallelPolicy::RequireAllSuccess;
            const std::array sources{ParallelCalls(1, 2, DecisionPlanKind::Utility, policy), UtilitySource(2)};
            const auto plan = fixture.Compile(sources, 1);
            auto instance = fixture.Instance(plan);
            AiTaskContinuation sibling;
            bool siblingWasCurrent{};
            fixture.probe.onStart = [&] {
                if (fixture.probe.starts == 1) {
                    sibling = fixture.probe.continuation;
                } else {
                    siblingWasCurrent = sibling.IsCurrent();
                    fixture.probe.startOutcome = Result<AiTaskState>::Failure(MakeError(AIErrors::CapabilityUnavailable));
                }
            };
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            AiWorkBudget agent{8}, global{8};
            DecisionStepTrace trace;
            const auto first = instance->StepWithTrace({1, fixture.binding, snapshot.Value(), {}, &agent, &global}, trace);
            REQUIRE(first.HasValue());
            const auto expected = stopOnFailure ? AiTaskState::Failed : AiTaskState::Running;
            CHECK(first.Value() == expected);
            CHECK(siblingWasCurrent);
            REQUIRE(fixture.probe.tasks.size() == 2);
            CHECK(fixture.probe.tasks[0] != fixture.probe.tasks[1]);
            CHECK(trace.Header().outcome == expected);
            CHECK(sibling.IsCurrent() == !stopOnFailure);
            if (!stopOnFailure)
                CHECK(fixture.Tick(*instance, 2, agent, global, &trace) == AiTaskState::Failed);
            CHECK(trace.Header().outcome == AiTaskState::Failed);
            CHECK_FALSE(sibling.IsCurrent());

            instance.reset();
            CHECK(fixture.probe.aborts == (stopOnFailure ? 1 : 0));
            CHECK(fixture.probe.cleanups == 2);
            fixture.probe.onStart = {};
            fixture.probe.startOutcome.reset();
            auto replacement = fixture.Instance(plan);
            AiWorkBudget replacementAgent{8}, replacementGlobal{8};
            REQUIRE(fixture.Tick(*replacement, 1, replacementAgent, replacementGlobal) == AiTaskState::Running);
            REQUIRE(fixture.Tick(*replacement, 2, replacementAgent, replacementGlobal) == AiTaskState::Succeeded);
            CHECK(fixture.probe.cleanups == 4);
            CHECK_FALSE(sibling.IsCurrent());
        }

        TEST_CASE("Compiled utility honors sparse scalar bindings and derived-value revocation", "[ai][decision-compiler][utility]") {
            UtilityFixture fixture;
            const auto key = MakeIdentity<BlackboardKeyId>(DerivedUtilityKey);
            auto source = UtilitySource();
            auto &body = std::get<UtilityDecisionSource>(source.body);
            body.requirements.push_back({.key = key, .kind = BlackboardValueKind::Scalar, .source = Location()});
            body.options.back().option.considerations.front() = {.key = key};
            std::ranges::reverse(body.options);
            auto instance = fixture.Instance(fixture.Compile(std::span{&source, 1}, 1));

            const auto permission = std::make_shared<BlackboardValueAuthorization>();
            auto batch = fixture.blackboard->BeginWriteBatch();
            REQUIRE(batch.HasValue());
            auto staged = std::move(batch).Value();
            REQUIRE(staged.Stage({key, BlackboardScalarValue{0.875}, permission}).HasValue());
            REQUIRE(fixture.blackboard->CommitAtBlackboardSync(std::move(staged)).HasValue());
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());

            AiWorkBudget agent{4}, shortGlobal{3};
            DecisionStepTrace trace;
            CHECK(fixture.Tick(*instance, 1, agent, shortGlobal, &trace) == AiTaskState::Running);
            CHECK(agent.Remaining() == 4);
            CHECK(shortGlobal.Remaining() == 3);
            CHECK(trace.Records().empty());
            CHECK(fixture.probe.starts == 0);

            AiWorkBudget global{4};
            const DecisionGraphStepInput input{2, fixture.binding, snapshot.Value(), {}, &agent, &global};
            SECTION("Current value participates without exposing derived scores in the retained trace") {
                REQUIRE(instance->StepWithTrace(input, trace).HasValue());
                REQUIRE(fixture.probe.calls.size() >= 1);
                CHECK(fixture.probe.calls.front() == "start:5003");
                REQUIRE(trace.Records().size() >= 4);
                CHECK(trace.Records()[0].utilityScore == 0.25);
                CHECK(trace.Records()[1].utilityScore == 0.25);
                CHECK(trace.Records()[2].key == key);
                CHECK_FALSE(trace.Records()[2].utilityScore);
                CHECK_FALSE(trace.Records()[3].key.IsValid());
                CHECK_FALSE(trace.Records()[3].utilityScore);
                CHECK(agent.Remaining() == 0);
                CHECK(global.Remaining() == 0);
            }
            SECTION("Revoked frozen value cannot publish or start a task") {
                permission->Revoke();
                const auto result = instance->StepWithTrace(input, trace);
                REQUIRE(result.HasError());
                CHECK(result.ErrorValue().code.Value() == AIErrors::BlackboardInstanceStale.code.Value());
                CHECK(trace.Records().empty());
                CHECK(fixture.probe.starts == 0);
            }
        }

        TEST_CASE("HSM Utility reentry advances the selected task generation and releases prior callbacks exactly once",
                  "[ai][decision-compiler][utility]") {
            UtilityFixture fixture;
            fixture.probe.succeedTick = 100;
            auto machine = CallingMachine(1, 2, DecisionPlanKind::Utility);
            auto &body = std::get<StateMachineAssetDescriptor>(machine.body);
            body.states.resize(1);
            body.transitions[0].target = Node(1);
            body.transitions[0].childOutcome.reset();
            body.transitions[0].event = MakeIdentity<StateMachineEventId>(77);
            const std::array sources{machine, UtilitySource(2)};
            auto instance = fixture.Instance(fixture.Compile(sources, 1));
            AiWorkBudget agent{20}, global{20};
            CHECK(fixture.Tick(*instance, 1, agent, global) == AiTaskState::Running);
            auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            const std::array events{MakeIdentity<StateMachineEventId>(77)};
            REQUIRE(instance->Step({2, fixture.binding, snapshot.Value(), events, &agent, &global}).HasValue());
            CHECK(fixture.Tick(*instance, 3, agent, global) == AiTaskState::Running);
            REQUIRE(fixture.probe.tasks.size() == 2);
            CHECK(fixture.probe.tasks[0].slot.index == fixture.probe.tasks[1].slot.index);
            CHECK(fixture.probe.tasks[0].slot.generation < fixture.probe.tasks[1].slot.generation);
            CHECK(fixture.probe.aborts == 1);
            CHECK(fixture.probe.cleanups == 1);
            REQUIRE(instance->Cancel(AiTaskCancellationReason::Requested).HasValue());
            CHECK(fixture.probe.aborts == 2);
            CHECK(fixture.probe.cleanups == 2);
        }

        TEST_CASE("Mixed graph budget reserves Utility selection before stepping the closure", "[ai][decision-compiler][utility]") {
            UtilityFixture fixture;
            auto machine = CallingMachine(2, 3, DecisionPlanKind::Utility);
            auto &body = std::get<StateMachineAssetDescriptor>(machine.body);
            body.states.push_back({.id = Node(4), .source = Location()});
            body.transitions.front().target = Node(4);
            body.transitions.push_back({.id = Node(5), .source = Node(4), .target = Node(2), .location = Location()});
            body.maximumTransitionsPerStep = 2;
            const std::array sources{CallTree(1, 2, DecisionPlanKind::StateMachine), machine, UtilitySource(3)};
            const auto plan = fixture.Compile(sources, 1);
            auto graph = fixture.Instance(plan);
            const auto units = plan->MaximumDecisionWorkUnits();
            REQUIRE(units.has_value());
            const auto snapshot = fixture.blackboard->Snapshot().Value();
            const DecisionGraphStepInput input{1, fixture.binding, snapshot, {}};
            AiWorkBudget shortBudget{*units - 1};
            const auto denied = graph->StepBudgeted(input, shortBudget);
            REQUIRE(denied.HasValue());
            CHECK_FALSE(denied.Value().has_value());
            CHECK(shortBudget.Remaining() == *units - 1);
            CHECK(fixture.probe.starts == 0);
            AiWorkBudget fullBudget{*units};
            const auto stepped = graph->StepBudgeted(input, fullBudget);
            REQUIRE(stepped.HasValue());
            CHECK(stepped.Value() == std::optional{AiTaskState::Running});
            CHECK(fullBudget.Remaining() == 0);
            CHECK(fixture.probe.starts == 1);
            CHECK(graph->NextFixedWakeTick() == std::optional<std::uint64_t>{2});

            DecisionStepTrace trace;
            AiWorkBudget nextBudget{*units};
            const auto finished = graph->StepBudgetedWithTrace({2, fixture.binding, snapshot, {}}, nextBudget, trace);
            REQUIRE(finished.HasValue());
            CHECK(finished.Value() == std::optional{AiTaskState::Succeeded});
            CHECK(std::ranges::count(trace.Records(), DecisionStepRecordKind::StateMachineTransition, &DecisionStepRecord::kind) == 2);
            CHECK_FALSE(graph->NextFixedWakeTick().has_value());
        }

        TEST_CASE("Utility compilation rejects missing scalar bindings malformed providers and nonfinite policy before factories",
                  "[ai][decision-compiler][utility]") {
            UtilityFixture fixture;
            auto source = UtilitySource();
            auto &body = std::get<UtilityDecisionSource>(source.body);
            SECTION("Required scalar binding is absent") {
                body.requirements.clear();
            }
            SECTION("Option has a conflicting provider identity") {
                body.options[0].provider.id = Node(90);
            }
            SECTION("A task provider is required") {
                body.options[0].provider.type = Type(999);
            }
            SECTION("Untrusted nonfinite score policy is rejected") {
                body.options[0].option.priority = std::numeric_limits<double>::infinity();
            }
            const auto compiled = DecisionGraphCompiler::Compile(Graph(1), std::span{&source, 1}, fixture.Environment());
            CHECK((compiled.HasError() || !compiled.Value().plan));
            CHECK(fixture.probe.factories == 0);
        }
    }  // namespace
}  // namespace Horo::AI
