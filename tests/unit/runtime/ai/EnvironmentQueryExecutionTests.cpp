#include "AllocationProbe.h"
#include "EnvironmentQueryTestSupport.h"
#include "Horo/AI/AIErrors.h"
#include "Horo/AI/DecisionNodeRegistration.h"
#include "Horo/AI/DecisionPlanCodec.h"
#include "Horo/AI/DecisionQueryTask.h"
#include "Horo/AI/EnvironmentQueryCache.h"
#include "Horo/AI/EnvironmentQueryContexts.h"
#include "Horo/AI/EnvironmentQueryExecution.h"
#include "Horo/AI/EnvironmentQueryGenerators.h"
#include "Horo/AI/EnvironmentQuerySourceCodec.h"
#include "Horo/Foundation/JobSystem.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

Horo::AI::DecisionNodeRegistration HoroGeneratedDecisionNode_ChoosePatrolPoint();

namespace Horo::AI {
    namespace {
        using namespace QueryTestSupport;

        enum class SourceFailure {
            None,
            Generation,
            IncompleteGeneration,
            Admission,
            Poll,
            UnknownPoll,
            DiagnosticPoll,
            TypedAdmission
        };

        struct ExecutionProbe final {
            bool current{true};
            bool ready{true};
            bool backpressure{};
            bool overrun{};
            bool generationOverrun{};
            SourceFailure failure{SourceFailure::None};
            int generated{};
            int attempts{};
            int polls{};
            int cancelled{};
            CancellationSource *revokeOnCurrent{};
            CancellationSource *revokeOnStart{};
            CancellationSource *revokeOnPoll{};
            QueryStageId lastStage;
            std::optional<Runtime::EntityRef> actor;
            std::size_t pointCount{2};
            std::optional<bool> filter;
            std::optional<QueryStageId> filterOnlyStage;
            std::optional<QueryStageId> nonFiniteStage;
            std::optional<QueryTestAvailability> nextAvailability;
            std::function<void()> onCurrent;
            std::function<void()> onGenerate;
            std::function<void()> onTestStart;
            std::function<void()> onPoll;
            std::function<void()> onCancel;
            std::size_t destroyed{};
        };

        class ExecutionSource final : public IQueryExecutionSource {
        public:
            explicit ExecutionSource(ExecutionProbe &probe) : probe_(probe) {}

            ~ExecutionSource() override {
                ++probe_.destroyed;
            }

            bool IsCurrent(const QueryExecutionInputs &) const noexcept override {
                if (probe_.onCurrent)
                    probe_.onCurrent();
                if (probe_.revokeOnCurrent)
                    probe_.revokeOnCurrent->RequestCancellation();
                return probe_.current;
            }

            Result<QueryGenerationResult> Generate(const QueryExecutionInputs &, const QueryGeneratorOutput &output) override {
                ++probe_.generated;
                if (probe_.onGenerate)
                    probe_.onGenerate();
                if (probe_.failure == SourceFailure::Generation)
                    throw std::runtime_error("generator failed");
                if (probe_.actor) {
                    output.items[0] = *probe_.actor;
                    return Result<QueryGenerationResult>::Success({.provenance = output.provenance, .itemCount = 1});
                }
                REQUIRE(probe_.pointCount <= output.items.size());
                const auto written = probe_.failure == SourceFailure::IncompleteGeneration ? 1U : probe_.pointCount;
                for (std::size_t index = 0; index < written; ++index)
                    output.items[index] = Math::WorldCoordinate64::FromMillimeters(static_cast<std::int64_t>(index + 1), 0, 0);
                return Result<QueryGenerationResult>::Success({.provenance = output.provenance, .itemCount = probe_.pointCount});
            }

            Result<bool> StartTest(const QueryExecutionInputs &, const QueryStageId stage, const QueryGeneratedItem &item) override {
                ++probe_.attempts;
                if (probe_.failure == SourceFailure::Admission)
                    throw std::runtime_error("test admission failed");
                if (probe_.failure == SourceFailure::TypedAdmission)
                    return Result<bool>::Failure(MakeError(AIErrors::CapabilityUnavailable));
                probe_.lastStage = stage;
                if (probe_.backpressure)
                    return Result<bool>::Success(false);
                const auto *point = std::get_if<Math::WorldCoordinate64>(&item);
                double metric = point ? static_cast<double>(point->Millimeters()[0]) / 2.0 : 1.0;
                if (probe_.nonFiniteStage == stage)
                    metric = std::numeric_limits<double>::quiet_NaN();
                sample_ = {.stage = stage,
                           .availability = std::exchange(probe_.nextAvailability, std::nullopt).value_or(QueryTestAvailability::Available),
                           .filter = probe_.filter,
                           .metric = metric};
                if (probe_.onTestStart)
                    probe_.onTestStart();
                if (probe_.revokeOnStart)
                    probe_.revokeOnStart->RequestCancellation();
                return Result<bool>::Success(true);
            }

            Result<std::optional<QueryTestSample>> PollTest() override {
                ++probe_.polls;
                if (probe_.onPoll)
                    probe_.onPoll();
                if (probe_.revokeOnPoll)
                    probe_.revokeOnPoll->RequestCancellation();
                if (probe_.failure == SourceFailure::Poll)
                    throw std::runtime_error("poll failed");
                if (probe_.failure == SourceFailure::DiagnosticPoll) {
                    struct DiagnosticFailure final : std::exception {
                        const char *what() const noexcept override {
                            return "Provider polling failed with a native diagnostic that requires owned string allocation at the query "
                                   "boundary.";
                        }
                    };

                    throw DiagnosticFailure{};
                }
                if (probe_.failure == SourceFailure::UnknownPoll)
                    throw 42;
                return Result<std::optional<QueryTestSample>>::Success(probe_.ready ? std::exchange(sample_, std::nullopt) : std::nullopt);
            }

            void CancelTest() noexcept override {
                ++probe_.cancelled;
                sample_.reset();
                if (probe_.onCancel)
                    probe_.onCancel();
            }

        private:
            ExecutionProbe &probe_;
            std::optional<QueryTestSample> sample_;
        };

        class OwnerSource final : public IOwnerQueryExecutionSource {
        public:
            explicit OwnerSource(ExecutionProbe &probe) : IOwnerQueryExecutionSource({2, 1}), probe_(probe) {}

            bool IsCurrent(const QueryExecutionInputs &) const noexcept override {
                return probe_.current;
            }

        protected:
            Result<QueryGenerationResult> GenerateAtOwner(const QueryExecutionInputs &, const QueryGeneratorOutput &output,
                                                          AiWorkBudget &budget) noexcept override {
                (void)budget.Consume(probe_.generationOverrun ? 3 : 2);
                ++probe_.generated;
                const std::array points{Math::WorldCoordinate64::FromMillimeters(1, 0, 0),
                                        Math::WorldCoordinate64::FromMillimeters(2, 0, 0)};
                return GenerateQueryPoints(points, output);
            }

            Result<QueryTestSample> TestAtOwner(const QueryExecutionInputs &, const QueryStageId stage, const QueryGeneratedItem &item,
                                                AiWorkBudget &budget) noexcept override {
                (void)budget.Consume(probe_.overrun ? 2 : 1);
                ++probe_.attempts;
                return Result<QueryTestSample>::Success(
                    {.stage = stage, .metric = static_cast<double>(std::get<Math::WorldCoordinate64>(item).Millimeters()[0]) / 2.0});
            }

        private:
            ExecutionProbe &probe_;
        };

        class ScheduledQuery final : public IAiScheduledDecision {
        public:
            explicit ScheduledQuery(QueryExecution &query) : query_(query) {}

            Result<AiSliceOutcome> Evaluate(const AiDecisionSliceContext &context, AiWorkBudget &budget) noexcept override {
                AiWorkBudget queryBudget{10};
                query_.Advance(context.tick, {queryBudget, budget, budget});
                return Result<AiSliceOutcome>::Success(AiSliceOutcome::Complete);
            }

            Result<bool> Commit(const AiDecisionSliceContext &, AiWorkBudget &) noexcept override {
                return Result<bool>::Success(true);
            }

            void Cancel() noexcept override {
                query_.Cancel();
            }

        private:
            QueryExecution &query_;
        };

        QueryProviderId ExecutionTestProvider() {
            return MakeIdentity<QueryProviderId>(103);
        }

        [[nodiscard]] std::unique_ptr<QueryExecution> MakeExecution(
            ExecutionProbe &probe, Runtime::RuntimeScene &scene, bool reverseStages = false, bool deterministic = false,
            QueryExecutionInputs *capturedInputs = nullptr, QueryDebugCaptureSettings debugCapture = {},
            CancellationToken ownerCancellation = {}, std::optional<BuiltinQueryContext> entityContext = {},
            std::shared_ptr<const BlackboardValueAuthorization> authorization = {}) {
            QueryFixture fixture;
            if (probe.actor)
                fixture.items.front().kind = QueryItemKind::Actor;
            if (entityContext)
                fixture.generator.contexts = {{BuiltinQueryContextId(*entityContext), {1, 1}}};
            auto testOrigin = fixture.generator.origin;
            testOrigin.provider = ExecutionTestProvider();
            const QueryTestDescriptor test{MakeIdentity<QueryTestId>(17), testOrigin, fixture.items[0].id, {1, 1}, {}, {}};
            const auto registry = fixture.Registry(std::span{&test, 1});
            const auto plan = fixture.Plan(registry, test.id, reverseStages);
            std::vector<QueryScoreRule> rules;
            for (const auto &stage : plan.Stages().subspan(1)) {
                const bool filterOnly = probe.filterOnlyStage == stage.id;
                const bool needsFilter = probe.filterOnlyStage ? filterOnly : probe.filter.has_value();
                rules.push_back({.stage = stage.id,
                                 .requiredFilterValue = needsFilter ? std::optional{true} : std::nullopt,
                                 .score = filterOnly ? std::nullopt : std::optional{QueryScoreRange{}}});
            }
            auto scoring = QueryScoringPlan::Capture(plan, registry, rules, QueryScoreTieBreak::StableIndex);
            REQUIRE(scoring.HasValue());
            const auto providers = QueryContextProviderRegistry::Capture({}, registry);
            REQUIRE(providers.HasValue());
            QueryContextCapture capture;
            const auto view = scene.View();
            auto source = Source(view);
            if (entityContext == BuiltinQueryContext::Group)
                source.group = std::span{&source.querier, 1};
            const auto contexts = capture.Capture(plan, registry, providers.Value(), view, source);
            REQUIRE(contexts.HasValue());
            const QueryExecutionInputs inputs{{AiRuntimeIncarnation::Create(7).Value(), {1, 1}},
                                              contexts.Value(),
                                              std::move(ownerCancellation),
                                              std::move(authorization)};
            if (capturedInputs)
                *capturedInputs = inputs;
            const QueryGeneratorProvenance provenance{plan.Stages()[0].id, fixture.generator.id, fixture.generator.origin.provider, 1};
            const auto admit = [&]() {
                if (deterministic)
                    return QueryExecution::AdmitDeterministic(inputs, provenance, std::move(scoring).Value(),
                                                              {4, 8, 2, 2, 2, true, debugCapture}, std::make_unique<OwnerSource>(probe));
                return QueryExecution::Admit(inputs, provenance, std::move(scoring).Value(),
                                             {4, 8, probe.pointCount, 2, 1, true, debugCapture}, std::make_unique<ExecutionSource>(probe));
            };
            auto execution = admit();
            REQUIRE(execution.HasValue());
            return std::move(execution).Value();
        }

        class QueryTaskHost final : public IDecisionQueryTaskHost {
        public:
            struct NativeQuery final {
                EnvironmentQueryPlan plan;
                QuerySchemaRegistry registry;
            };

            Runtime::RuntimeScene &scene;
            ExecutionProbe probe;
            std::size_t admissions{};
            CancellationSource *revokeAdmission{};
            std::function<void()> onAdmission;
            std::optional<NativeQuery> native;
            QueryDebugCaptureSettings debugCapture;
            std::shared_ptr<const BlackboardValueAuthorization> outputAuthorization;

            explicit QueryTaskHost(Runtime::RuntimeScene &value) : scene(value) {}

            Result<std::unique_ptr<QueryExecution>> Admit(const DecisionQueryTaskDescriptor &, const AiTaskOperationContext &operation,
                                                          std::uint64_t submittedTick, std::uint64_t deadlineTick) override {
                ++admissions;
                if (onAdmission)
                    onAdmission();
                if (native.has_value()) {
                    const auto view = scene.View();
                    auto source = Source(view);
                    source.querierLocation = Math::WorldCoordinate64::FromMillimeters(1200, 0, 0);
                    const auto providers = QueryContextProviderRegistry::Capture({}, native->registry);
                    REQUIRE(providers.HasValue());
                    QueryContextCapture capture;
                    const auto contexts = capture.Capture(native->plan, native->registry, providers.Value(), view, source);
                    REQUIRE(contexts.HasValue());
                    return AdmitBuiltinPointQuery(native->plan, native->registry, view,
                                                  {operation.agent, contexts.Value(), operation.ownerCancellation},
                                                  {.submittedTick = submittedTick,
                                                   .deadlineTick = deadlineTick,
                                                   .maximumCandidates = 9,
                                                   .bestCount = 1});
                }
                if (revokeAdmission)
                    revokeAdmission->RequestCancellation();
                return Result<std::unique_ptr<QueryExecution>>::Success(
                    MakeExecution(probe, scene, false, false, nullptr, debugCapture, {}, {}, outputAuthorization));
            }
        };

        struct QueryTaskFixture final {
            std::unique_ptr<Runtime::RuntimeScene> scene{MakeScene()};
            QueryTaskHost host{*scene};
            AgentHandle agent{MakeIdentity<AiRuntimeIncarnation>(7), {1, 1}};
            DecisionNodeId node{MakeIdentity<DecisionNodeId>(5)};
            TaskId task{MakeIdentity<TaskId>(6)};
            BlackboardKeyId output{MakeIdentity<BlackboardKeyId>(7)};
            BlackboardKeyId unrelated{MakeIdentity<BlackboardKeyId>(9)};
            std::unique_ptr<BlackboardInstance> blackboard;
            DecisionQueryTask *executor{};

            void CreateBlackboard(const std::shared_ptr<const BlackboardSchema> &schema) {
                auto created = BlackboardInstance::Create({agent, schema->Identity(), schema->Version(), 1, 1}, schema);
                REQUIRE(created.HasValue());
                blackboard = std::move(created).Value();
            }

            std::shared_ptr<const BehaviorTreeExecutionPlan> BuildTree(const BlackboardValueKind kind) {
                const std::array keys{BlackboardKeyDescriptor{.key = output, .kind = kind, .presence = BlackboardKeyPresence::Optional},
                                      BlackboardKeyDescriptor{.key = unrelated,
                                                              .kind = BlackboardValueKind::Boolean,
                                                              .presence = BlackboardKeyPresence::Optional}};
                auto captured = BlackboardSchema::Capture({.identity = MakeIdentity<BlackboardSchemaId>(8), .keys = keys});
                REQUIRE(captured.HasValue());
                const auto schema = std::make_shared<const BlackboardSchema>(std::move(captured).Value());
                CreateBlackboard(schema);
                const SourceLocation authored{"tests/query_task", 1, 1};
                const auto type = MakeIdentity<DecisionNodeTypeId>(10);
                const DecisionAssetDescriptor asset{.asset = MakeIdentity<DecisionGraphAssetId>(11),
                                                    .kind = DecisionPlanKind::BehaviorTree,
                                                    .blackboardSchema = schema->Identity(),
                                                    .nodes = {{.id = node, .type = type, .source = authored}},
                                                    .source = authored};
                const std::array descriptors{
                    DecisionNodeDescriptor{.type = type,
                                           .origin = {DecisionDescriptorSourceKind::Native, MakeIdentity<DecisionProviderId>(12), 1},
                                           .requirements = {{.key = output,
                                                             .kind = kind,
                                                             .access = BlackboardKeyAccess::ReadWrite,
                                                             .source = authored}},
                                           .source = authored}};
                const auto bindings = DecisionAssetCompiler::Compile(asset, {}, descriptors, std::array{schema});
                REQUIRE(bindings.HasValue());
                REQUIRE(bindings.Value().IsValid());
                const std::array nodes{BehaviorTreeExecutionNode{.id = node, .operation = BehaviorTreeOperation::Task, .task = task}};
                const auto tree = BehaviorTreeExecutionPlan::Compile(bindings.Value().plan, node, nodes, {});
                REQUIRE(tree.HasValue());
                return tree.Value();
            }

            Result<std::unique_ptr<DecisionQueryTask>> Bind(const BehaviorTreeExecutionPlan &tree) {
                QueryFixture fixture;
                if (host.probe.actor)
                    fixture.items.front().kind = QueryItemKind::Actor;
                const auto registry = fixture.Registry();
                const auto plan = fixture.Plan(registry);
                return DecisionQueryTask::Bind({node, task, plan.Id(), plan.ResultSchema().id, plan.ResultSchema().version,
                                                plan.ResultSchema().itemType, output, 4},
                                               plan, registry, tree, host);
            }

            std::unique_ptr<BehaviorTreeInstance> Activate(const std::shared_ptr<const BehaviorTreeExecutionPlan> &tree,
                                                           std::unique_ptr<DecisionQueryTask> implementation,
                                                           CancellationToken owner = {}) {
                executor = implementation.get();
                auto instance = BehaviorTreeInstance::Create(tree,
                                                             {.agent = agent,
                                                              .firstTaskSlot = 100,
                                                              .blackboard = blackboard->Binding(),
                                                              .ownerCancellation = std::move(owner)},
                                                             std::move(implementation));
                REQUIRE(instance.HasValue());
                return std::move(instance).Value();
            }

            std::unique_ptr<BehaviorTreeInstance> Start(const BlackboardValueKind kind = BlackboardValueKind::WorldCoordinate,
                                                        CancellationToken owner = {}) {
                const auto tree = BuildTree(kind);
                auto bound = Bind(*tree);
                REQUIRE(bound.HasValue());
                return Activate(tree, std::move(bound).Value(), std::move(owner));
            }

            AiTaskState Evaluate(BehaviorTreeInstance &instance, const std::uint64_t tick) {
                const auto snapshot = blackboard->Snapshot();
                REQUIRE(snapshot.HasValue());
                const auto evaluated = instance.Evaluate(tick, snapshot.Value(), agent);
                REQUIRE(evaluated.HasValue());
                return evaluated.Value();
            }
        };

        TEST_CASE("EQS task rejects incompatible compiled output before activating the behavior tree", "[unit][ai][eqs][task]") {
            QueryTaskFixture fixture;
            const auto tree = fixture.BuildTree(BlackboardValueKind::Boolean);
            ExpectError(fixture.Bind(*tree), AIErrors::BlackboardValueTypeMismatch);
            CHECK(fixture.host.admissions == 0);
        }

        TEST_CASE("EQS authored binding refuses incompatible versions or an ambiguous output", "[unit][ai][eqs][task]") {
            QueryTaskFixture fixture;
            QueryFixture source;
            auto registry = source.Registry();
            const auto plan = source.Plan(registry);
            const auto tree = fixture.BuildTree(BlackboardValueKind::WorldCoordinate);
            BehaviorTreeQueryOutput output{plan.Id(),
                                           plan.ResultSchema().id,
                                           plan.ResultSchema().version,
                                           plan.ResultSchema().itemType,
                                           fixture.output,
                                           4};
            DecisionNodeConfiguration authored{fixture.node};
            SECTION("a saved version must match the admitted query") {
                ++output.resultVersion;
            }
            SECTION("a replacement registry retains the item ID and kind but exceeds the admitted item version") {
                source.items.front().origin.version = 2;
                source.generator.outputItemVersion = {2, 2};
                registry = source.Registry();
            }
            SECTION("a node cannot choose between two output declarations") {
                authored.properties.emplace_back(MakeIdentity<BehaviorTreePropertyId>(1), "First", BehaviorTreePropertyKind::QueryOutput,
                                                 output);
            }
            authored.properties.emplace_back(MakeIdentity<BehaviorTreePropertyId>(2), "Output", BehaviorTreePropertyKind::QueryOutput,
                                             output);
            ExpectError(DecisionQueryTask::BindAuthored(authored, plan, registry, *tree, fixture.host),
                        AIErrors::EnvironmentQuerySchemaInvalid);
            CHECK(fixture.host.admissions == 0);
        }

        TEST_CASE("EQS admission revoked by its owner releases the query without publishing a running task", "[unit][ai][eqs][task]") {
            QueryTaskFixture fixture;
            const auto tree = fixture.BuildTree(BlackboardValueKind::WorldCoordinate);
            const auto executor = fixture.Bind(*tree);
            REQUIRE(executor.HasValue());
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            const BehaviorTreeEvaluationContext context{fixture.node, tree->Bindings().BindingsForNode(fixture.node), snapshot.Value(), 4};
            CancellationSource owner;
            fixture.host.revokeAdmission = &owner;
            const AiTaskOperationContext operation{.taskDefinition = fixture.task,
                                                   .task = {fixture.agent.incarnation, {2, 1}},
                                                   .agent = fixture.agent,
                                                   .ownerCancellation = owner.Token()};
            const auto cancelled = executor.Value()->Start(context, operation);
            REQUIRE(cancelled.HasValue());
            CHECK(cancelled.Value() == AiTaskState::Cancelled);
            CHECK(fixture.host.admissions == 1);
            CHECK(fixture.host.probe.generated == 0);

            fixture.host.revokeAdmission = nullptr;
            auto replacement = operation;
            replacement.task.slot.generation++;
            replacement.ownerCancellation = {};
            const auto started = executor.Value()->Start(context, replacement);
            REQUIRE(started.HasValue());
            CHECK(started.Value() == AiTaskState::Running);
            CHECK(fixture.host.admissions == 2);
        }

        TEST_CASE("EQS task inspection suppresses point previews when the task capability expires", "[unit][ai][eqs][task][debug]") {
            QueryTaskFixture fixture;
            fixture.host.debugCapture = {1, true};
            const auto tree = fixture.BuildTree(BlackboardValueKind::WorldCoordinate);
            const auto bound = fixture.Bind(*tree);
            REQUIRE(bound.HasValue());
            auto &executor = *bound.Value();
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            const BehaviorTreeEvaluationContext context{fixture.node, tree->Bindings().BindingsForNode(fixture.node), snapshot.Value(), 4};
            CancellationSource grant;
            const AiTaskOperationContext operation{.taskDefinition = fixture.task,
                                                   .task = {fixture.agent.incarnation, {2, 1}},
                                                   .agent = fixture.agent,
                                                   .capabilityCancellation = grant.Token()};
            REQUIRE(executor.Start(context, operation).Value() == AiTaskState::Running);
            executor.SyncQuery(5);
            AiWorkBudget budget{32};
            executor.AdvanceQuery(5, {budget, budget, budget});
            const QueryFixture source;
            const auto query = source.Plan(source.Registry()).Id();
            const auto current = executor.InspectQuery(query, fixture.scene->View());
            REQUIRE(current);
            REQUIRE(current->candidates.size() == 1);
            REQUIRE(current->candidates.front().point);

            enum class Boundary {
                BeforeRead,
                DuringRead,
                AbortDuringRead
            };
            const auto boundary = GENERATE(Boundary::BeforeRead, Boundary::DuringRead, Boundary::AbortDuringRead);
            if (boundary == Boundary::BeforeRead)
                grant.RequestCancellation();
            bool validated{};
            fixture.host.probe.onCurrent = [&] {
                if (validated)
                    return;
                validated = true;
                CHECK_FALSE(executor.InspectQuery(query, fixture.scene->View()));
                if (boundary == Boundary::AbortDuringRead)
                    executor.Abort(operation, AiTaskCancellationReason::Requested);
                else
                    grant.RequestCancellation();
            };
            CHECK_FALSE(executor.InspectQuery(query, fixture.scene->View()));
            CHECK(validated == (boundary != Boundary::BeforeRead));
            if (boundary == Boundary::AbortDuringRead)
                CHECK(fixture.host.probe.destroyed == 1);
            CHECK_FALSE(executor.ActiveAgent().IsValid());
        }

        TEST_CASE("EQS provider reentry cancels without destroying executing work or publishing the late winner", "[unit][ai][eqs][task]") {
            enum class Boundary {
                Admission,
                AdmissionFailure,
                Advance,
                Poll,
                Commit
            };
            const auto boundary =
                GENERATE(Boundary::Admission, Boundary::AdmissionFailure, Boundary::Advance, Boundary::Poll, Boundary::Commit);
            QueryTaskFixture fixture;
            const auto tree = fixture.BuildTree(BlackboardValueKind::WorldCoordinate);
            auto bound = fixture.Bind(*tree);
            REQUIRE(bound.HasValue());
            auto &executor = *bound.Value();
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            const auto context = [&](const std::uint64_t tick) {
                return BehaviorTreeEvaluationContext{fixture.node, tree->Bindings().BindingsForNode(fixture.node), snapshot.Value(), tick};
            };
            const AiTaskOperationContext operation{.taskDefinition = fixture.task,
                                                   .task = {fixture.agent.incarnation, {2, 1}},
                                                   .agent = fixture.agent};
            auto &probe = fixture.host.probe;
            bool called = false;
            const auto abortInProvider = [&] {
                called = true;
                executor.Abort(operation, AiTaskCancellationReason::Requested);
                CHECK_FALSE(executor.ActiveAgent().IsValid());
                CHECK(probe.destroyed == 0);
            };
            const bool abortOnAdmission = boundary == Boundary::Admission || boundary == Boundary::AdmissionFailure;
            if (abortOnAdmission) {
                fixture.host.onAdmission = [&] {
                    abortInProvider();
                    if (boundary == Boundary::AdmissionFailure)
                        throw std::runtime_error("provider failed after abort");
                };
            }
            const auto start = executor.Start(context(4), operation);
            REQUIRE(start.HasValue());
            if (abortOnAdmission) {
                CHECK(start.Value() == AiTaskState::Cancelled);
            } else {
                REQUIRE(start.Value() == AiTaskState::Running);
                executor.SyncQuery(5);
                if (boundary == Boundary::Advance)
                    probe.onTestStart = abortInProvider;
                AiWorkBudget budget{256};
                executor.AdvanceQuery(5, {budget, budget, budget});
                if (boundary != Boundary::Advance) {
                    executor.SyncQuery(6);
                    executor.AdvanceQuery(6, {budget, budget, budget});
                    std::optional<DecisionQueryPublication> publication;
                    if (boundary == Boundary::Poll)
                        probe.onPoll = abortInProvider;
                    executor.SyncQuery(7, &publication);
                    if (boundary == Boundary::Commit) {
                        REQUIRE(publication.has_value());
                        REQUIRE(executor.Resume(context(7), operation).Value() == AiTaskState::Running);
                        publication.reset();
                        probe.onCurrent = abortInProvider;
                        ExpectError(executor.CommitOutput(8, fixture.scene->View(), *fixture.blackboard, &publication),
                                    AIErrors::EnvironmentQueryContextStale);
                    }
                    CHECK_FALSE(publication.has_value());
                }
            }
            CHECK(called);
            CHECK(probe.destroyed == (boundary == Boundary::AdmissionFailure ? 0 : 1));
            CHECK_FALSE(executor.ActiveAgent().IsValid());
            CHECK(executor.Resume(context(8), operation).Value() == AiTaskState::Cancelled);
            CHECK_FALSE(fixture.blackboard->Snapshot().Value().Read(fixture.output).Value().has_value());
        }

        TEST_CASE("Behavior tree publishes bounded EQS failure evidence when mandatory tests reject every candidate",
                  "[unit][ai][eqs][task]") {
            QueryTaskFixture fixture;
            fixture.host.probe.filter = false;
            fixture.host.probe.nextAvailability = QueryTestAvailability::Incomparable;
            const auto tree = fixture.Start();
            REQUIRE(fixture.Evaluate(*tree, 4) == AiTaskState::Running);
            std::optional<DecisionQueryPublication> observed;
            for (std::uint64_t tick = 5; tick <= 7 && !observed; ++tick) {
                fixture.executor->SyncQuery(tick, &observed);
                if (!observed) {
                    AiWorkBudget budget{64};
                    fixture.executor->AdvanceQuery(tick, {budget, budget, budget});
                }
            }
            REQUIRE(observed);
            CHECK(observed->status == QueryExecutionStatus::Completed);
            CHECK_FALSE(observed->winner);
            CHECK_FALSE(observed->blackboardCommitted);
            REQUIRE(observed->failure);
            CHECK(observed->failure->reason == QueryScoreStatus::Incomparable);
            CHECK(observed->failure->phase == QueryFailurePhase::Scoring);
            CHECK(observed->failure->candidateIndex == 0);
            CHECK(observed->failure->stage == MakeIdentity<QueryStageId>(16));
            CHECK(observed->failure->provider == ExecutionTestProvider());
        }

        TEST_CASE("Behavior tree EQS task awaits owner phases and commits the winner once", "[unit][ai][eqs][task]") {
            const bool protectedOutput = GENERATE(false, true);
            QueryTaskFixture fixture;
            const auto authorization = std::make_shared<BlackboardValueAuthorization>();
            if (protectedOutput)
                fixture.host.outputAuthorization = authorization;
            auto tree = fixture.Start();
            REQUIRE(fixture.Evaluate(*tree, 4) == AiTaskState::Running);
            CHECK(fixture.host.probe.generated == 0);
            for (std::uint64_t tick = 5; tick <= 6; ++tick) {
                fixture.executor->SyncQuery(tick);
                REQUIRE(fixture.Evaluate(*tree, tick) == AiTaskState::Running);
                AiWorkBudget budget{64};
                fixture.executor->AdvanceQuery(tick, {budget, budget, budget});
            }
            std::optional<DecisionQueryPublication> observed;
            fixture.executor->SyncQuery(7, &observed);
            REQUIRE(observed);
            CHECK(observed->winner.has_value() == !protectedOutput);
            CHECK_FALSE(observed->blackboardCommitted);
            REQUIRE(fixture.Evaluate(*tree, 7) == AiTaskState::Running);
            const auto view = fixture.scene->View();
            CHECK_FALSE(fixture.executor->CommitOutput(7, view, *fixture.blackboard).Value());
            std::optional<DecisionQueryPublication> committed;
            REQUIRE(fixture.executor->CommitOutput(8, view, *fixture.blackboard, &committed).Value());
            REQUIRE(committed);
            CHECK(committed->winner.has_value() == !protectedOutput);
            CHECK(committed->blackboardCommitted);
            REQUIRE(fixture.Evaluate(*tree, 8) == AiTaskState::Succeeded);
            CHECK_FALSE(fixture.executor->CommitOutput(9, view, *fixture.blackboard).Value());
            const auto snapshot = fixture.blackboard->Snapshot();
            REQUIRE(snapshot.HasValue());
            const auto value = snapshot.Value().Read(fixture.output);
            REQUIRE(value.HasValue());
            REQUIRE(value.Value().has_value());
            CHECK(std::get<Math::WorldCoordinate64>(std::get<BlackboardScalarValue>(*value.Value())).Millimeters()[0] == 2);
            if (protectedOutput) {
                authorization->Revoke();
                ExpectError(snapshot.Value().Read(fixture.output), AIErrors::BlackboardInstanceStale);
            }
        }

        TEST_CASE("A rejected EQS destination write terminates only the owning task and is never retried", "[unit][ai][eqs][task]") {
            QueryTaskFixture fixture;
            auto tree = fixture.Start();
            REQUIRE(fixture.Evaluate(*tree, 4) == AiTaskState::Running);
            for (std::uint64_t tick = 5; tick <= 6; ++tick) {
                fixture.executor->SyncQuery(tick);
                REQUIRE(fixture.Evaluate(*tree, tick) == AiTaskState::Running);
                AiWorkBudget budget{64};
                fixture.executor->AdvanceQuery(tick, {budget, budget, budget});
            }
            fixture.executor->SyncQuery(7);
            REQUIRE(fixture.Evaluate(*tree, 7) == AiTaskState::Running);

            struct PublicationProbe {
                QueryTaskFixture &fixture;
                bool rejectedWithoutFailingSync{};
            };

            PublicationProbe probe{fixture};
            const BlackboardObserverCallback publishQuery = [](auto *context, const BlackboardNotificationBatch &) noexcept {
                auto &observed = *static_cast<PublicationProbe *>(context);
                auto &owner = observed.fixture;
                const auto sync = owner.executor->CommitOutput(8, owner.scene->View(), *owner.blackboard);
                observed.rejectedWithoutFailingSync = sync.HasValue() && !sync.Value();
            };
            const auto registered = fixture.blackboard->RegisterObserverAtBlackboardSync(
                {fixture.agent, {fixture.agent.incarnation, {1, 1}}, fixture.unrelated, publishQuery, &probe});
            REQUIRE(registered.HasValue());
            auto batch = fixture.blackboard->BeginWriteBatch().Value();
            REQUIRE(batch.Stage({fixture.unrelated, BlackboardValue{BlackboardScalarValue{true}}}).HasValue());
            REQUIRE(fixture.blackboard->CommitAtBlackboardSync(std::move(batch)).HasValue());
            REQUIRE(probe.rejectedWithoutFailingSync);
            CHECK_FALSE(fixture.executor->CommitOutput(8, fixture.scene->View(), *fixture.blackboard).Value());
            REQUIRE(fixture.Evaluate(*tree, 8) == AiTaskState::Failed);
            const auto terminal = tree->TaskResult(fixture.node);
            REQUIRE(terminal.HasValue());
            REQUIRE(terminal.Value());
            REQUIRE(terminal.Value()->failure);
            CHECK(terminal.Value()->failure->cause.code.Value() == AIErrors::BlackboardReentrantMutation.code.Value());
            CHECK_FALSE(fixture.executor->ActiveAgent().IsValid());
            const auto snapshot = fixture.blackboard->Snapshot().Value();
            CHECK_FALSE(snapshot.Read(fixture.output).Value().has_value());
            CHECK(snapshot.Read(fixture.unrelated).Value() == std::optional{BlackboardValue{BlackboardScalarValue{true}}});
        }

        TEST_CASE("EQS native admission refuses a registry that declares actor output for a point lattice", "[unit][ai][eqs][task]") {
            const auto builtin = CaptureBuiltinQuerySchema();
            REQUIRE(builtin.HasValue());
            const auto lattice = CreateBuiltinLatticeQuery(MakeIdentity<QueryId>(20), MakeIdentity<QueryStageId>(21),
                                                           MakeIdentity<QueryResultSchemaId>(22), "Native points", {1000, 1}, 9);
            REQUIRE(lattice.HasValue());
            const auto *item = builtin.Value().Find(lattice.Value().ResultSchema().itemType);
            const auto *generator = builtin.Value().Find(lattice.Value().Stages().front().generator);
            REQUIRE(item);
            REQUIRE(generator);
            auto actor = *item;
            actor.kind = QueryItemKind::Actor;
            const auto registrations = BuiltinQueryContextDescriptors();
            const auto registry = QuerySchemaRegistry::Capture({std::span{&actor, 1}, registrations, std::span{generator, 1}, {}});
            REQUIRE(registry.HasValue());
            const auto plan = EnvironmentQueryPlan::Compile(lattice.Value(), registry.Value());
            REQUIRE(plan.HasValue());
            const auto providers = QueryContextProviderRegistry::Capture({}, registry.Value());
            REQUIRE(providers.HasValue());
            const auto scene = MakeScene();
            const auto view = scene->View();
            QueryContextCapture capture;
            const auto contexts = capture.Capture(plan.Value(), registry.Value(), providers.Value(), view, Source(view));
            REQUIRE(contexts.HasValue());
            ExpectError(AdmitBuiltinPointQuery(plan.Value(), registry.Value(), view,
                                               {{MakeIdentity<AiRuntimeIncarnation>(7), {1, 1}}, contexts.Value()},
                                               {.submittedTick = 4, .deadlineTick = 8, .maximumCandidates = 9, .bestCount = 1}),
                        AIErrors::EnvironmentQueryDescriptorUnavailable);
        }

        /** @brief Reads an exact checked-in guard learning asset. */
        std::vector<std::uint8_t> ReadGuardSample(const std::filesystem::path &filename) {
            const auto asset = std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "examples/gameplay-ai/Assets" / filename;
            std::ifstream input{asset, std::ios::binary};
            REQUIRE(input.is_open());
            return {std::istreambuf_iterator<char>{input}, std::istreambuf_iterator<char>{}};
        }

        /** @brief Cooks the authored patrol sample against the engine's installed query descriptors. */
        EnvironmentQueryPlan LoadPatrolQuery(const QuerySchemaRegistry &registry) {
            const auto authored = EnvironmentQuerySourceCodec::Decode(ReadGuardSample("PatrolPoints.horo_eqs"));
            REQUIRE(authored.HasValue());
            const auto cooked = EnvironmentQueryCookedCodec::Encode(authored.Value(), registry);
            REQUIRE(cooked.HasValue());
            auto compiled = EnvironmentQueryCookedCodec::Decode(cooked.Value(), registry);
            REQUIRE(compiled.HasValue());
            return std::move(compiled).Value();
        }

        /** @brief Cooks the checked-in patrol tree with the sample's actual generated node contract. */
        std::shared_ptr<const CookedDecisionPlan> LoadPatrolTree(const std::shared_ptr<const BlackboardSchema> &schema) {
            const auto registration = HoroGeneratedDecisionNode_ChoosePatrolPoint();
            const auto providers = DecisionNodeGeneration::Capture(std::span{&registration, 1}, std::make_shared<std::atomic_bool>(true));
            REQUIRE(providers.HasValue());
            DecisionGraphAssetId root;
            const auto source = DecisionPlanCodec::DecodeSource(ReadGuardSample("ChoosePatrolPoint.horo_bt"), root);
            REQUIRE(source.HasValue());
            const auto compiled = DecisionGraphCompiler::Compile(root, source.Value(), {.nodes = providers.Value(), .schemas = {schema}});
            REQUIRE(compiled.HasValue());
            REQUIRE(compiled.Value().plan);
            return compiled.Value().plan;
        }

        TEST_CASE("Behavior tree EQS commits the real native lattice winner to its typed output", "[unit][ai][eqs][task]") {
            QueryTaskFixture fixture;
            fixture.output = MakeIdentity<BlackboardKeyId>(2);
            fixture.unrelated = MakeIdentity<BlackboardKeyId>(1);
            const auto guard = BlackboardSchemaSourceCodec::Decode(ReadGuardSample("Guard.horo_bb"));
            REQUIRE(guard.HasValue());
            CHECK(guard.Value().schema.Identity() == MakeIdentity<BlackboardSchemaId>(83003));
            CHECK(guard.Value().schema.Version() == 1);
            REQUIRE(guard.Value().schema.Keys().size() == 1);
            CHECK(guard.Value().schema.Keys().front().key == fixture.unrelated);

            const auto source = ReadGuardSample("GuardPatrol.horo_bb");
            auto authored = BlackboardSchemaSourceCodec::Decode(source);
            REQUIRE(authored.HasValue());
            CHECK(authored.Value().schema.Identity() == MakeIdentity<BlackboardSchemaId>(83015));
            CHECK(authored.Value().schema.Version() == 1);
            const auto canonical = BlackboardSchemaSourceCodec::Encode(authored.Value().schema, authored.Value().rows);
            REQUIRE(canonical.HasValue());
            CHECK(canonical.Value() == source);
            const auto schema = std::make_shared<const BlackboardSchema>(std::move(authored).Value().schema);
            auto registry = CaptureBuiltinQuerySchema();
            REQUIRE(registry.HasValue());
            auto plan = LoadPatrolQuery(registry.Value());
            fixture.host.native.emplace(std::move(plan), std::move(registry).Value());

            const auto patrol = LoadPatrolTree(schema);
            REQUIRE(patrol->Graphs().size() == 1);
            const auto &graph = patrol->Graphs().front();
            REQUIRE(graph.providerProperties.size() == 1);
            const auto *execution = std::get_if<std::shared_ptr<const BehaviorTreeExecutionPlan>>(&graph.execution);
            REQUIRE(execution);
            const auto &query = *fixture.host.native;
            auto bound =
                DecisionQueryTask::BindAuthored(graph.providerProperties.front(), query.plan, query.registry, **execution, fixture.host);
            REQUIRE(bound.HasValue());
            fixture.CreateBlackboard(schema);
            CHECK_FALSE(fixture.blackboard->Snapshot().Value().Read(fixture.output).Value());
            const auto tree = fixture.Activate(*execution, std::move(bound).Value());
            REQUIRE(fixture.Evaluate(*tree, 4) == AiTaskState::Running);
            const auto view = fixture.scene->View();
            SECTION("a retired Scene revision cannot write output") {
                Runtime::SceneCommandBuffer commands;
                REQUIRE(commands.Create({}).IsValid());
                REQUIRE(fixture.scene->Commit(std::move(commands)).HasValue());
                fixture.executor->SyncQuery(5);
                REQUIRE(fixture.Evaluate(*tree, 5) == AiTaskState::Cancelled);
                const auto value = fixture.blackboard->Snapshot().Value().Read(fixture.output);
                REQUIRE(value.HasValue());
                CHECK_FALSE(value.Value().has_value());
            }
            SECTION("the first complete winner reaches the declared destination") {
                bool committed = false;
                for (std::uint64_t tick = 5; tick < 34; ++tick) {
                    fixture.executor->SyncQuery(tick);
                    const auto output = fixture.executor->CommitOutput(tick, view, *fixture.blackboard);
                    REQUIRE(output.HasValue());
                    if (output.Value()) {
                        CHECK(fixture.Evaluate(*tree, tick) == AiTaskState::Succeeded);
                        committed = true;
                        break;
                    }
                    REQUIRE(fixture.Evaluate(*tree, tick) == AiTaskState::Running);
                    AiWorkBudget budget{128};
                    fixture.executor->AdvanceQuery(tick, {budget, budget, budget});
                }
                REQUIRE(committed);
                const auto value = fixture.blackboard->Snapshot().Value().Read(fixture.output);
                REQUIRE(value.HasValue());
                REQUIRE(value.Value().has_value());
                CHECK(std::get<Math::WorldCoordinate64>(std::get<BlackboardScalarValue>(*value.Value())) ==
                      Math::WorldCoordinate64::FromMillimeters(200, 0, 0));
                CHECK(fixture.blackboard->Snapshot().Value().Read(fixture.unrelated).Value() ==
                      std::optional{BlackboardValue{BlackboardScalarValue{false}}});
            }
            SECTION("a different Scene owner with the same runtime ID cannot write output") {
                const auto foreign = MakeScene(view.RuntimeId().value);
                const auto destination = foreign->View();
                REQUIRE(destination.IsCurrent());
                REQUIRE(destination.RuntimeId() == view.RuntimeId());
                REQUIRE(destination.StructuralRevision() == view.StructuralRevision());
                REQUIRE_FALSE(destination.SameIncarnation(view));
                std::optional<DecisionQueryPublication> published;
                for (std::uint64_t tick = 5; tick < 34; ++tick) {
                    fixture.executor->SyncQuery(tick, &published);
                    REQUIRE(fixture.Evaluate(*tree, tick) == AiTaskState::Running);
                    if (published)
                        break;
                    AiWorkBudget budget{128};
                    fixture.executor->AdvanceQuery(tick, {budget, budget, budget});
                }
                REQUIRE(published);
                REQUIRE(published->status == QueryExecutionStatus::Completed);
                REQUIRE(published->winner);
                const auto outputTick = published->publicationTick + 1;
                ExpectError(fixture.executor->CommitOutput(outputTick, destination, *fixture.blackboard),
                            AIErrors::EnvironmentQueryContextStale);
                CHECK_FALSE(fixture.executor->CommitOutput(outputTick, view, *fixture.blackboard).Value());
                CHECK_FALSE(fixture.blackboard->Snapshot().Value().Read(fixture.output).Value());
            }
        }

        TEST_CASE("Behavior tree EQS revalidates the exact winning actor at BlackboardSync", "[unit][ai][eqs][task]") {
            QueryTaskFixture fixture;
            const auto actor = *fixture.scene->View().Find({2});
            fixture.host.probe.actor = actor;
            auto tree = fixture.Start(BlackboardValueKind::EntityReference);
            REQUIRE(fixture.Evaluate(*tree, 4) == AiTaskState::Running);
            fixture.executor->SyncQuery(5);
            AiWorkBudget budget{64};
            fixture.executor->AdvanceQuery(5, {budget, budget, budget});
            fixture.executor->SyncQuery(6);
            REQUIRE(fixture.Evaluate(*tree, 6) == AiTaskState::Running);
            SECTION("current actor is written") {
                REQUIRE(fixture.executor->CommitOutput(7, fixture.scene->View(), *fixture.blackboard).Value());
                REQUIRE(fixture.Evaluate(*tree, 7) == AiTaskState::Succeeded);
                const auto value = fixture.blackboard->Snapshot().Value().Read(fixture.output);
                REQUIRE(value.HasValue());
                REQUIRE(value.Value().has_value());
                CHECK(std::get<BlackboardStoredEntityReference>(std::get<BlackboardScalarValue>(*value.Value())) ==
                      BlackboardStoredEntityReference{actor.runtime.value, actor.entity.index, actor.entity.generation});
            }
            SECTION("retired actor is rejected") {
                Runtime::SceneCommandBuffer destroy;
                destroy.Destroy(actor);
                REQUIRE(fixture.scene->Commit(destroy).HasValue());
                ExpectError(fixture.executor->CommitOutput(7, fixture.scene->View(), *fixture.blackboard),
                            AIErrors::EnvironmentQueryContextStale);
                CHECK_FALSE(fixture.blackboard->Snapshot().Value().Read(fixture.output).Value());
            }
            SECTION("abort wins after result publication and before BlackboardSync") {
                REQUIRE(tree->AbortSubtree(fixture.node).HasValue());
                CHECK_FALSE(fixture.executor->CommitOutput(7, fixture.scene->View(), *fixture.blackboard).Value());
                REQUIRE(fixture.Evaluate(*tree, 7) == AiTaskState::Cancelled);
            }
        }

        TEST_CASE("Behavior tree EQS abort and deadline retire work before any late output", "[unit][ai][eqs][task]") {
            QueryTaskFixture fixture;
            fixture.host.probe.ready = false;
            auto tree = fixture.Start();
            REQUIRE(fixture.Evaluate(*tree, 4) == AiTaskState::Running);
            fixture.executor->SyncQuery(5);
            AiWorkBudget budget{64};
            fixture.executor->AdvanceQuery(5, {budget, budget, budget});
            REQUIRE(fixture.host.probe.attempts == 1);
            SECTION("explicit subtree abort") {
                REQUIRE(tree->AbortSubtree(fixture.node).HasValue());
                REQUIRE(fixture.Evaluate(*tree, 6) == AiTaskState::Cancelled);
            }
            SECTION("query reaches its admitted deadline") {
                for (std::uint64_t tick = 6; tick < 8; ++tick) {
                    fixture.executor->SyncQuery(tick);
                    REQUIRE(fixture.Evaluate(*tree, tick) == AiTaskState::Running);
                }
                fixture.executor->SyncQuery(8);
                REQUIRE(fixture.Evaluate(*tree, 8) == AiTaskState::Cancelled);
            }
            fixture.host.probe.ready = true;
            fixture.executor->SyncQuery(9);
            CHECK(fixture.host.probe.cancelled == 1);
            CHECK_FALSE(fixture.executor->CommitOutput(9, fixture.scene->View(), *fixture.blackboard).Value());
            CHECK_FALSE(fixture.blackboard->Snapshot().Value().Read(fixture.output).Value());
        }

        TEST_CASE("EQS retires provider work within the owner phase that revokes its agent", "[unit][ai][eqs][task]") {
            QueryTaskFixture fixture;
            CancellationSource owner;
            fixture.host.probe.ready = false;
            auto tree = fixture.Start(BlackboardValueKind::WorldCoordinate, owner.Token());
            REQUIRE(fixture.Evaluate(*tree, 4) == AiTaskState::Running);
            fixture.executor->SyncQuery(5);
            AiWorkBudget budget{64};
            SECTION("revocation during provider start") {
                fixture.host.probe.revokeOnStart = &owner;
                fixture.executor->AdvanceQuery(5, {budget, budget, budget});
            }
            SECTION("revocation during provider polling") {
                fixture.executor->AdvanceQuery(5, {budget, budget, budget});
                REQUIRE(fixture.host.probe.cancelled == 0);
                fixture.host.probe.revokeOnPoll = &owner;
                fixture.executor->SyncQuery(6);
            }
            REQUIRE(owner.Token().IsCancellationRequested());
            CHECK(fixture.host.probe.attempts == 1);
            CHECK(fixture.host.probe.cancelled == 1);
            REQUIRE(fixture.Evaluate(*tree, 6) == AiTaskState::Cancelled);
            CHECK_FALSE(fixture.executor->CommitOutput(7, fixture.scene->View(), *fixture.blackboard).Value());
            CHECK(fixture.host.probe.cancelled == 1);
        }

        void RunPointQuery(QueryExecution &execution, std::uint64_t first) {
            for (std::uint64_t tick = first; tick < first + 39 && !execution.Published(); ++tick) {
                if (!execution.Sync(tick)) {
                    AiWorkBudget query{128}, owner{128}, global{128};
                    execution.Advance(tick, {query, owner, global});
                }
            }
        }

        TEST_CASE("EQS authored points cook and publish through the native owner in stable order", "[unit][ai][eqs][generator]") {
            const std::array points{Math::WorldCoordinate64::FromMillimeters(5000, 20, 0),
                                    Math::WorldCoordinate64::FromMillimeters(1000, 20, 0),
                                    Math::WorldCoordinate64::FromMillimeters(-500, 20, 0)};
            const auto registry = CaptureBuiltinQuerySchema().Value();
            const auto query = MakeIdentity<QueryId>(201);
            const auto stage = MakeIdentity<QueryStageId>(202);
            const auto result = MakeIdentity<QueryResultSchemaId>(203);
            auto authored = CreateBuiltinAuthoredPointQuery(query, stage, result, "Authored cover points", points, 3);
            REQUIRE(authored.HasValue());
            std::size_t first = 0;
            std::size_t best = points.size();
            std::optional<std::uint32_t> minimumScore;
            std::optional<std::uint32_t> maximumScore;
            SECTION("equal scores retain authored order") {}
            SECTION("a distance stage can rank the same points") {
                authored = AddBuiltinPointDistanceTest(authored.Value(), MakeIdentity<QueryStageId>(204), {6000, true});
                REQUIRE(authored.HasValue());
                first = 2;
            }
            SECTION("a cooked Smoothstep stage can prefer farther points within its filter radius") {
                const QueryPointDistanceTest distance{.radiusMillimeters = 6000,
                                                      .preferNearer = true,
                                                      .response = {QueryScoreCurve::SmoothStep, QueryScoreDirection::Higher}};
                authored = AddBuiltinPointDistanceTest(authored.Value(), MakeIdentity<QueryStageId>(204), distance);
                REQUIRE(authored.HasValue());
                minimumScore = 925000;
                maximumScore = 927000;
            }
            SECTION("a cooked threshold returns best N in authored order across equal scores") {
                const QueryPointDistanceTest distance{.radiusMillimeters = 6000,
                                                      .preferNearer = true,
                                                      .response = {QueryScoreCurve::Threshold, QueryScoreDirection::Higher, 0.14}};
                authored = AddBuiltinPointDistanceTest(authored.Value(), MakeIdentity<QueryStageId>(204), distance);
                REQUIRE(authored.HasValue());
                best = 2;
                minimumScore = QueryScoringPlan::ScoreKeyScale;
                maximumScore = QueryScoringPlan::ScoreKeyScale;
            }
            const auto cooked = EnvironmentQueryCookedCodec::Encode(authored.Value(), registry);
            REQUIRE(cooked.HasValue());
            const auto plan = EnvironmentQueryCookedCodec::Decode(cooked.Value(), registry);
            REQUIRE(plan.HasValue());
            const auto *generator = registry.Find(plan.Value().Stages().front().generator);
            REQUIRE(generator);
            const auto providers = QueryContextProviderRegistry::Capture({}, registry).Value();
            const auto scene = MakeScene();
            const auto view = scene->View();
            auto source = Source(view);
            source.querierLocation = Math::WorldCoordinate64{};
            QueryContextCapture capture;
            const auto contexts = capture.Capture(plan.Value(), registry, providers, view, source);
            REQUIRE(contexts.HasValue());
            std::array<QueryGeneratedItem, points.size()> destination;
            const auto original = destination;
            QueryGeneratorOutput output{{stage, generator->id, generator->origin.provider, contexts.Value()->Revision()}, 2, destination};
            ExpectError(GenerateBuiltinQueryCandidates(plan.Value(), *contexts.Value(), output), AIErrors::EnvironmentQueryLimitExceeded);
            CHECK(destination == original);
            output.maximumItems = destination.size();
            REQUIRE(GenerateBuiltinQueryCandidates(plan.Value(), *contexts.Value(), output).Value().itemCount == points.size());
            for (std::size_t index = 0; index < points.size(); ++index)
                CHECK(destination[index] == QueryGeneratedItem{points[index]});
            ++output.provenance.revision;
            ExpectError(GenerateBuiltinQueryCandidates(plan.Value(), *contexts.Value(), output), AIErrors::EnvironmentQueryContextStale);

            const AgentHandle agent{AiRuntimeIncarnation::Create(7).Value(), {1, 1}};
            QueryExecutionSettings settings{.submittedTick = 4, .deadlineTick = 44, .bestCount = best};
            ExpectError(AdmitBuiltinPointQuery(plan.Value(), registry, view, {agent, contexts.Value()}, settings),
                        AIErrors::EnvironmentQueryLimitExceeded);
            settings.maximumCandidates = EnvironmentQuerySchemaLimits::MaximumResults + 1;
            ExpectError(AdmitBuiltinPointQuery(plan.Value(), registry, view, {agent, contexts.Value()}, settings),
                        AIErrors::EnvironmentQueryLimitExceeded);
            settings.maximumCandidates = EnvironmentQuerySchemaLimits::MaximumResults;
            const auto withdrawn = std::make_shared<BlackboardValueAuthorization>();
            withdrawn->Revoke();
            ExpectError(AdmitBuiltinPointQuery(plan.Value(), registry, view, {agent, contexts.Value(), {}, withdrawn}, settings),
                        AIErrors::EnvironmentQueryContextStale);
            auto execution = AdmitBuiltinPointQuery(plan.Value(), registry, view, {agent, contexts.Value()}, settings);
            REQUIRE(execution.HasValue());
            RunPointQuery(*execution.Value(), 5);
            const auto *published = execution.Value()->Published();
            REQUIRE(published);
            REQUIRE(published->status == QueryExecutionStatus::Completed);
            CHECK(published->generator.stage == stage);
            CHECK(published->generator.generator == generator->id);
            CHECK(published->generator.provider == generator->origin.provider);
            CHECK(published->generator.revision == contexts.Value()->Revision());
            CHECK(published->generated == points.size());
            CHECK(published->invalidCoordinates == 0);
            REQUIRE(published->winners.size() == best);
            CHECK(published->winners.front().item == QueryGeneratedItem{points[first]});
            if (minimumScore) {
                CHECK(published->winners.front().score.scoreKey >= *minimumScore);
                CHECK(published->winners.front().score.scoreKey <= *maximumScore);
            }
            if (best == 2) {
                CHECK(published->winners[1].item == QueryGeneratedItem{points[1]});
                CHECK(published->winners[1].score.scoreKey == QueryScoringPlan::ScoreKeyScale);
            }
        }

        TEST_CASE("Adaptive native EQS republishes a matching shortlist before spending provider work", "[unit][ai][eqs][cache]") {
            const auto scene = MakeScene();
            const auto view = scene->View();
            const auto registry = CaptureBuiltinQuerySchema().Value();
            const auto plan = LoadPatrolQuery(registry);
            const auto providers = QueryContextProviderRegistry::Capture({}, registry).Value();
            auto created = QueryResultCache::Create(view, {2, 32768, 4});
            REQUIRE(created.HasValue());
            const auto cache = std::make_shared<QueryResultCache>(std::move(created).Value());
            Sha256Digest artifact{};
            artifact.bytes[0] = 1;
            const AgentHandle agent{AiRuntimeIncarnation::Create(7).Value(), {1, 1}};
            const AgentHandle peer{agent.incarnation, {2, 1}};
            auto requester = agent;
            auto admit = [&](std::uint64_t tick, std::int64_t x, const BuiltinPointQueryReuse &reuse, const std::size_t candidates = 9,
                             CancellationToken cancellation = {}, QueryDebugCaptureSettings debug = {}) {
                auto source = Source(view);
                source.executionRevision = tick;
                source.querierLocation = Math::WorldCoordinate64::FromMillimeters(x, 0, 0);
                QueryContextCapture capture;
                auto contexts = capture.Capture(plan, registry, providers, view, source);
                REQUIRE(contexts.HasValue());
                auto execution = AdmitBuiltinPointQuery(plan, registry, view, {requester, contexts.Value(), std::move(cancellation)},
                                                        {.submittedTick = tick,
                                                         .deadlineTick = tick + 40,
                                                         .maximumCandidates = candidates,
                                                         .bestCount = 1,
                                                         .debugCapture = debug},
                                                        reuse);
                REQUIRE(execution.HasValue());
                return std::move(execution).Value();
            };
            auto original = admit(4, 1200, {cache, artifact});
            requester = peer;
            auto waiting = admit(4, 1200, {cache, artifact});
            REQUIRE_FALSE(waiting->Sync(5));
            AiWorkBudget empty{0};
            waiting->Advance(5, {empty, empty, empty});
            CHECK_FALSE(waiting->Published());

            RunPointQuery(*original, 5);
            const auto *published = original->Published();
            REQUIRE(published);
            REQUIRE(published->status == QueryExecutionStatus::Completed);
            REQUIRE(published->winners.size() == 1);
            const auto tick = published->publicationTick;
            REQUIRE(waiting->Sync(tick));
            const auto *shared = waiting->Published();
            REQUIRE(shared);
            CHECK(shared->agent == peer);
            CHECK(shared->sourceContext.lock() != published->sourceContext.lock());
            CHECK(shared->status == QueryExecutionStatus::Completed);
            CHECK(shared->publicationTick == tick);
            REQUIRE(shared->winners.size() == 1);
            CHECK(shared->winners.front().item == published->winners.front().item);

            requester = agent;
            auto hit = admit(tick, 1200, {cache, artifact});
            REQUIRE(hit->Sync(tick + 1));
            const auto *reused = hit->Published();
            REQUIRE(reused);
            CHECK(reused->mode == QueryExecutionMode::AdaptiveRealtime);
            CHECK(reused->status == QueryExecutionStatus::Completed);
            CHECK(reused->publicationTick == tick + 1);
            CHECK(reused->contextRevision == tick);
            CHECK(reused->generator.revision == tick);
            CHECK(reused->evaluated == published->evaluated);
            REQUIRE(reused->winners.size() == 1);
            CHECK(reused->winners.front().item == published->winners.front().item);

            auto moved = admit(tick, 1300, {cache, artifact});
            CHECK_FALSE(moved->Sync(tick + 1));
            auto resized = admit(tick, 1200, {cache, artifact}, 10);
            CHECK_FALSE(resized->Sync(tick + 1));
            auto otherArtifact = artifact;
            otherArtifact.bytes[0] = 2;
            auto recooked = admit(tick, 1200, {cache, otherArtifact});
            CHECK_FALSE(recooked->Sync(tick + 1));
            auto preview = admit(tick, 1200, {cache, artifact}, 9, {}, {.maximumSamples = 1});
            CHECK_FALSE(preview->Sync(tick + 1));
            auto passive = admit(tick, 1200, {cache, artifact, true}, 9, {}, {.maximumSamples = 1, .includeWorldPoints = true});
            REQUIRE(passive->Sync(tick + 1));
            const auto reusedInspection = passive->ReadDebugSnapshot(view);
            REQUIRE(reusedInspection);
            CHECK(reusedInspection->reusedCachedResult);
            CHECK(reusedInspection->terminalStatus == QueryExecutionStatus::Completed);
            CHECK(reusedInspection->generated == published->generated);
            CHECK(reusedInspection->evaluated == published->evaluated);
            CHECK(reusedInspection->winnerCount == published->winners.size());
            CHECK(reusedInspection->outcomeCounts == QueryDebugSnapshot{}.outcomeCounts);
            REQUIRE(reusedInspection->winners.size() == 1);
            CHECK(reusedInspection->winners.front().itemIndex == published->winners.front().score.itemIndex);
            CHECK(reusedInspection->winners.front().scoreKey == published->winners.front().score.scoreKey);
            CHECK(reusedInspection->candidates.empty());
            CHECK(reusedInspection->stages.empty());
            auto deterministic = admit(tick, 1200, {});
            CHECK_FALSE(deterministic->Sync(tick + 1));
            auto expired = admit(tick + 3, 1200, {cache, artifact});
            CHECK_FALSE(expired->Sync(tick + 4));
            CancellationSource cancelled;
            auto retired = admit(tick, 1200, {cache, artifact}, 9, cancelled.Token());
            cancelled.RequestCancellation();
            REQUIRE(retired->Sync(tick + 1));
            CHECK(retired->Published()->status == QueryExecutionStatus::Cancelled);

            auto incompatible = *published;
            SECTION("retained result names another generator") {
                incompatible.generator.generator = MakeIdentity<QueryGeneratorId>(998);
            }
            SECTION("retained result exceeds candidate capacity") {
                incompatible.generated = 10;
                incompatible.evaluated = 10;
            }
            SECTION("retained result exceeds the shortlist count") {
                REQUIRE(incompatible.evaluated >= 2);
                incompatible.winners.push_back(incompatible.winners.front());
                incompatible.winners.back().score.itemIndex = incompatible.winners.front().score.itemIndex == 0 ? 1 : 0;
            }
            SECTION("explicit invalidation isolates pending readers and writers from the new cache generation") {
                auto writer = admit(tick, 1500, {cache, artifact});
                auto reader = admit(tick, 1500, {cache, artifact});
                REQUIRE_FALSE(writer->Sync(tick + 1));
                AiWorkBudget work{512};
                writer->Advance(tick + 1, {work, work, work});
                REQUIRE_FALSE(writer->Published());
                cache->Clear();
                RunPointQuery(*writer, tick + 2);
                REQUIRE(writer->Published());
                REQUIRE(writer->Published()->status == QueryExecutionStatus::Completed);
                const auto completed = writer->Published()->publicationTick;

                auto fresh = admit(completed, 1500, {cache, artifact});
                REQUIRE_FALSE(fresh->Sync(completed + 1));
                RunPointQuery(*fresh, completed + 1);
                REQUIRE(fresh->Published());
                REQUIRE(fresh->Published()->status == QueryExecutionStatus::Completed);
                const auto ready = fresh->Published()->publicationTick;
                auto current = admit(ready, 1500, {cache, artifact});
                REQUIRE(current->Sync(ready + 1));
                CHECK_FALSE(reader->Sync(ready + 1));
                RunPointQuery(*reader, ready + 1);
                REQUIRE(reader->Published());
                CHECK(reader->Published()->status == QueryExecutionStatus::Completed);
                return;
            }
            // Version 1 key for a request with nine candidates and one winner.
            const std::array canonical{std::byte{1}, std::byte{0}, std::byte{9}, std::byte{0}, std::byte{1}};
            const QueryCacheKey key{plan.Id(), artifact, canonical, {}, true, true};
            const QueryExecutionInputs originalInputs{agent, published->sourceContext.lock()};
            ExecutionProbe probe;
            const ExecutionSource provider(probe);
            REQUIRE(cache->Store(view, originalInputs, provider, key, incompatible, tick).Value());
            auto miss = admit(tick, 1200, {cache, artifact});
            REQUIRE_FALSE(miss->Sync(tick + 1));
            RunPointQuery(*miss, tick + 1);
            REQUIRE(miss->Published());
            CHECK(miss->Published()->status == QueryExecutionStatus::Completed);
            CHECK(miss->Published()->winners.size() == 1);
            CHECK(miss->Published()->generator.generator == published->generator.generator);
        }

        TEST_CASE("Adaptive native EQS keeps lease-bearing queries out of its result cache", "[unit][ai][eqs][cache]") {
            const auto scene = MakeScene();
            const auto view = scene->View();
            const auto registry = CaptureBuiltinQuerySchema().Value();
            const auto plan = LoadPatrolQuery(registry);
            const auto providers = QueryContextProviderRegistry::Capture({}, registry).Value();
            auto created = QueryResultCache::Create(view, {4, 32768, 40});
            REQUIRE(created.HasValue());
            const auto cache = std::make_shared<QueryResultCache>(std::move(created).Value());
            Sha256Digest artifact{};
            artifact.bytes[0] = 1;
            const AgentHandle agent{AiRuntimeIncarnation::Create(7).Value(), {1, 1}};
            const auto permission = std::make_shared<BlackboardValueAuthorization>();
            const auto admit = [&](const std::uint64_t tick, std::shared_ptr<const BlackboardValueAuthorization> authorization) {
                auto source = Source(view);
                source.executionRevision = tick;
                source.querierLocation = Math::WorldCoordinate64::FromMillimeters(1200, 0, 0);
                QueryContextCapture capture;
                const auto contexts = capture.Capture(plan, registry, providers, view, source);
                REQUIRE(contexts.HasValue());
                auto execution =
                    AdmitBuiltinPointQuery(plan, registry, view, {agent, contexts.Value(), {}, std::move(authorization)},
                                           {.submittedTick = tick, .deadlineTick = tick + 40, .maximumCandidates = 9, .bestCount = 1},
                                           {cache, artifact});
                REQUIRE(execution.HasValue());
                return std::move(execution).Value();
            };
            const bool protectedFirst = GENERATE(true, false);
            auto first = admit(4, protectedFirst ? permission : nullptr);
            RunPointQuery(*first, 5);
            const auto *completed = first->Published();
            REQUIRE(completed);
            REQUIRE(completed->status == QueryExecutionStatus::Completed);
            REQUIRE(completed->winners.size() == 1);
            CHECK(completed->requiresOutputAuthorization == protectedFirst);
            const auto tick = completed->publicationTick;

            const std::array canonical{std::byte{1}};
            const QueryCacheKey key{plan.Id(), artifact, canonical, {}, true};
            const QueryExecutionInputs publicInput{agent, completed->sourceContext.lock()};
            REQUIRE(publicInput.contexts);
            auto protectedInput = publicInput;
            protectedInput.outputAuthorization = permission;
            ExecutionProbe probe;
            const ExecutionSource provider(probe);
            if (protectedFirst) {
                CHECK_FALSE(cache->Store(view, protectedInput, provider, key, *completed, tick).Value());
                auto publicWhileGranted = admit(tick, nullptr);
                CHECK_FALSE(publicWhileGranted->Sync(tick + 1));
                permission->Revoke();
                CHECK_FALSE(cache->Store(view, publicInput, provider, key, *completed, tick).Value());
            } else {
                REQUIRE(cache->Store(view, publicInput, provider, key, *completed, tick).Value());
                REQUIRE(cache->Lookup(view, publicInput, provider, key, tick));
                CHECK_FALSE(cache->Lookup(view, protectedInput, provider, key, tick));
                auto publicHit = admit(tick, nullptr);
                REQUIRE(publicHit->Sync(tick + 1));
            }

            const auto nextPermission = protectedFirst ? nullptr : permission;
            auto next = admit(tick, nextPermission);
            CHECK(next->OutputAuthorization() == nextPermission);
            REQUIRE_FALSE(next->Sync(tick + 1));
            RunPointQuery(*next, tick + 1);
            REQUIRE(next->Published());
            CHECK(next->Published()->status == QueryExecutionStatus::Completed);
            REQUIRE(next->Published()->winners.size() == 1);
            CHECK(next->Published()->winners.front().item == completed->winners.front().item);
        }

        TEST_CASE("Adaptive native EQS bypasses reuse with an extension context footprint", "[unit][ai][eqs][cache]") {
            const auto scene = MakeScene();
            const auto view = scene->View();
            const QueryContextDescriptor custom{MakeIdentity<QueryContextId>(41),
                                                {QueryDescriptorSourceKind::Package, MakeIdentity<QueryProviderId>(42), 1}};
            const auto registry = CaptureBuiltinQuerySchema(std::span{&custom, 1}).Value();
            const auto lattice =
                CreateBuiltinLatticeQuery(MakeIdentity<QueryId>(43), MakeIdentity<QueryStageId>(44), MakeIdentity<QueryResultSchemaId>(45),
                                          "Extension center", {.stepMillimeters = 100, .outerSteps = 1, .center = custom.id}, 9)
                    .Value();
            const auto plan = EnvironmentQueryPlan::Compile(lattice, registry).Value();
            const auto captureLocation = +[](void *state, const Runtime::RuntimeSceneView &) -> Result<QueryContextValue> {
                ++*static_cast<int *>(state);
                return Result<QueryContextValue>::Success(Math::WorldCoordinate64::FromMillimeters(600, 0, 0));
            };
            auto cache = QueryResultCache::Create(view, {2, 32768, 30});
            REQUIRE(cache.HasValue());
            Sha256Digest artifact{};
            artifact.bytes[0] = 1;
            const BuiltinPointQueryReuse reuse{std::make_shared<QueryResultCache>(std::move(cache).Value()), artifact};
            const AgentHandle agent{AiRuntimeIncarnation::Create(7).Value(), {1, 1}};
            const auto admit = [&](std::uint64_t tick, int &providerCalls) {
                const QueryContextProviderRegistration provider{.id = custom.id, .state = &providerCalls, .capture = captureLocation};
                auto registered = QueryContextProviderRegistry::Capture(std::span{&provider, 1}, registry);
                REQUIRE(registered.HasValue());
                auto source = Source(view);
                source.executionRevision = tick;
                QueryContextCapture capture;
                auto contexts = capture.Capture(plan, registry, registered.Value(), view, source);
                REQUIRE(contexts.HasValue());
                auto execution =
                    AdmitBuiltinPointQuery(plan, registry, view, {agent, contexts.Value()},
                                           {.submittedTick = tick, .deadlineTick = tick + 40, .maximumCandidates = 9, .bestCount = 1},
                                           reuse);
                REQUIRE(execution.HasValue());
                return std::move(execution).Value();
            };
            int firstProviderCalls{}, nextProviderCalls{};
            auto original = admit(4, firstProviderCalls);
            RunPointQuery(*original, 5);
            REQUIRE(original->Published());
            REQUIRE(original->Published()->status == QueryExecutionStatus::Completed);

            const auto tick = original->Published()->publicationTick;
            auto next = admit(tick, nextProviderCalls);
            CHECK(firstProviderCalls == 1);
            CHECK(nextProviderCalls == 1);
            CHECK_FALSE(next->Sync(tick + 1));
        }

        TEST_CASE("EQS cache retains complete results under exact scene, dependency and owner bounds", "[unit][ai][eqs][cache]") {
            auto scene = MakeScene();
            ExecutionProbe probe;
            ExecutionSource authority{probe};
            QueryExecutionInputs inputs;
            auto query = MakeExecution(probe, *scene, false, false, &inputs);
            for (std::uint64_t tick = 5; tick <= 8 && !query->Published(); ++tick) {
                if (!query->Sync(tick)) {
                    AiWorkBudget budget{64};
                    query->Advance(tick, {budget, budget, budget});
                }
            }
            const auto *result = query->Published();
            REQUIRE(result);
            REQUIRE(result->status == QueryExecutionStatus::Completed);
            const auto tick = result->publicationTick;
            auto created = QueryResultCache::Create(scene->View(), {1, 8192, 3});
            REQUIRE(created.HasValue());
            auto cache = std::move(created).Value();
            std::array canonical{std::byte{1}};
            std::array dependencies{QueryCacheDependency{MakeIdentity<QueryProviderId>(1), 1, 2, 0, 3}};
            QueryCacheKey key{inputs.contexts->Query(), {}, canonical, dependencies, true};
            key.artifact.bytes[0] = 1;
            REQUIRE(cache.Store(scene->View(), inputs, authority, key, *result, tick).Value());
            const auto retained = cache.Lookup(scene->View(), inputs, authority, key, tick);
            REQUIRE(retained);
            CHECK(retained->agent == inputs.agent);
            CHECK_FALSE(cache.Lookup(scene->View(), inputs, authority, key, tick + 3));

            SECTION("the same numeric runtime ID does not identify another Scene incarnation") {
                auto replacement = MakeScene();
                REQUIRE(replacement->View().RuntimeId() == scene->View().RuntimeId());
                QueryExecutionInputs replacementInputs;
                const auto replacementQuery = MakeExecution(probe, *replacement, false, false, &replacementInputs);
                REQUIRE(replacementQuery);
                CHECK_FALSE(inputs.contexts->MatchesScene(replacement->View()));
                CHECK_FALSE(cache.IsFor(replacement->View()));
                CHECK_FALSE(cache.Lookup(scene->View(), replacementInputs, authority, key, tick));
                CHECK_FALSE(cache.Lookup(replacement->View(), replacementInputs, authority, key, tick));
            }

            SECTION("explicit invalidation during provider validation rejects a stale write") {
                probe.onCurrent = [&] {
                    cache.Clear();
                };
                CHECK_FALSE(cache.Store(scene->View(), inputs, authority, key, *result, tick).Value());
                probe.onCurrent = {};
                CHECK_FALSE(cache.Lookup(scene->View(), inputs, authority, key, tick));
                CHECK(retained->winners.size() == result->winners.size());
                REQUIRE(cache.Store(scene->View(), inputs, authority, key, *result, tick).Value());
                CHECK(cache.Lookup(scene->View(), inputs, authority, key, tick));
            }

            SECTION("write admission requires the exact original capture") {
                QueryExecutionInputs recaptured;
                auto otherQuery = MakeExecution(probe, *scene, false, false, &recaptured);
                REQUIRE(otherQuery);
                REQUIRE(recaptured.contexts != inputs.contexts);
                REQUIRE(recaptured.contexts->Revision() == inputs.contexts->Revision());
                REQUIRE(recaptured.contexts->Query() == inputs.contexts->Query());
                CHECK_FALSE(cache.Store(scene->View(), recaptured, authority, key, *result, tick).Value());
                CHECK(cache.Lookup(scene->View(), recaptured, authority, key, tick) == retained);
                CHECK_FALSE(cache.Store(scene->View(), inputs, authority, key, *retained, tick).Value());
            }

            SECTION("a delayed publication cannot replace a newer entry for the same key") {
                auto newer = *result;
                ++newer.publicationTick;
                REQUIRE(cache.Store(scene->View(), inputs, authority, key, newer, newer.publicationTick).Value());
                const auto current = cache.Lookup(scene->View(), inputs, authority, key, newer.publicationTick);
                REQUIRE(current);
                CHECK_FALSE(cache.Store(scene->View(), inputs, authority, key, *result, tick).Value());
                CHECK(cache.Lookup(scene->View(), inputs, authority, key, newer.publicationTick) == current);
                CHECK_FALSE(cache.Lookup(scene->View(), inputs, authority, key, tick));
                CHECK(cache.Lookup(scene->View(), inputs, authority, key, tick + 3) == current);
            }

            SECTION("new structural revisions require fresh request capture") {
                Runtime::SceneCommandBuffer commands;
                REQUIRE(commands.Create({}).IsValid());
                REQUIRE(scene->Commit(commands).HasValue());
                const auto current = scene->View();
                REQUIRE(current.IsCurrent());
                CHECK_FALSE(cache.Lookup(current, inputs, authority, key, tick));
                CHECK_FALSE(cache.Store(current, inputs, authority, key, *result, tick).Value());
                CHECK(retained->winners.size() == result->winners.size());

                QueryExecutionInputs recaptured;
                auto otherQuery = MakeExecution(probe, *scene, false, false, &recaptured);
                REQUIRE(otherQuery);
                CHECK(cache.Lookup(current, recaptured, authority, key, tick) == retained);
            }

            SECTION("live dependency, authority and Scene must match") {
                ++dependencies[0].revision;
                CHECK_FALSE(cache.Lookup(scene->View(), inputs, authority, key, tick));
                --dependencies[0].revision;
                ++dependencies[0].incarnation;
                CHECK_FALSE(cache.Lookup(scene->View(), inputs, authority, key, tick));
                --dependencies[0].incarnation;
                key.completeFootprint = false;
                CHECK_FALSE(cache.Lookup(scene->View(), inputs, authority, key, tick));
                key.completeFootprint = true;
                auto otherScene = MakeScene(88);
                CHECK_FALSE(cache.Lookup(otherScene->View(), inputs, authority, key, tick));
                probe.current = false;
                CHECK_FALSE(cache.Lookup(scene->View(), inputs, authority, key, tick));
            }
            SECTION("owner cancellation rejects cache access and preserves historical snapshots") {
                for (const bool duringValidation : {false, true}) {
                    const auto revoke = [&](CancellationSource &owner) {
                        inputs.ownerCancellation = owner.Token();
                        if (duringValidation)
                            probe.revokeOnCurrent = &owner;
                        else
                            owner.RequestCancellation();
                    };
                    CancellationSource lookup;
                    revoke(lookup);
                    CHECK_FALSE(cache.Lookup(scene->View(), inputs, authority, key, tick));
                    CHECK(lookup.Token().IsCancellationRequested());

                    CancellationSource store;
                    revoke(store);
                    CHECK_FALSE(cache.Store(scene->View(), inputs, authority, key, *result, tick).Value());
                    CHECK(store.Token().IsCancellationRequested());
                    probe.revokeOnCurrent = nullptr;
                }
                CHECK(retained->winners.size() == result->winners.size());
            }
            SECTION("eviction never invalidates caller snapshots and private data cannot cross agents") {
                auto other = inputs;
                ++other.agent.slot.generation;
                CHECK_FALSE(cache.Lookup(scene->View(), other, authority, key, tick));
                canonical[0] = std::byte{2};
                CHECK_FALSE(cache.Lookup(scene->View(), inputs, authority, key, tick));
                REQUIRE(cache.Store(scene->View(), inputs, authority, key, *result, tick).Value());
                canonical[0] = std::byte{1};
                CHECK_FALSE(cache.Lookup(scene->View(), inputs, authority, key, tick));
                CHECK(retained->winners.size() == result->winners.size());
            }
            SECTION("byte budget and invalid results do not create entries") {
                ExpectError(QueryResultCache::Create(scene->View(), {1, 1, 3}), AIErrors::EnvironmentQueryLimitExceeded);
                auto limited = QueryResultCache::Create(scene->View(), {1, 256, 3});
                REQUIRE(limited.HasValue());
                auto small = std::move(limited).Value();
                ExpectError(small.Store(scene->View(), inputs, authority, key, *result, tick), AIErrors::EnvironmentQueryLimitExceeded);
                auto partial = *result;
                partial.status = QueryExecutionStatus::PartialSuccess;
                CHECK_FALSE(cache.Store(scene->View(), inputs, authority, key, partial, tick).Value());
                CHECK_FALSE(small.Lookup(scene->View(), inputs, authority, key, tick));
            }
            SECTION("inconsistent completed snapshots cannot replace a valid entry") {
                auto invalid = *result;
                REQUIRE(invalid.winners.size() == 2);
                SECTION("some generated candidates were never evaluated") {
                    ++invalid.generated;
                }
                SECTION("more evaluations than generated items") {
                    ++invalid.evaluated;
                }
                SECTION("coverage exceeds the hard candidate limit") {
                    invalid.generated = EnvironmentQuerySchemaLimits::MaximumResults + 1;
                    invalid.evaluated = invalid.generated;
                }
                SECTION("the same candidate won twice") {
                    invalid.winners.back() = invalid.winners.front();
                }
                SECTION("winner refers to a candidate that was never evaluated") {
                    invalid.winners.front().score.itemIndex = static_cast<std::uint32_t>(invalid.evaluated);
                }
                SECTION("winner failed a mandatory test") {
                    invalid.winners.front().score.status = QueryScoreStatus::Filtered;
                }
                SECTION("winner has an out-of-range normalized score") {
                    invalid.winners.front().score.scoreKey = QueryScoringPlan::ScoreKeyScale + 1;
                }
                SECTION("winners carry a no-result diagnostic") {
                    invalid.failure.emplace();
                }
                SECTION("a lower score outranks a higher score") {
                    invalid.winners.front().score.scoreKey = 0;
                    invalid.winners.back().score.scoreKey = 1;
                }
                CHECK_FALSE(cache.Store(scene->View(), inputs, authority, key, invalid, tick).Value());
                CHECK(cache.Lookup(scene->View(), inputs, authority, key, tick) == retained);
            }
            SECTION("failed storage preserves the retained entry before replacement or eviction") {
                const bool differentKey = GENERATE(false, true);
                const std::array distinct{std::byte{2}};
                auto nextKey = key;
                if (differentKey)
                    nextKey.canonicalInputs = distinct;
                auto newer = *result;
                ++newer.publicationTick;
                const auto failed = [&] {
                    Tests::AllocationProbe::ScopedFailure failure;
                    return cache.Store(scene->View(), inputs, authority, nextKey, newer, newer.publicationTick);
                }();
                ExpectError(failed, AIErrors::EnvironmentQueryLimitExceeded);
                CHECK(cache.Lookup(scene->View(), inputs, authority, key, newer.publicationTick) == retained);

                REQUIRE(cache.Store(scene->View(), inputs, authority, nextKey, newer, newer.publicationTick).Value());
                const auto current = cache.Lookup(scene->View(), inputs, authority, nextKey, newer.publicationTick);
                REQUIRE(current);
                CHECK(current->publicationTick == newer.publicationTick);
                if (differentKey)
                    CHECK_FALSE(cache.Lookup(scene->View(), inputs, authority, key, newer.publicationTick));
                CHECK(retained->publicationTick == tick);
            }
            SECTION("the byte ceiling can retain results below the entry ceiling") {
                auto limited = QueryResultCache::Create(scene->View(), {256, 4096, 3});
                REQUIRE(limited.HasValue());
                auto small = std::move(limited).Value();
                REQUIRE(small.Store(scene->View(), inputs, authority, key, *result, tick).Value());
                const auto hit = small.Lookup(scene->View(), inputs, authority, key, tick + 1);
                REQUIRE(hit);
                REQUIRE_FALSE(hit->winners.empty());
                REQUIRE_FALSE(result->winners.empty());
                CHECK(hit->winners.front().item == result->winners.front().item);
                CHECK_FALSE(small.Lookup(scene->View(), inputs, authority, key, tick + 3));
            }
            SECTION("point-only sharing removes the producing agent identity") {
                key.sharedPointData = true;
                REQUIRE(cache.Store(scene->View(), inputs, authority, key, *result, tick).Value());
                auto other = inputs;
                ++other.agent.slot.generation;
                const auto shared = cache.Lookup(scene->View(), other, authority, key, tick);
                REQUIRE(shared);
                CHECK_FALSE(shared->agent.IsValid());
            }
            SECTION("retired winner identities miss without changing a retained snapshot") {
                const auto entity = Source(scene->View()).querier;
                auto actorResult = *result;
                REQUIRE_FALSE(actorResult.winners.empty());
                actorResult.winners.front().item = entity;
                key.sharedPointData = true;
                CHECK_FALSE(cache.Store(scene->View(), inputs, authority, key, actorResult, tick).Value());
                key.sharedPointData = false;
                REQUIRE(cache.Store(scene->View(), inputs, authority, key, actorResult, tick).Value());
                const auto actors = cache.Lookup(scene->View(), inputs, authority, key, tick);
                REQUIRE(actors);
                Runtime::SceneCommandBuffer unload;
                unload.Destroy(entity);
                REQUIRE(scene->Commit(unload).HasValue());
                CHECK_FALSE(cache.Lookup(scene->View(), inputs, authority, key, tick));
                CHECK(std::get<Runtime::EntityRef>(actors->winners.front().item) == entity);
            }
        }

        TEST_CASE("EQS cache misses after structural replacement with the same live entity footprint", "[unit][ai][eqs][cache]") {
            auto scene = MakeScene();
            Runtime::SceneCommandBuffer create;
            REQUIRE(create.Create({}).IsValid());
            const auto created = scene->Commit(std::move(create));
            REQUIRE(created.HasValue());
            REQUIRE(created.Value().created.size() == 1);
            const auto temporary = created.Value().created.front().entity;

            const auto original = scene->View();
            const auto survivor = original.Find({1});
            REQUIRE(survivor);
            const auto context = GENERATE(std::optional<BuiltinQueryContext>{}, std::optional{BuiltinQueryContext::Querier},
                                          std::optional{BuiltinQueryContext::Group});
            ExecutionProbe probe;
            if (!context)
                probe.actor = *survivor;
            const ExecutionSource authority{probe};
            QueryExecutionInputs first;
            const auto query = MakeExecution(probe, *scene, false, false, &first, {}, {}, context);
            RunPointQuery(*query, 5);
            const auto *result = query->Published();
            REQUIRE(result);
            REQUIRE(result->status == QueryExecutionStatus::Completed);
            REQUIRE_FALSE(result->winners.empty());
            const auto tick = result->publicationTick;
            const auto fingerprint = ComputeSha256(std::as_bytes(std::span{"entity footprint fixture"}));
            const std::array canonical{std::byte{1}};
            const QueryCacheKey key{first.contexts->Query(), fingerprint, canonical, {}, true};
            auto prepared = QueryResultCache::Create(original, {1, 8192, 3});
            REQUIRE(prepared.HasValue());
            auto cache = std::move(prepared).Value();
            REQUIRE(cache.Store(original, first, authority, key, *result, tick).Value());
            const auto historical = cache.Lookup(original, first, authority, key, tick);
            REQUIRE(historical);

            Runtime::SceneCommandBuffer replace;
            replace.Destroy(temporary);
            REQUIRE(replace.Create({}).IsValid());
            const auto replaced = scene->Commit(std::move(replace));
            REQUIRE(replaced.HasValue());
            REQUIRE(replaced.Value().created.size() == 1);
            CHECK(replaced.Value().created.front().entity != temporary);
            const auto current = scene->View();
            REQUIRE(current.SameIncarnation(original));
            REQUIRE(current.Get(*survivor).HasValue());
            CHECK_FALSE(first.contexts->MatchesScene(current));

            QueryExecutionInputs recaptured;
            const auto next = MakeExecution(probe, *scene, false, false, &recaptured, {}, {}, context);
            REQUIRE(recaptured.contexts->MatchesScene(current));
            CHECK(recaptured.contexts->Revision() == first.contexts->Revision());
            CHECK_FALSE(cache.Lookup(current, recaptured, authority, key, tick + 1));
            REQUIRE(historical->winners.size() == result->winners.size());
            CHECK(historical->winners.front().item == result->winners.front().item);

            RunPointQuery(*next, 5);
            const auto *fresh = next->Published();
            REQUIRE(fresh);
            REQUIRE(cache.Store(current, recaptured, authority, key, *fresh, fresh->publicationTick).Value());
            CHECK(cache.Lookup(current, recaptured, authority, key, fresh->publicationTick));
        }

        TEST_CASE("Deterministic EQS uses real reserved owner scheduling and publishes the same semantic result tick",
                  "[unit][ai][eqs][execution][deterministic]") {
            for (const std::uint32_t workers : {0U, 1U}) {
                auto scene = MakeScene();
                ExecutionProbe probe;
                auto query = MakeExecution(probe, *scene, false, true);
                JobSystem jobs{{.workerCount = workers}};
                auto scheduler = AiTaskScheduler::Create(jobs, MakeIdentity<AiRuntimeIncarnation>(7),
                                                         {.maximumAgents = 1,
                                                          .evaluationsPerTick = 1,
                                                          .workUnitsPerTick = 10,
                                                          .commandsPerTick = 1,
                                                          .workerSubmissionsPerTick = 1,
                                                          .pendingWorkers = 1});
                REQUIRE(scheduler.HasValue());
                auto decision = std::make_shared<ScheduledQuery>(*query);
                REQUIRE(scheduler.Value()
                            ->Register({MakeIdentity<AiRuntimeIncarnation>(7), {1, 1}}, MakeIdentity<AgentId>(1),
                                       {.workUnitsPerTick = 10, .commandsPerTick = 1}, std::make_shared<int>(1), decision)
                            .HasValue());
                AiWorkBudget forbidden{100};
                query->Advance(4, {forbidden, forbidden, forbidden});
                CHECK(probe.generated == 0);
                for (std::uint64_t tick = 5; tick <= 7; ++tick) {
                    const auto terminal = query->Sync(tick);
                    CHECK(terminal == (tick == 7));
                    REQUIRE(scheduler.Value()->EvaluateAtDecision(tick).HasValue());
                    REQUIRE(scheduler.Value()->CommitAtIntentDispatch(tick).HasValue());
                }
                REQUIRE(query->Published());
                CHECK(query->Published()->mode == QueryExecutionMode::DeterministicWorkUnits);
                CHECK(query->Published()->publicationTick == 7);
                CHECK(query->Published()->status == QueryExecutionStatus::Completed);
                REQUIRE(query->Published()->winners.size() == 2);
                CHECK(query->Published()->winners[0].score.itemIndex == 1);
                CHECK(probe.generated == 1);
                CHECK(probe.attempts == 2);
            }
        }

        TEST_CASE("Deterministic EQS rejects skipped owner ticks and over-budget kernels without consuming late facts",
                  "[unit][ai][eqs][execution][deterministic]") {
            for (const bool overrun : {false, true}) {
                auto scene = MakeScene();
                ExecutionProbe probe;
                probe.overrun = overrun;
                auto query = MakeExecution(probe, *scene, false, true);
                CHECK_FALSE(query->Sync(5));
                AiWorkBudget budget{10};
                query->Advance(5, {budget, budget, budget});
                const std::uint64_t terminalTick = overrun ? 6 : 7;
                REQUIRE(query->Sync(terminalTick));
                REQUIRE(query->Published());
                CHECK(query->Published()->status == QueryExecutionStatus::Failed);
                REQUIRE(query->Published()->error);
                CHECK(query->Published()->error->code.Value() ==
                      (overrun ? AIErrors::SchedulerBudgetExhausted.code.Value() : AIErrors::SchedulerPhaseInvalid.code.Value()));
                CHECK(query->Published()->winners.empty());
                CHECK(query->Published()->publicationTick == terminalTick);
                CHECK(probe.attempts == 1);
                CHECK_FALSE(query->Sync(8));
            }
        }

        TEST_CASE("Deterministic EQS discards generation output that exceeds its declared kernel allowance",
                  "[unit][ai][eqs][execution][deterministic]") {
            auto scene = MakeScene();
            ExecutionProbe probe;
            probe.generationOverrun = true;
            auto query = MakeExecution(probe, *scene, false, true);
            CHECK_FALSE(query->Sync(5));
            AiWorkBudget budget{10};
            query->Advance(5, {budget, budget, budget});
            REQUIRE(query->Sync(6));
            REQUIRE(query->Published()->error);
            CHECK(query->Published()->error->code.Value() == AIErrors::SchedulerBudgetExhausted.code.Value());
            CHECK(query->Published()->status == QueryExecutionStatus::Failed);
            CHECK(query->Published()->winners.empty());
            CHECK(probe.attempts == 0);
        }

        TEST_CASE("Deterministic EQS cannot silently skip a reserved decision phase", "[unit][ai][eqs][execution][deterministic]") {
            auto scene = MakeScene();
            ExecutionProbe probe;
            auto query = MakeExecution(probe, *scene, false, true);
            CHECK_FALSE(query->Sync(5));
            REQUIRE(query->Sync(6));
            REQUIRE(query->Published());
            CHECK(query->Published()->status == QueryExecutionStatus::Failed);
            REQUIRE(query->Published()->error);
            CHECK(query->Published()->error->code.Value() == AIErrors::SchedulerPhaseInvalid.code.Value());
            CHECK(probe.generated == 0);
        }

        TEST_CASE("EQS yields on shared budgets and reduces only completed work at the deadline", "[unit][ai][eqs][execution]") {
            auto scene = MakeScene();
            ExecutionProbe probe;
            auto query = MakeExecution(probe, *scene);
            AiWorkBudget queryBudget{9}, agentBudget{8}, globalBudget{100};
            CHECK_FALSE(query->Sync(4));
            query->Advance(4, {queryBudget, agentBudget, globalBudget});
            CHECK(probe.generated == 0);
            CHECK_FALSE(query->Sync(5));
            query->Advance(5, {queryBudget, agentBudget, globalBudget});
            CHECK(probe.generated == 1);
            CHECK(probe.attempts == 0);
            CHECK(queryBudget.Remaining() == 1);
            CHECK(agentBudget.Remaining() == 0);
            CHECK(globalBudget.Remaining() == 92);
            AiWorkBudget shared{5};
            query->Advance(5, {shared, shared, shared});
            CHECK(probe.attempts == 0);
            CHECK_FALSE(query->Sync(6));
            probe.backpressure = true;
            query->Advance(6, {shared, shared, shared});
            CHECK(shared.Remaining() == 4);
            CHECK_FALSE(query->Sync(7));
            CHECK(probe.polls == 0);
            probe.backpressure = false;
            query->Advance(7, {shared, shared, shared});
            REQUIRE(query->Sync(8));
            CHECK(probe.attempts == 2);
            CHECK(probe.polls == 1);
            REQUIRE(query->Published());
            CHECK(query->Published()->status == QueryExecutionStatus::PartialSuccess);
            CHECK(query->Published()->evaluated == 1);
            REQUIRE(query->Published()->winners.size() == 1);
            CHECK(query->Published()->winners[0].score.itemIndex == 0);
            CHECK_FALSE(query->Sync(9));
        }

        TEST_CASE("EQS stops ranking when the derived output permission expires", "[unit][ai][eqs][execution]") {
            auto scene = MakeScene();
            const auto authorization = std::make_shared<BlackboardValueAuthorization>();
            ExecutionProbe probe{.pointCount = EnvironmentQuerySchemaLimits::MaximumResults};
            auto query = MakeExecution(probe, *scene, false, false, nullptr, {}, {}, {}, authorization);
            AiWorkBudget budget{65536};
            REQUIRE_FALSE(query->Sync(5));
            SECTION("the adapter revokes access before the large candidate reservation") {
                probe.onCurrent = [&] {
                    authorization->Revoke();
                };
                const auto before = budget.Remaining();
                query->Advance(5, {budget, budget, budget});
                CHECK(budget.Remaining() == before);
                CHECK(probe.generated == 0);
                REQUIRE(query->Sync(6));
            }
            SECTION("a scored prefix cannot survive withdrawal while another candidate is pending") {
                query->Advance(5, {budget, budget, budget});
                REQUIRE_FALSE(query->Sync(6));
                query->Advance(6, {budget, budget, budget});
                REQUIRE(probe.attempts == 2);
                authorization->Revoke();
                REQUIRE(query->Sync(7, true));
                CHECK(probe.polls == 1);
                CHECK(probe.cancelled == 1);
                REQUIRE(query->Published());
                CHECK(query->Published()->evaluated == 1);
            }
            REQUIRE(query->Published());
            CHECK(query->Published()->status == QueryExecutionStatus::StaleInputs);
            CHECK(query->Published()->winners.empty());
            CHECK_FALSE(query->InputsAreCurrent());
        }

        TEST_CASE("EQS rechecks partial result authority after retiring outstanding provider work", "[unit][ai][eqs][execution]") {
            auto scene = MakeScene();
            CancellationSource owner;
            ExecutionProbe probe;
            auto query = MakeExecution(probe, *scene, false, false, nullptr, {}, owner.Token());
            AiWorkBudget budget{32};
            REQUIRE_FALSE(query->Sync(5));
            query->Advance(5, {budget, budget, budget});
            REQUIRE_FALSE(query->Sync(6));
            query->Advance(6, {budget, budget, budget});
            REQUIRE(probe.attempts == 2);
            probe.ready = false;

            auto expected = QueryExecutionStatus::PartialSuccess;
            bool nestedPublication{};
            SECTION("retirement preserves current input authority") {}
            SECTION("retirement cannot admit another provider request before publication") {
                probe.onCancel = [&] {
                    query->Advance(7, {budget, budget, budget});
                };
            }
            SECTION("retirement cannot publish a nested deadline result") {
                probe.onCancel = [&] {
                    nestedPublication = query->Sync(8);
                };
            }
            SECTION("provider input becomes stale during retirement") {
                expected = QueryExecutionStatus::StaleInputs;
                probe.onCancel = [&] {
                    probe.current = false;
                };
            }
            SECTION("owner cancellation during retirement") {
                expected = QueryExecutionStatus::Cancelled;
                probe.onCancel = [&] {
                    owner.RequestCancellation();
                };
            }
            SECTION("explicit query cancellation during retirement") {
                expected = QueryExecutionStatus::Cancelled;
                probe.onCancel = [&] {
                    query->Cancel();
                };
            }
            REQUIRE(query->Sync(7, true));
            CHECK_FALSE(nestedPublication);
            REQUIRE(query->Published());
            CHECK(query->Published()->publicationTick == 7);
            CHECK(probe.attempts == 2);
            CHECK(query->Published()->evaluated == 1);
            CHECK(query->Published()->status == expected);
            CHECK(query->Published()->winners.size() == (expected == QueryExecutionStatus::PartialSuccess ? 1 : 0));
            CHECK_FALSE(query->Sync(8));
            CHECK(probe.cancelled == 1);
        }

        TEST_CASE("EQS cancellation publishes only on the next owner sync despite provider reentry", "[unit][ai][eqs][execution]") {
            auto scene = MakeScene();
            ExecutionProbe probe;
            auto query = MakeExecution(probe, *scene);
            bool nestedPublication{};
            const auto trySync = [&] {
                nestedPublication = query->Sync(8);
            };
            SECTION("during provider admission") {
                probe.onTestStart = trySync;
            }
            SECTION("during explicit cancellation") {
                probe.onCancel = trySync;
            }
            AiWorkBudget budget{32};
            REQUIRE_FALSE(query->Sync(5));
            query->Advance(5, {budget, budget, budget});
            query->Cancel();
            CHECK_FALSE(nestedPublication);
            CHECK_FALSE(query->Published());
            REQUIRE(query->Sync(6));
            REQUIRE(query->Published());
            CHECK(query->Published()->publicationTick == 6);
            CHECK(query->Published()->status == QueryExecutionStatus::Cancelled);
            CHECK_FALSE(query->Sync(7));
            CHECK(probe.cancelled == 1);
            CHECK(probe.polls == 0);
        }

        TEST_CASE("EQS cancellation during polling retires only outstanding work after the callback", "[unit][ai][eqs][execution]") {
            auto scene = MakeScene();
            ExecutionProbe probe{.ready = GENERATE(false, true)};
            auto query = MakeExecution(probe, *scene);
            AiWorkBudget budget{32};
            REQUIRE_FALSE(query->Sync(5));
            query->Advance(5, {budget, budget, budget});
            REQUIRE(probe.attempts == 1);
            probe.onPoll = [&] {
                query->Cancel();
                CHECK(probe.cancelled == 0);
                CHECK_FALSE(query->Published());
            };

            REQUIRE(query->Sync(6));
            REQUIRE(query->Published());
            CHECK(query->Published()->status == QueryExecutionStatus::Cancelled);
            CHECK(query->Published()->winners.empty());
            CHECK(query->Published()->evaluated == 0);
            CHECK(probe.polls == 1);
            CHECK(probe.cancelled == (probe.ready ? 0 : 1));
            CHECK_FALSE(query->Sync(7));
            query.reset();
            CHECK(probe.cancelled == (probe.ready ? 0 : 1));
        }

        TEST_CASE("EQS retains pending work and retires it exactly once on cancellation or staleness", "[unit][ai][eqs][execution]") {
            auto scene = MakeScene();
            ExecutionProbe probe{.ready = false};
            CancellationSource owner;
            auto query = MakeExecution(probe, *scene, false, false, nullptr, {}, owner.Token());
            AiWorkBudget budget{9};
            CHECK_FALSE(query->Sync(5));
            query->Advance(5, {budget, budget, budget});
            REQUIRE(probe.attempts == 1);
            CHECK_FALSE(query->Sync(6));
            AiWorkBudget empty{0};
            query->Advance(6, {empty, empty, empty});
            CHECK(probe.attempts == 1);
            CHECK(probe.polls == 1);
            QueryExecutionStatus expected{};
            SECTION("explicit cancellation") {
                query->Cancel();
                query->Cancel();
                expected = QueryExecutionStatus::Cancelled;
            }
            SECTION("scene owner retirement cancels before the next provider poll") {
                owner.RequestCancellation();
                CHECK_FALSE(query->InputsAreCurrent());
                expected = QueryExecutionStatus::Cancelled;
            }
            SECTION("generation replacement") {
                probe.current = false;
                expected = QueryExecutionStatus::StaleInputs;
            }
            REQUIRE(query->Sync(7));
            REQUIRE(query->Published());
            CHECK(query->Published()->status == expected);
            CHECK(query->Published()->winners.empty());
            CHECK(probe.cancelled == 1);
            CHECK(probe.polls == 1);
            CHECK_FALSE(query->Sync(8));
            query.reset();
            CHECK(probe.cancelled == 1);
        }

        TEST_CASE("EQS fences provider work and publication after input invalidation", "[unit][ai][eqs][execution]") {
            auto scene = MakeScene();
            CancellationSource owner;
            ExecutionProbe probe{.pointCount = 1};
            auto query = MakeExecution(probe, *scene, false, false, nullptr, {}, owner.Token());
            CHECK_FALSE(query->Sync(5));
            AiWorkBudget budget{32};
            const auto advance = [&] {
                query->Advance(5, {budget, budget, budget});
            };
            auto expected = QueryExecutionStatus::StaleInputs;
            int cancelledRequests = 0;
            SECTION("capture invalidation prevents provider admission") {
                probe.onGenerate = [&] {
                    probe.current = false;
                };
                advance();
                CHECK(probe.generated == 1);
                CHECK(probe.attempts == 0);
            }
            SECTION("revocation during provider admission retires its pending request immediately") {
                probe.revokeOnStart = &owner;
                expected = QueryExecutionStatus::Cancelled;
                cancelledRequests = 1;
                advance();
                CHECK(probe.attempts == 1);
                CHECK(probe.cancelled == 1);
            }
            SECTION("replacement during polling cannot publish the completed candidate") {
                advance();
                probe.onPoll = [&] {
                    probe.current = false;
                };
            }
            SECTION("cancellation during polling takes precedence even if the candidate completed") {
                advance();
                probe.revokeOnPoll = &owner;
                expected = QueryExecutionStatus::Cancelled;
            }
            SECTION("cancellation during polling retires a still-pending request once") {
                probe.ready = false;
                advance();
                probe.revokeOnPoll = &owner;
                expected = QueryExecutionStatus::Cancelled;
                cancelledRequests = 1;
            }
            REQUIRE(query->Sync(6));
            REQUIRE(query->Published());
            CHECK(query->Published()->status == expected);
            CHECK(query->Published()->winners.empty());
            CHECK_FALSE(query->Sync(7));
            if (expected == QueryExecutionStatus::Cancelled)
                CHECK(query->Published()->evaluated == 0);
            CHECK(probe.cancelled == cancelledRequests);
        }

        TEST_CASE("EQS retires accepted provider work when the captured Scene changes", "[unit][ai][eqs][execution]") {
            enum class Invalidation {
                BeforeSync,
                DuringProviderCheck,
                DuringProviderCheckWithOwnerCancellation,
                DuringProviderCheckWithExplicitCancellation
            };
            const auto timing =
                GENERATE(Invalidation::BeforeSync, Invalidation::DuringProviderCheck,
                         Invalidation::DuringProviderCheckWithOwnerCancellation, Invalidation::DuringProviderCheckWithExplicitCancellation);
            auto scene = MakeScene();
            ExecutionProbe probe{.ready = false};
            CancellationSource owner;
            auto query = MakeExecution(probe, *scene, false, false, nullptr, {}, owner.Token());
            REQUIRE_FALSE(query->Sync(5));
            AiWorkBudget budget{32};
            query->Advance(5, {budget, budget, budget});
            REQUIRE(probe.attempts == 1);
            REQUIRE(probe.cancelled == 0);

            Runtime::SceneCommandBuffer changes;
            REQUIRE(changes.Create({}).IsValid());
            bool committed{};
            const auto replaceStructure = [&] {
                committed = scene->Commit(changes).HasValue();
            };
            const bool beforeSync = timing == Invalidation::BeforeSync;
            const bool cancelOwner = timing == Invalidation::DuringProviderCheckWithOwnerCancellation;
            const bool cancelExplicitly = timing == Invalidation::DuringProviderCheckWithExplicitCancellation;
            if (beforeSync)
                replaceStructure();
            int currentChecks{};
            probe.onCurrent = [&] {
                ++currentChecks;
                if (!beforeSync)
                    replaceStructure();
                if (cancelExplicitly)
                    query->Cancel();
            };
            if (cancelOwner)
                probe.revokeOnCurrent = &owner;

            REQUIRE(query->Sync(6));
            CHECK(committed);
            REQUIRE(query->Published());
            const auto expected = cancelOwner || cancelExplicitly ? QueryExecutionStatus::Cancelled : QueryExecutionStatus::StaleInputs;
            CHECK(query->Published()->status == expected);
            CHECK(query->Published()->winners.empty());
            CHECK(currentChecks == (beforeSync ? 0 : 1));
            CHECK(probe.polls == 0);
            CHECK(probe.cancelled == 1);
            CHECK_FALSE(query->Sync(7));
            query.reset();
            CHECK(probe.cancelled == 1);
        }

        TEST_CASE("EQS refuses admission with a retired Scene context", "[unit][ai][eqs][execution]") {
            auto scene = MakeScene();
            const auto view = scene->View();
            const QueryFixture fixture;
            const auto registry = fixture.Registry();
            const auto plan = fixture.Plan(registry);
            auto scoring = QueryScoringPlan::Capture(plan, registry, {}, QueryScoreTieBreak::StableIndex);
            REQUIRE(scoring.HasValue());
            const auto providers = QueryContextProviderRegistry::Capture({}, registry);
            REQUIRE(providers.HasValue());
            QueryContextCapture capture;
            const auto contexts = capture.Capture(plan, registry, providers.Value(), view, Source(view));
            REQUIRE(contexts.HasValue());
            const QueryExecutionInputs inputs{{MakeIdentity<AiRuntimeIncarnation>(7), {1, 1}}, contexts.Value()};
            const QueryGeneratorProvenance provenance{plan.Stages()[0].id, fixture.generator.id, fixture.generator.origin.provider, 1};
            scene.reset();

            ExecutionProbe probe;
            ExpectError(QueryExecution::Admit(inputs, provenance, std::move(scoring).Value(), {4, 8, 2, 1, 1},
                                              std::make_unique<ExecutionSource>(probe)),
                        AIErrors::EnvironmentQueryContextStale);
            CHECK(probe.generated == 0);
            CHECK(probe.attempts == 0);
        }

        TEST_CASE("EQS publishes completed tests in scored order", "[unit][ai][eqs][execution]") {
            auto scene = MakeScene();
            ExecutionProbe probe;
            auto query = MakeExecution(probe, *scene);
            AiWorkBudget first{9}, second{2};
            CHECK_FALSE(query->Sync(5));
            query->Advance(5, {first, first, first});
            CHECK_FALSE(query->Sync(6));
            query->Advance(6, {second, second, second});
            REQUIRE(query->Sync(7));
            REQUIRE(query->Published());
            CHECK(query->Published()->status == QueryExecutionStatus::Completed);
            CHECK(query->Published()->contextRevision == 1);
            CHECK(query->Published()->scene == scene->View().RuntimeId());
            REQUIRE(query->Published()->winners.size() == 2);
            CHECK(query->Published()->winners[0].score.itemIndex == 1);
            CHECK(query->Published()->winners[1].score.itemIndex == 0);
            CHECK(probe.cancelled == 0);
            CHECK_FALSE(query->ReadDebugSnapshot(scene->View()));
        }

        TEST_CASE("EQS composes two providers without losing a candidate's independent stage evidence", "[unit][ai][eqs][execution]") {
            auto scene = MakeScene();
            QueryFixture fixture;
            const QueryTestDescriptor test{MakeIdentity<QueryTestId>(17), fixture.generator.origin, fixture.items[0].id, {1, 1}, {}, {}};
            const auto registry = fixture.Registry(std::span{&test, 1});
            const auto plan = fixture.Plan(registry, test.id, true);
            const auto providers = QueryContextProviderRegistry::Capture({}, registry);
            REQUIRE(providers.HasValue());
            QueryContextCapture capture;
            const auto view = scene->View();
            const auto contexts = capture.Capture(plan, registry, providers.Value(), view, Source(view));
            REQUIRE(contexts.HasValue());

            ExecutionProbe generator, other;
            other.nextAvailability = QueryTestAvailability::Failed;
            const auto firstStage = MakeIdentity<QueryStageId>(18);
            const auto secondStage = MakeIdentity<QueryStageId>(16);
            const QueryGeneratorProvenance provenance{plan.Stages().front().id, fixture.generator.id, fixture.generator.origin.provider, 1};
            std::array tests{PreparedPointQueryTest{provenance,
                                                    {.stage = secondStage, .score = QueryScoreRange{}},
                                                    1,
                                                    2,
                                                    1,
                                                    std::make_unique<ExecutionSource>(generator)},
                             PreparedPointQueryTest{provenance,
                                                    {.stage = firstStage, .score = QueryScoreRange{}},
                                                    1,
                                                    2,
                                                    1,
                                                    std::make_unique<ExecutionSource>(other)}};
            const QueryExecutionInputs inputs{{AiRuntimeIncarnation::Create(7).Value(), {1, 1}}, contexts.Value()};
            const QueryExecutionSettings settings{0, 10, 2, 1, 1, false, {2, true}};
            auto excessive = settings;
            excessive.maximumCandidates = EnvironmentQuerySchemaLimits::MaximumResults + 1;
            ExpectError(AdmitPreparedPointQuery(plan, registry, inputs, excessive, tests), AIErrors::EnvironmentQueryLimitExceeded);
            ExpectError(AdmitPreparedPointQuery(plan, registry, inputs, settings, tests, static_cast<QueryExecutionMode>(255)),
                        AIErrors::EnvironmentQuerySchemaInvalid);
            REQUIRE(tests[0].source);
            REQUIRE(tests[1].source);

            auto query = AdmitPreparedPointQuery(plan, registry, inputs, settings, tests);
            REQUIRE(query.HasValue());
            for (std::uint64_t tick = 1; tick <= 5; ++tick) {
                if (query.Value()->Sync(tick))
                    break;
                AiWorkBudget budget{12};
                query.Value()->Advance(tick, {budget, budget, budget});
            }
            CHECK(generator.generated == 1);
            CHECK(other.generated == 0);
            CHECK(generator.polls == 2);
            CHECK(other.polls == 2);
            const auto debug = query.Value()->ReadDebugSnapshot(view);
            REQUIRE(debug);
            CHECK(debug->terminalStatus == QueryExecutionStatus::Completed);
            CHECK(debug->outcomeCounts[static_cast<std::size_t>(QueryScoreStatus::ProviderFailed)] == 1);
            CHECK(debug->outcomeCounts[static_cast<std::size_t>(QueryScoreStatus::Eligible)] == 1);
            REQUIRE(debug->stages.size() == 4);
            CHECK(debug->stages[0].score.stage == firstStage);
            CHECK(debug->stages[0].score.status == QueryScoreStatus::ProviderFailed);
            CHECK(debug->stages[1].score.stage == secondStage);
            CHECK(debug->stages[1].score.status == QueryScoreStatus::Eligible);
            REQUIRE(debug->winners.size() == 1);
            CHECK(debug->winners.front().itemIndex == 1);
        }

        TEST_CASE("EQS debug explains a sampled stage and ranks winners independently of sampling", "[unit][ai][eqs][debug]") {
            auto scene = MakeScene();
            ExecutionProbe probe;
            auto query = MakeExecution(probe, *scene, false, false, nullptr, {1, true});
            AiWorkBudget first{9}, second{2};
            CHECK_FALSE(query->Sync(5));
            query->Advance(5, {first, first, first});
            CHECK_FALSE(query->Sync(6));
            query->Advance(6, {second, second, second});
            REQUIRE(query->Sync(7));
            const auto captured = query->ReadDebugSnapshot(scene->View());
            REQUIRE(captured);
            CHECK(captured->terminalStatus == QueryExecutionStatus::Completed);
            CHECK(captured->evaluated == 2);
            REQUIRE(captured->candidates.size() == 1);
            CHECK(captured->candidates[0].index == 0);
            REQUIRE(captured->candidates[0].point);
            CHECK(captured->candidates[0].point->Millimeters()[0] == 1);
            CHECK(captured->outcomeCounts[static_cast<std::size_t>(QueryScoreStatus::Eligible)] == 2);
            REQUIRE(captured->stages.size() == 1);
            CHECK(captured->stages[0].candidateIndex == 0);
            CHECK(captured->stages[0].score.contribution == 0.5);
            CHECK(captured->winnerCount == 2);
            REQUIRE(captured->winners.size() == 1);
            CHECK(captured->winners[0].itemIndex == 1);
            CHECK(captured->winners[0].scoreKey == QueryScoringPlan::ScoreKeyScale);

            SECTION("provider generation changed") {
                probe.current = false;
            }
            SECTION("the same Scene published a structural replacement") {
                const auto prior = scene->View().StructuralRevision();
                Runtime::SceneCommandBuffer commands;
                REQUIRE(commands.Create({}).IsValid());
                REQUIRE(scene->Commit(std::move(commands)).HasValue());
                CHECK(scene->View().StructuralRevision() != prior);
            }
            const auto stale = query->ReadDebugSnapshot(scene->View());
            REQUIRE(stale);
            CHECK(stale->stale);
            CHECK_FALSE(stale->candidates[0].point);
        }

        TEST_CASE("EQS debug inspection cannot run query phases through provider callbacks", "[unit][ai][eqs][debug]") {
            auto scene = MakeScene();
            const auto view = scene->View();
            ExecutionProbe probe;
            auto query = MakeExecution(probe, *scene, false, false, nullptr, {1, true});
            REQUIRE_FALSE(query->Sync(5));
            AiWorkBudget budget{32};
            bool entered{};
            probe.onCurrent = [&] {
                if (std::exchange(entered, true))
                    return;
                CHECK_FALSE(query->ReadDebugSnapshot(view));
                query->Advance(5, {budget, budget, budget});
                CHECK_FALSE(query->Sync(6, true));
            };
            const auto preview = query->ReadDebugSnapshot(view);
            REQUIRE(preview);
            CHECK(entered);
            CHECK_FALSE(preview->terminalStatus);
            CHECK(budget.Remaining() == 32);
            CHECK(probe.attempts == 0);
            CHECK(probe.polls == 0);

            probe.onCurrent = {};
            probe.onTestStart = [&] {
                CHECK_FALSE(query->ReadDebugSnapshot(view));
            };
            query->Advance(5, {budget, budget, budget});
            REQUIRE(probe.attempts == 1);
            probe.onCurrent = [&] {
                query->Cancel();
            };
            const auto cancelled = query->ReadDebugSnapshot(view);
            REQUIRE(cancelled);
            CHECK(cancelled->stale);
            CHECK(probe.cancelled == 1);
            REQUIRE(query->Sync(6));
            CHECK(query->Published()->status == QueryExecutionStatus::Cancelled);
        }

        TEST_CASE("EQS debug samples large sets evenly and redacts provider values", "[unit][ai][eqs][debug]") {
            auto scene = MakeScene();
            ExecutionProbe probe{.pointCount = 129, .filter = false};
            auto query = MakeExecution(probe, *scene, false, false, nullptr, {3});
            AiWorkBudget first{2'000};
            CHECK_FALSE(query->Sync(5));
            query->Advance(5, {first, first, first});
            CHECK_FALSE(query->Sync(6));
            const auto captured = query->ReadDebugSnapshot(scene->View());
            REQUIRE(captured);
            CHECK(captured->generated == 129);
            CHECK(captured->evaluated == 1);
            REQUIRE(captured->candidates.size() == 3);
            CHECK(captured->candidates[0].index == 0);
            CHECK(captured->candidates[1].index == 64);
            CHECK(captured->candidates[2].index == 128);
            for (const auto &candidate : captured->candidates)
                CHECK_FALSE(candidate.point);
            REQUIRE(captured->stages.size() == 1);
            CHECK(captured->stages[0].score.status == QueryScoreStatus::Filtered);
            CHECK(captured->stages[0].score.contribution == 0);
            CHECK(captured->winners.empty());
        }

        TEST_CASE("EQS debug retains only aggregate evidence for read-authorized outputs", "[unit][ai][eqs][debug]") {
            const bool filtered = GENERATE(false, true);
            auto scene = MakeScene();
            ExecutionProbe probe;
            if (filtered)
                probe.filter = false;
            const auto authorization = std::make_shared<BlackboardValueAuthorization>();
            auto query = MakeExecution(probe, *scene, false, false, nullptr, {2, true}, {}, {}, authorization);
            AiWorkBudget first{9}, second{2};
            CHECK_FALSE(query->Sync(5));
            query->Advance(5, {first, first, first});
            const auto active = query->ReadDebugSnapshot(scene->View());
            REQUIRE(active);
            CHECK(active->generated == 2);
            CHECK(active->candidates.empty());

            CHECK_FALSE(query->Sync(6));
            query->Advance(6, {second, second, second});
            REQUIRE(query->Sync(7));
            const auto captured = query->ReadDebugSnapshot(scene->View());
            REQUIRE(captured);
            CHECK(captured->terminalStatus == QueryExecutionStatus::Completed);
            CHECK(captured->evaluated == 2);
            CHECK(captured->winnerCount == (filtered ? 0 : 2));
            CHECK(captured->outcomeCounts == QueryDebugSnapshot{}.outcomeCounts);
            if (filtered) {
                REQUIRE(captured->failure);
                CHECK(captured->failure->reason == QueryScoreStatus::Filtered);
                CHECK_FALSE(captured->failure->candidateIndex);
            }
            CHECK(captured->candidates.empty());
            CHECK(captured->stages.empty());
            CHECK(captured->winners.empty());
            CHECK_FALSE(captured->stale);

            authorization->Revoke();
            const auto withdrawn = query->ReadDebugSnapshot(scene->View());
            REQUIRE(withdrawn);
            CHECK(withdrawn->stale);
            CHECK(withdrawn->candidates.empty());
            CHECK(withdrawn->stages.empty());
            CHECK(withdrawn->winners.empty());
        }

        TEST_CASE("EQS debug detects a replaced actor from the actual scene generation", "[unit][ai][eqs][debug]") {
            auto scene = MakeScene();
            const auto actor = scene->View().Find({2});
            REQUIRE(actor);
            ExecutionProbe probe{.actor = *actor};
            auto query = MakeExecution(probe, *scene, false, false, nullptr, {2, true});
            AiWorkBudget first{9};
            CHECK_FALSE(query->Sync(5));
            query->Advance(5, {first, first, first});
            REQUIRE(query->Sync(6));
            const auto current = query->ReadDebugSnapshot(scene->View());
            REQUIRE(current);
            CHECK_FALSE(current->stale);
            REQUIRE(current->candidates.size() == 1);
            CHECK(current->candidates[0].actor);
            CHECK_FALSE(current->candidates[0].point);

            Runtime::SceneCommandBuffer commands;
            commands.Destroy(*actor);
            REQUIRE(commands.Create({}).IsValid());
            const auto committed = scene->Commit(commands);
            REQUIRE(committed.HasValue());
            REQUIRE(committed.Value().created.size() == 1);
            const auto replacement = committed.Value().created[0].entity;
            CHECK(replacement != *actor);
            const auto stale = query->ReadDebugSnapshot(scene->View());
            REQUIRE(stale);
            CHECK(stale->stale);
            CHECK_FALSE(stale->candidates[0].point);
        }

        TEST_CASE("EQS dispatches authored stage order and scores by stable stage identity", "[unit][ai][eqs][execution]") {
            auto scene = MakeScene();
            ExecutionProbe probe;
            auto query = MakeExecution(probe, *scene, true);
            AiWorkBudget first{10}, second{1};
            CHECK_FALSE(query->Sync(5));
            query->Advance(5, {first, first, first});
            CHECK(probe.lastStage == MakeIdentity<QueryStageId>(18));
            CHECK_FALSE(query->Sync(6));
            query->Advance(6, {second, second, second});
            CHECK(probe.lastStage == MakeIdentity<QueryStageId>(16));
            REQUIRE(query->Sync(7, true));
            REQUIRE(query->Published());
            CHECK(query->Published()->status == QueryExecutionStatus::PartialSuccess);
            REQUIRE(query->Published()->winners.size() == 1);
            CHECK(query->Published()->winners[0].score.scoreKey == QueryScoringPlan::ScoreKeyScale / 2);
        }

        TEST_CASE("EQS only reports invalid scores for otherwise eligible candidates", "[unit][ai][eqs][execution]") {
            const auto filter = GENERATE(std::optional<bool>{true}, std::optional<bool>{false}, std::optional<bool>{});
            const auto filterHasLowerIdentity = GENERATE(true, false);
            CAPTURE(filter.has_value(), filter.value_or(false), filterHasLowerIdentity);
            auto scene = MakeScene();
            const auto lower = MakeIdentity<QueryStageId>(16);
            const auto higher = MakeIdentity<QueryStageId>(18);
            const auto filterStage = filterHasLowerIdentity ? lower : higher;
            const auto scoreStage = filterHasLowerIdentity ? higher : lower;
            ExecutionProbe probe{.pointCount = 1, .filter = filter, .filterOnlyStage = filterStage, .nonFiniteStage = scoreStage};
            auto query = MakeExecution(probe, *scene, true, false, nullptr, {1});
            AiWorkBudget budget{32};
            REQUIRE_FALSE(query->Sync(5));
            query->Advance(5, {budget, budget, budget});
            REQUIRE_FALSE(query->Sync(6));
            query->Advance(6, {budget, budget, budget});
            REQUIRE(query->Sync(7));

            const auto *result = query->Published();
            REQUIRE(result);
            auto reason = QueryScoreStatus::InvalidScore;
            if (filter == false)
                reason = QueryScoreStatus::Filtered;
            else if (!filter && filterHasLowerIdentity)
                reason = QueryScoreStatus::MissingSample;
            const bool invalidScore = reason == QueryScoreStatus::InvalidScore;
            CHECK(result->status == (invalidScore ? QueryExecutionStatus::Failed : QueryExecutionStatus::Completed));
            CHECK(result->evaluated == 1);
            CHECK(result->winners.empty());
            REQUIRE(result->failure);
            CHECK(result->failure->reason == reason);
            CHECK(result->failure->stage == (invalidScore ? scoreStage : filterStage));
            CHECK(result->failure->provider == ExecutionTestProvider());

            const auto debug = query->ReadDebugSnapshot(scene->View());
            REQUIRE(debug);
            const auto scored = std::ranges::find_if(debug->stages, [scoreStage](const QueryDebugStage &stage) {
                return stage.score.stage == scoreStage;
            });
            REQUIRE(scored != debug->stages.end());
            CHECK(scored->score.status == QueryScoreStatus::InvalidScore);
        }

        TEST_CASE("EQS rejects malformed candidates before testing or debug publication", "[unit][ai][eqs][execution][generator]") {
            auto scene = MakeScene();
            const auto actor = *scene->View().Find({2});
            ExecutionProbe probe;
            std::unique_ptr<QueryExecution> query;
            const auto *expected = &AIErrors::EnvironmentQuerySchemaInvalid;
            SECTION("a point generator reports an unwritten slot as a second point") {
                probe.failure = SourceFailure::IncompleteGeneration;
                query = MakeExecution(probe, *scene, false, false, nullptr, {2});
            }
            SECTION("a point generator returns an actor") {
                query = MakeExecution(probe, *scene, false, false, nullptr, {2});
                probe.actor = actor;
            }
            SECTION("an actor generator returns points") {
                probe.actor = actor;
                query = MakeExecution(probe, *scene, false, false, nullptr, {2});
                probe.actor.reset();
            }
            SECTION("an actor generator returns an entity from a retired generation") {
                auto stale = actor;
                ++stale.entity.generation;
                probe.actor = stale;
                query = MakeExecution(probe, *scene, false, false, nullptr, {2});
                expected = &AIErrors::EnvironmentQueryContextStale;
            }

            AiWorkBudget budget{32};
            REQUIRE_FALSE(query->Sync(5));
            query->Advance(5, {budget, budget, budget});
            REQUIRE(query->Sync(6));
            CHECK(probe.attempts == 0);
            const auto *published = query->Published();
            REQUIRE(published);
            CHECK(published->status == QueryExecutionStatus::Failed);
            CHECK(published->generated == 0);
            CHECK(published->winners.empty());
            REQUIRE(published->failure);
            CHECK(published->failure->phase == QueryFailurePhase::Generation);
            REQUIRE(published->error);
            CHECK(published->error->code.Value() == expected->code.Value());
            const auto debug = query->ReadDebugSnapshot(scene->View());
            REQUIRE(debug);
            CHECK(debug->candidates.empty());
        }

        TEST_CASE("EQS isolates generator admission and poll exceptions from other queries", "[unit][ai][eqs][execution]") {
            auto scene = MakeScene();
            for (const auto point : {SourceFailure::Generation, SourceFailure::Admission, SourceFailure::Poll, SourceFailure::UnknownPoll,
                                     SourceFailure::TypedAdmission}) {
                ExecutionProbe failing{.failure = point}, healthy;
                auto rejected = MakeExecution(failing, *scene, false, false, nullptr, {2});
                auto accepted = MakeExecution(healthy, *scene);
                AiWorkBudget firstFailure{9}, firstHealthy{9}, secondHealthy{2};
                REQUIRE_FALSE(rejected->Sync(5));
                REQUIRE_FALSE(accepted->Sync(5));
                REQUIRE_NOTHROW(rejected->Advance(5, {firstFailure, firstFailure, firstFailure}));
                accepted->Advance(5, {firstHealthy, firstHealthy, firstHealthy});
                REQUIRE(rejected->Sync(6));
                REQUIRE(rejected->Published());
                CHECK(rejected->Published()->status == QueryExecutionStatus::Failed);
                CHECK(rejected->Published()->winners.empty());
                REQUIRE(rejected->Published()->error);
                const auto &expected =
                    point == SourceFailure::TypedAdmission ? AIErrors::CapabilityUnavailable : AIErrors::EnvironmentQueryProviderFailed;
                CHECK(rejected->Published()->error->code.Value() == expected.code.Value());
                CHECK(rejected->Published()->error->domain.Value() == expected.domain.Value());
                REQUIRE(rejected->Published()->failure);
                const auto &diagnostic = *rejected->Published()->failure;
                const bool generating = point == SourceFailure::Generation;
                const bool starting = point == SourceFailure::TypedAdmission || point == SourceFailure::Admission;
                CHECK(diagnostic.phase == (generating ? QueryFailurePhase::Generation
                                           : starting ? QueryFailurePhase::TestStart
                                                      : QueryFailurePhase::TestCompletion));
                CHECK(diagnostic.candidateIndex == (generating ? std::nullopt : std::optional<std::uint32_t>{0}));
                CHECK(diagnostic.provider == (generating ? rejected->Published()->generator.provider : ExecutionTestProvider()));
                CHECK(diagnostic.stage == (generating ? rejected->Published()->generator.stage : MakeIdentity<QueryStageId>(16)));
                CHECK(diagnostic.reason ==
                      (point == SourceFailure::TypedAdmission ? QueryScoreStatus::ProviderUnavailable : QueryScoreStatus::ProviderFailed));
                const auto debug = rejected->ReadDebugSnapshot(scene->View());
                REQUIRE(debug);
                REQUIRE(debug->failure);
                CHECK(debug->failure->stage == diagnostic.stage);
                CHECK(debug->failure->provider == diagnostic.provider);
                CHECK(debug->failure->reason == diagnostic.reason);
                CHECK(failing.cancelled == ((point == SourceFailure::Poll || point == SourceFailure::UnknownPoll) ? 1 : 0));
                REQUIRE_FALSE(accepted->Sync(6));
                accepted->Advance(6, {secondHealthy, secondHealthy, secondHealthy});
                REQUIRE(accepted->Sync(7));
                CHECK(accepted->Published()->status == QueryExecutionStatus::Completed);
                CHECK(accepted->Published()->winners.size() == 2);
                CHECK_FALSE(rejected->Sync(7));
            }
        }

        TEST_CASE("EQS diagnostic allocation failure closes pending work and publishes one typed terminal", "[unit][ai][eqs][execution]") {
            auto scene = MakeScene();
            for (const auto point : {SourceFailure::DiagnosticPoll, SourceFailure::UnknownPoll}) {
                ExecutionProbe probe{.failure = point};
                auto query = MakeExecution(probe, *scene);
                AiWorkBudget first{9};
                REQUIRE_FALSE(query->Sync(5));
                query->Advance(5, {first, first, first});
                REQUIRE(probe.attempts == 1);
                const bool published = [&] {
                    Tests::AllocationProbe::ScopedFailure allocation;
                    return query->Sync(6);
                }();
                REQUIRE(published);
                const auto *result = query->Published();
                REQUIRE(result);
                CHECK(result->status == QueryExecutionStatus::Failed);
                CHECK(result->winners.empty());
                REQUIRE(result->error);
                CHECK(result->error->code.Value() == AIErrors::EnvironmentQueryProviderFailed.code.Value());
                CHECK(result->error->message.empty());
                CHECK(probe.cancelled == 1);
                query->Cancel();
                CHECK_FALSE(query->Sync(7));
                query.reset();
                CHECK(probe.cancelled == 1);
            }
        }

        TEST_CASE("EQS retires a pending provider when the publication window is missed", "[unit][ai][eqs][execution]") {
            auto scene = MakeScene();
            ExecutionProbe probe;
            auto query = MakeExecution(probe, *scene);
            AiWorkBudget first{9};
            CHECK_FALSE(query->Sync(5));
            query->Advance(5, {first, first, first});
            REQUIRE(query->Sync(9));
            REQUIRE(query->Published());
            CHECK(query->Published()->status == QueryExecutionStatus::TimedOut);
            CHECK(probe.polls == 0);
            CHECK(probe.cancelled == 1);
        }

    }  // namespace
}  // namespace Horo::AI
