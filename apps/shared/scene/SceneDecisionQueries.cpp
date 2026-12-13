#include "SceneDecisionQueries.h"

#include "Horo/AI/AIErrors.h"
#include "Horo/AI/BuiltinQuerySchema.h"
#include "Horo/AI/EnvironmentQueryCache.h"
#include "Horo/AI/EnvironmentQueryPerception.h"
#include "Horo/AI/EnvironmentQuerySourceCodec.h"
#include "Horo/Physics/PhysicsErrors.h"
#include "ProjectScenePerception.h"
#include "ScenePhysicsHost.h"

#include <algorithm>
#include <bit>
#include <new>
#include <string_view>
#include <utility>

namespace Horo::Application::Internal {
    namespace {
        using namespace AI;
        using Executor = Result<std::unique_ptr<IBehaviorTreeExecutor>>;
        using Execution = Result<std::unique_ptr<QueryExecution>>;

        /** @brief Retains the executor independently of the driver's weak phase inventory. */
        class OwnedQueryExecutor final : public IBehaviorTreeExecutor {
        public:
            explicit OwnedQueryExecutor(std::shared_ptr<DecisionQueryTask> task) : task_(std::move(task)) {}

            Result<AiTaskState> Start(const BehaviorTreeEvaluationContext &context,
                                      const AiTaskOperationContext &operation) noexcept override {
                return task_->Start(context, operation);
            }

            Result<AiTaskState> Resume(const BehaviorTreeEvaluationContext &context,
                                       const AiTaskOperationContext &operation) noexcept override {
                return task_->Resume(context, operation);
            }

            void Abort(const AiTaskOperationContext &operation, AiTaskCancellationReason reason) noexcept override {
                task_->Abort(operation, reason);
            }

            void Cleanup(const AiTaskOperationContext &operation, const AiTaskTerminalResult &result) noexcept override {
                task_->Cleanup(operation, result);
            }

            Result<bool> Check(const BehaviorTreeEvaluationContext &context) noexcept override {
                return task_->Check(context);
            }

            Result<void> Service(const BehaviorTreeEvaluationContext &context) noexcept override {
                return task_->Service(context);
            }

        private:
            std::shared_ptr<DecisionQueryTask> task_;
        };

        using Visibility = Result<std::optional<AI::QueryPhysicsVisibilityResult>>;

        /** @brief Leaves competing batches untouched and drains its own result before the Physics tick advances. */
        Visibility RunVisibilityBatch(Physics::PhysicsWorld &world, const Physics::PhysicsQueryEventCapability &capability,
                                      const AI::QueryPhysicsPublication &publication, AI::QueryStageId stage,
                                      std::span<const Physics::PhysicsRayQuery> rays, Physics::PhysicsQueryFilter filter) {
            AI::QueryPhysicsProbe probe;
            const auto admitted = probe.StartVisibility(capability, publication, stage, rays, filter);
            if (admitted.HasError())
                return Visibility::Failure(admitted.ErrorValue());
            if (!admitted.Value())
                return Visibility::Success(std::nullopt);
            // Drain this admitted batch while its exact tick still owns the native query publication.
            if (const auto processed = world.ProcessQueryBatch(); processed.HasError())
                return Visibility::Failure(processed.ErrorValue());
            const auto completed = probe.PollVisibility(publication);
            if (completed.HasError())
                return Visibility::Failure(completed.ErrorValue());
            if (!completed.Value())
                return Visibility::Failure(MakeError(AI::AIErrors::EnvironmentQueryProviderFailed));
            return completed;
        }

        /** @brief Reuses only successful provider evidence admitted for the same exact publication. */
        Visibility ReadVisibilityBatch(SceneDecisionVisibilityBatch &batches, Physics::PhysicsWorld &world,
                                       const Physics::PhysicsQueryEventCapability &capability, const SceneDecisionVisibilityKey &key,
                                       AI::QueryStageId stage, std::span<const Physics::PhysicsRayQuery> rays) {
            if (!stage.IsValid())
                return Visibility::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextInvalid));
            if (const auto clear = batches.Find(key, rays); !clear.empty()) {
                const auto &p = key.publication;
                if (const auto valid = capability.ValidateQueryPublication(p.sceneGeneration, p.completedTick, p.revision);
                    valid.HasError())
                    return Visibility::Failure(valid.ErrorValue());
                AI::QueryPhysicsVisibilityResult retained{.publication = p, .stage = stage, .count = clear.size()};
                std::ranges::copy(clear, retained.clear.begin());
                return Visibility::Success(retained);
            }
            auto completed = RunVisibilityBatch(world, capability, key.publication, stage, rays, key.filter);
            if (completed.HasValue() && completed.Value())
                batches.Store(key, rays, std::span{completed.Value()->clear}.first(completed.Value()->count));
            return completed;
        }

        constexpr auto Candidates = EnvironmentQuerySchemaLimits::MaximumResults;
        constexpr auto AgentUnits = Candidates * (3U + std::bit_width(Candidates));

        Result<void> RunDecisionPhase(AI::AiTaskScheduler &scheduler, const std::uint64_t tick) {
            const auto evaluated = scheduler.EvaluateAtDecision(tick);
            if (evaluated.HasError())
                return Result<void>::Failure(evaluated.ErrorValue());
            const auto committed = scheduler.CommitAtIntentDispatch(tick);
            return committed.HasValue() ? Result<void>::Success() : Result<void>::Failure(committed.ErrorValue());
        }

        bool HasLiveProvider(const AI::EnvironmentQueryPlan &plan) noexcept {
            return AI::UsesBuiltinPerceptionQuery(plan) || AI::UsesBuiltinPointVisibility(plan) || AI::UsesBuiltinPointNavigation(plan) ||
                   AI::UsesBuiltinNavigationSurface(plan);
        }

        /** @brief Checks whether the compiled plan uses only the native detached point program and built-in contexts. */
        bool IsBuiltinDetachedPointPlan(const AI::EnvironmentQueryPlan &plan, const AI::QuerySchemaRegistry &installed,
                                        const AI::QuerySchemaRegistry &builtin) noexcept {
            const auto stages = plan.Stages();
            if (stages.empty())
                return false;
            const auto *item = builtin.Find(plan.ResultSchema().itemType);
            const auto *generator = installed.Find(stages.front().generator);
            const auto *expected = builtin.Find(stages.front().generator);
            if (!item || item->kind != AI::QueryItemKind::Point || !generator || !expected || generator->origin != expected->origin ||
                generator->outputItemType != expected->outputItemType || generator->outputItemVersion != expected->outputItemVersion)
                return false;
            return std::ranges::all_of(stages.subspan(1), [&](const AI::QueryPlanStage &stage) {
                const auto *test = installed.Find(stage.test);
                const auto *standard = builtin.Find(stage.test);
                return test && standard && test->origin == standard->origin && test->inputItemType == standard->inputItemType &&
                       test->inputItemVersion == standard->inputItemVersion;
            }) && std::ranges::all_of(plan.RequiredContexts(), [&](const AI::QueryContextRequirement &requirement) {
                const auto *context = installed.Find(requirement.id);
                const auto *standard = builtin.Find(requirement.id);
                return context && standard && context->origin == standard->origin;
            });
        }

    }  // namespace

    /** @copydoc SceneDecisionQueries::Create */
    Result<std::shared_ptr<SceneDecisionQueries>> SceneDecisionQueries::Create(
        CookedSceneQueryPlanCatalog plans, std::shared_ptr<const AI::QuerySchemaRegistry> registry,
        const AI::AiTaskSchedulerSettings &settings, const std::size_t workUnitsLimit,
        const std::optional<AI::QueryResultCacheLimits> cacheLimits, std::shared_ptr<const AI::GameplayQueryTestRegistry> gameplayTests) {
        using Created = Result<std::shared_ptr<SceneDecisionQueries>>;
        if (!registry || plans.empty() || settings.evaluationsPerTick == 0 ||
            settings.evaluationsPerTick > AI::AiTaskSchedulerSettings::HardAgents || workUnitsLimit == 0 ||
            workUnitsLimit > AI::AiTaskSchedulerSettings::HardWorkUnits)
            return Created::Failure(MakeError(AI::AIErrors::SchedulerPolicyInvalid));
        const bool bestEffort = settings.mode == AI::AiSchedulingMode::BestEffort;
        if (bestEffort && cacheLimits) {
            if (auto admitted = AI::QueryResultCache::ValidateLimits(*cacheLimits); admitted.HasError())
                return Created::Failure(std::move(admitted).ErrorValue());
        }
        auto contexts = AI::QueryContextProviderRegistry::Capture({}, *registry);
        if (contexts.HasError())
            return Created::Failure(contexts.ErrorValue());
        try {
            auto owner = std::make_shared<SceneDecisionQueries>();
            if (const auto builtin = AI::CaptureBuiltinQuerySchema(); builtin.HasValue()) {
                for (const auto &[id, entry] : plans) {
                    if (!HasLiveProvider(*entry.plan) && IsBuiltinDetachedPointPlan(*entry.plan, *registry, builtin.Value()))
                        owner->inspectableDetachedPoints_.push_back(id);
                }
            }
            if (gameplayTests && std::ranges::any_of(plans, [&](const auto &entry) {
                return gameplayTests->UsesTests(*entry.second.plan);
            }))
                owner->gameplayTests_ = std::move(gameplayTests);
            owner->plans_ = std::move(plans);
            owner->registry_ = std::move(registry);
            owner->contexts_.emplace(std::move(contexts).Value());
            owner->maximumActive_ = settings.evaluationsPerTick;
            owner->workUnitsLimit_ = workUnitsLimit;
            owner->bestEffort_ = bestEffort;
            if (bestEffort)
                owner->cacheLimits_ = cacheLimits;
            owner->budgets_.resize(AI::MaximumAiSceneAgents);
            return Created::Success(std::move(owner));
        } catch (const std::bad_alloc &) {
            return Created::Failure(MakeError(AI::AIErrors::EnvironmentQueryLimitExceeded));
        }
    }

    /** @copydoc SceneDecisionQueries::BindQueryTask */
    Executor SceneDecisionQueries::BindQueryTask(const AI::BehaviorTreeExecutionPlan &tree,
                                                 const AI::DecisionNodeConfiguration &configuration) {
        if (scope_)
            return Executor::Failure(MakeError(AI::AIErrors::TaskContextInvalid));
        const auto property =
            std::ranges::find(configuration.properties, AI::BehaviorTreePropertyKind::QueryOutput, &AI::BehaviorTreeProperty::kind);
        const auto *output =
            property == configuration.properties.end() ? nullptr : std::get_if<AI::BehaviorTreeQueryOutput>(&property->value);
        if (!output)
            return Executor::Failure(MakeError(AI::AIErrors::EnvironmentQuerySchemaInvalid));
        const auto plan = plans_.find(output->query);
        if (plan == plans_.end())
            return Executor::Failure(MakeError(AI::AIErrors::EnvironmentQueryDescriptorUnavailable));
        const bool usesGameplay = gameplayTests_ && gameplayTests_->UsesTests(*plan->second.plan);
        if (usesGameplay && !gameplayTests_->IsCurrent())
            return Executor::Failure(MakeError(AI::AIErrors::EnvironmentQueryContextStale));
        const bool requiresBestEffort = (usesGameplay && !gameplayTests_->SupportsDeterministic(*plan->second.plan)) ||
                                        AI::UsesBuiltinPointVisibility(*plan->second.plan) ||
                                        AI::UsesBuiltinPointNavigation(*plan->second.plan);
        if (!bestEffort_ && requiresBestEffort)
            return Executor::Failure(MakeError(AI::AIErrors::EnvironmentQueryStageUnsupported));
        if (nextQueryOrder_ == 0)
            return Executor::Failure(MakeError(AI::AIErrors::EnvironmentQueryLimitExceeded));
        if (tasks_.size() == AI::AiTaskSchedulerSettings::HardAgents) {
            PruneExpiredTasks();
            if (tasks_.size() == AI::AiTaskSchedulerSettings::HardAgents)
                return Executor::Failure(MakeError(AI::AIErrors::EnvironmentQueryLimitExceeded));
        }
        auto task = AI::DecisionQueryTask::BindAuthored(configuration, *plan->second.plan, *registry_, tree, *this);
        if (task.HasError())
            return Executor::Failure(task.ErrorValue());
        auto retained = std::shared_ptr<AI::DecisionQueryTask>{std::move(task).Value()};
        auto executor = std::make_unique<OwnedQueryExecutor>(retained);
        if (tasks_.size() == activeOrder_.capacity()) {
            const auto capacity = std::max<std::size_t>(1, activeOrder_.capacity() * 2);
            activeOrder_.reserve(std::min(capacity, AI::AiTaskSchedulerSettings::HardAgents));
        }
        tasks_.push_back({retained, nextQueryOrder_++});
        return Executor::Success(std::move(executor));
    }

    /** @copydoc SceneDecisionQueries::Admit */
    Execution SceneDecisionQueries::Admit(const AI::DecisionQueryTaskDescriptor &descriptor, const AI::AiTaskOperationContext &operation,
                                          std::uint64_t submitted, std::uint64_t deadline) {
        if (!scope_ || submitted != scope_->tick)
            return Execution::Failure(MakeError(AI::AIErrors::TaskContextInvalid));
        if (scope_->active >= maximumActive_ || operation.agent.slot.index >= budgets_.size())
            return Execution::Failure(MakeError(AI::AIErrors::SchedulerBudgetExhausted));
        const auto plan = plans_.find(descriptor.query);
        if (plan == plans_.end())
            return Execution::Failure(MakeError(AI::AIErrors::EnvironmentQueryDescriptorUnavailable));
        auto admitted = AdmitPlan(plan->second, operation, submitted, deadline);
        if (admitted.HasValue())
            ++scope_->active;
        return admitted;
    }

    /** @copydoc SceneDecisionQueries::AdmitPlan */
    Execution SceneDecisionQueries::AdmitPlan(const CookedSceneQueryPlan &plan, const AiTaskOperationContext &operation,
                                              const std::uint64_t submitted, const std::uint64_t deadline) {
        const auto owner = scope_->runtime.ResolveDecisionQueryOwnerAtSafePoint(operation.agent);
        if (owner.HasError())
            return Execution::Failure(owner.ErrorValue());
        AI::QueryContextCapture capture;
        AI::QueryContextCaptureSource source{.querier = owner.Value(), .executionRevision = submitted};
        const bool perception = AI::UsesBuiltinPerceptionQuery(*plan.plan);
        if (!perception) {
            const auto position = CaptureProjectSceneWorldPosition(scope_->scene, owner.Value(), scope_->origin);
            if (position.HasError())
                return Execution::Failure(position.ErrorValue());
            source.querierLocation = position.Value();
        }
        const auto contexts = capture.Capture(*plan.plan, *registry_, *contexts_, scope_->scene, source);
        if (contexts.HasError())
            return Execution::Failure(contexts.ErrorValue());
        AI::QueryExecutionInputs inputs{operation.agent, contexts.Value(), operation.ownerCancellation};
        AI::QueryExecutionSettings settings{.submittedTick = submitted,
                                            .deadlineTick = deadline,
                                            .maximumCandidates = Candidates,
                                            .bestCount = 1};
        if (inspection_ && inspection_->agent == operation.agent && inspection_->query == plan.plan->Id())
            settings.debugCapture = {.maximumSamples = 16, .includeWorldPoints = true};
        const bool usesGameplay = gameplayTests_ && gameplayTests_->UsesTests(*plan.plan);
        if (usesGameplay || AI::UsesBuiltinPointVisibility(*plan.plan) || AI::UsesBuiltinPointNavigation(*plan.plan))
            return AdmitPointProviderPlan(*plan.plan, owner.Value(), std::move(inputs), settings);
        if (AI::UsesBuiltinNavigationSurface(*plan.plan))
            return AI::AdmitBuiltinNavigationSurfaceQuery(*plan.plan, *registry_, scope_->scene, owner.Value(), std::move(inputs), settings,
                                                          *this);
        if (!perception)
            return AI::AdmitBuiltinPointQuery(*plan.plan, *registry_, scope_->scene, std::move(inputs), settings,
                                              {cache_, plan.digest, settings.debugCapture.maximumSamples != 0});

        auto observations = scope_->runtime.CaptureQueryPerceptionAtSafePoint(scope_->scene, operation.agent);
        if (observations.HasError())
            return Execution::Failure(std::move(observations).ErrorValue());
        return AI::AdmitBuiltinPerceptionQuery(*plan.plan, *registry_, std::move(inputs), std::move(observations).Value(), settings);
    }

    /** @copydoc SceneDecisionQueries::AdmitPointProviderPlan */
    Execution SceneDecisionQueries::AdmitPointProviderPlan(const AI::EnvironmentQueryPlan &plan, Runtime::EntityRef querier,
                                                           AI::QueryExecutionInputs inputs, AI::QueryExecutionSettings settings) {
        std::optional<AI::LivePointQueryGenerator> live;
        if (AI::UsesBuiltinNavigationSurface(plan)) {
            auto bound = AI::CaptureBuiltinNavigationSurfaceGenerator(plan, *registry_, scope_->scene, querier, inputs, settings, *this);
            if (bound.HasError())
                return Execution::Failure(bound.ErrorValue());
            live.emplace(std::move(bound).Value());
        }
        const auto *generator = live ? &*live : nullptr;

        std::array<AI::PreparedPointQueryTest, AI::EnvironmentQuerySchemaLimits::Stages - 1> tests;
        std::size_t count{};
        // Visibility leads generation so it can retain the exact ordered batch for its Physics request.
        if (AI::UsesBuiltinPointVisibility(plan)) {
            auto visibility =
                AI::PrepareBuiltinPointVisibilityTest(plan, *registry_, scope_->scene, querier, inputs, settings, *this, generator);
            if (visibility.HasError())
                return Execution::Failure(visibility.ErrorValue());
            tests[count++] = std::move(visibility).Value();
        }
        if (AI::UsesBuiltinPointNavigation(plan)) {
            auto navigation =
                AI::PrepareBuiltinPointNavigationTest(plan, *registry_, scope_->scene, querier, inputs, settings, *this, generator);
            if (navigation.HasError())
                return Execution::Failure(navigation.ErrorValue());
            tests[count++] = std::move(navigation).Value();
        }
        if (gameplayTests_) {
            for (const auto &stage : plan.Stages().subspan(1)) {
                if (!gameplayTests_->Contains(stage.test))
                    continue;
                auto gameplay =
                    AI::PrepareGameplayPointTest(plan, stage.id, *registry_, scope_->scene, inputs, settings, gameplayTests_, generator);
                if (gameplay.HasError())
                    return Execution::Failure(gameplay.ErrorValue());
                tests[count++] = std::move(gameplay).Value();
            }
        }
        const auto mode = bestEffort_ ? AI::QueryExecutionMode::AdaptiveRealtime : AI::QueryExecutionMode::DeterministicWorkUnits;
        return AI::AdmitBuiltinPointProviderQuery(plan, *registry_, scope_->scene, std::move(inputs), settings,
                                                  std::span{tests}.first(count), generator, mode);
    }

    /** @copydoc SceneDecisionQueries::PrepareVisibilityCapability */
    Result<void> SceneDecisionQueries::PrepareVisibilityCapability(Physics::PhysicsWorld &world) {
        if (visibilityScene_.SameIncarnation(scope_->scene) && visibility_.Identity().world == world.Identity())
            return Result<void>::Success();
        auto capability = world.IssueQueryEventCapability();
        if (capability.HasError())
            return Result<void>::Failure(std::move(capability).ErrorValue());
        visibility_ = std::move(capability).Value();
        visibilityScene_ = scope_->scene;
        return Result<void>::Success();
    }

    /** @copydoc SceneDecisionQueries::RetainsVisibilityAuthority */
    bool SceneDecisionQueries::RetainsVisibilityAuthority(const Runtime::RuntimeSceneView &scene,
                                                          const QueryPhysicsPublication &publication) const noexcept {
        if (!scope_ || !scope_->physics || !visibilityScene_.SameIncarnation(scene) || !scope_->scene.SameIncarnation(scene))
            return false;
        const auto identity = visibility_.Identity();
        if (identity.world != publication.identity.world || identity.capabilityGeneration != publication.identity.capabilityGeneration)
            return false;
        try {
            const auto scope = scope_->physics->Borrow();
            if (scope.HasError() || scope.Value().scene.value != publication.sceneGeneration ||
                scope.Value().physics.Identity() != identity.world)
                return false;
            const auto tick = scope.Value().physics.PublishedTick();
            return visibility_.ValidateQueryPublication(publication.sceneGeneration, tick.completedTick, tick.publicationRevision)
                .HasValue();
        } catch (const std::bad_alloc &) {
            return false;
        }
    }

    /** @copydoc SceneDecisionQueries::CaptureVisibility */
    Result<std::optional<QueryPhysicsVisibilityResult>> SceneDecisionQueries::CaptureVisibility(
        const QueryPhysicsVisibilityRequest &request) {
        using Captured = Result<std::optional<QueryPhysicsVisibilityResult>>;
        if (!scope_ || !scope_->physics)
            return Captured::Failure(MakeError(Physics::PhysicsErrors::CapabilityUnavailable));
        auto projected = ProjectQueryPhysicsVisibilityRays(request, scope_->origin);
        if (projected.HasError())
            return Captured::Failure(std::move(projected).ErrorValue());
        const auto native = scope_->physics->Borrow();
        if (native.HasError())
            return Captured::Failure(native.ErrorValue());
        const auto &binding = native.Value();
        if (binding.scene != scope_->scene.RuntimeId())
            return Captured::Failure(MakeError(Physics::PhysicsErrors::QuerySnapshotStale));
        const auto body = scope_->physics->ResolveRigidBody(scope_->scene, request.querier);
        if (body.HasError())
            return Captured::Failure(body.ErrorValue());
        if (auto capability = PrepareVisibilityCapability(binding.physics); capability.HasError())
            return Captured::Failure(std::move(capability).ErrorValue());

        const auto tick = binding.physics.PublishedTick();
        const QueryPhysicsPublication publication{visibility_.Identity(), binding.scene.value, tick.publicationRevision,
                                                  tick.completedTick};
        QueryPhysicsVisibilityResult result{.publication = publication, .stage = request.stage, .count = request.points.size()};
        std::fill_n(result.clear.begin(), result.count, true);
        const auto &rays = projected.Value();
        if (rays.count == 0) {
            const auto valid =
                visibility_.ValidateQueryPublication(publication.sceneGeneration, publication.completedTick, publication.revision);
            return valid.HasValue() ? Captured::Success(result) : Captured::Failure(valid.ErrorValue());
        }
        const Physics::PhysicsQueryFilter filter{.channel = request.channel, .excludedBody = body.Value(), .blockingOnly = true};
        auto &batches = scope_->visibilityBatches;
        if (!batches)
            batches.emplace();
        const auto completed = ReadVisibilityBatch(*batches, binding.physics, visibility_, {publication, filter}, request.stage,
                                                   std::span{rays.rays}.first(rays.count));
        if (completed.HasError() || !completed.Value())
            return completed;
        for (std::size_t index = 0; index < rays.count; ++index)
            result.clear[rays.indices[index]] = completed.Value()->clear[index];
        return Captured::Success(result);
    }

    /** @copydoc SceneDecisionQueries::PublishOutputs */
    Result<void> SceneDecisionQueries::PublishOutputs(TickScope &scope) {
        for (const auto &entry : tasks_) {
            const auto task = entry.task.lock();
            if (!task || !task->ActiveAgent().IsValid())
                continue;
            std::optional<AI::DecisionQueryPublication> publication;
            const auto observe = replayTick_ == scope.tick && replayAgent_ == task->ActiveAgent();
            const auto synced =
                scope.runtime.SyncDecisionQueryAtBlackboardSync(*task, scope.scene, scope.tick, observe ? &publication : nullptr);
            if (publication) {
                if (replayCount_ < replayPublications_.size())
                    replayPublications_[replayCount_++] = *publication;
                else
                    replayOverflow_ = true;
            }
            if (synced.HasError() && synced.ErrorValue().code.Value() != AI::AIErrors::EnvironmentQueryContextStale.code.Value())
                return Result<void>::Failure(synced.ErrorValue());
            InspectOutput(*task, scope.scene);
            scope.active += task->ActiveAgent().IsValid();
        }
        return Result<void>::Success();
    }

    const CookedSceneQueryPlan *SceneDecisionQueries::InspectablePlan(const AI::QueryId query) const noexcept {
        const auto plan = plans_.find(query);
        if (plan == plans_.end())
            return nullptr;
        const auto &compiled = *plan->second.plan;
        if (gameplayTests_ && gameplayTests_->UsesTests(compiled))
            return gameplayTests_->CanEvaluate() ? &plan->second : nullptr;
        return HasLiveProvider(compiled) || std::ranges::binary_search(inspectableDetachedPoints_, query) ? &plan->second : nullptr;
    }

    std::optional<Sha256Digest> SceneDecisionQueries::ResolveInspectionSource(const AI::EnvironmentQueryAsset &source) const {
        const auto *plan = InspectablePlan(source.Id());
        if (!plan)
            return std::nullopt;
        const auto encoded = AI::EnvironmentQueryCookedCodec::Encode(source, *registry_);
        if (encoded.HasError() || ComputeSha256(std::as_bytes(std::span{encoded.Value()})) != plan->digest)
            return std::nullopt;
        return plan->digest;
    }

    bool SceneDecisionQueries::SelectInspection(std::optional<SceneQueryInspectionSelection> selection) noexcept {
        if (selection) {
            const auto *plan = InspectablePlan(selection->query);
            if (!selection->agent.IsValid() || !plan || plan->digest != selection->cooked)
                selection.reset();
        }
        if (inspection_ != selection)
            pendingInspection_.reset();
        inspection_ = selection;
        return inspection_.has_value();
    }

    std::shared_ptr<const AI::QueryDebugSnapshot> SceneDecisionQueries::TakeInspection() noexcept {
        return std::exchange(pendingInspection_, nullptr);
    }

    void SceneDecisionQueries::InspectOutput(const AI::DecisionQueryTask &task, const Runtime::RuntimeSceneView &scene) {
        if (!inspection_ || pendingInspection_ || task.ActiveAgent() != inspection_->agent)
            return;
        try {
            if (auto sample = task.InspectQuery(inspection_->query, scene))
                pendingInspection_ = std::make_shared<const AI::QueryDebugSnapshot>(std::move(*sample));
        } catch (const std::bad_alloc &) {
            // Debug sampling must not change the outcome of the Decision tick.
        }
    }

    /** @copydoc SceneDecisionQueries::ArmReplay */
    void SceneDecisionQueries::ArmReplay(const AI::AgentHandle agent, const std::uint64_t tick) noexcept {
        replayAgent_ = agent;
        replayTick_ = tick;
        replayCount_ = 0;
        replayOverflow_ = false;
    }

    /** @copydoc SceneDecisionQueries::ReadReplay */
    Result<std::span<const AI::DecisionQueryPublication>> SceneDecisionQueries::ReadReplay(const std::uint64_t tick) const {
        using Replay = Result<std::span<const AI::DecisionQueryPublication>>;
        if (tick == 0 || tick != replayTick_ || replayOverflow_)
            return Replay::Failure(MakeError(AI::AIErrors::EnvironmentQueryLimitExceeded));
        return Replay::Success(std::span{replayPublications_}.first(replayCount_));
    }

    /** @copydoc SceneDecisionQueries::ReplayProfile */
    Sha256Digest SceneDecisionQueries::ReplayProfile() const noexcept {
        Sha256Builder hash;
        constexpr std::string_view scheduleContract{"horo.scene-query.budget-order.v5"};
        (void)hash.Update(std::as_bytes(std::span{scheduleContract.data(), scheduleContract.size()}));
        for (const auto &entry : plans_)
            (void)hash.Update(std::as_bytes(std::span{entry.second.digest.bytes}));
        // Non-default budgets add a canonical 32-bit suffix.
        if (workUnitsLimit_ != AI::AiTaskSchedulerSettings::HardWorkUnits) {
            const std::array encoded{std::byte(workUnitsLimit_ >> 24U), std::byte(workUnitsLimit_ >> 16U), std::byte(workUnitsLimit_ >> 8U),
                                     std::byte(workUnitsLimit_)};
            (void)hash.Update(encoded);
        }
        return hash.Finalize();
    }

    /** @copydoc SceneDecisionQueries::AdvanceQueries */
    void SceneDecisionQueries::AdvanceQueries(std::uint64_t tick) {
        activeOrder_.clear();
        for (std::size_t index = 0; index < tasks_.size(); ++index) {
            const auto &entry = tasks_[index];
            if (const auto task = entry.task.lock()) {
                const auto owner = task->ActiveAgent();
                if (owner.IsValid())
                    activeOrder_.push_back({owner, entry.order, index});
            }
        }
        std::ranges::sort(activeOrder_);
        AI::AiWorkBudget global{workUnitsLimit_};
        lastGroupConsumer_ = AdvanceSceneQueryGroups(activeOrder_, lastGroupConsumer_, [this, tick, &global](auto owner, auto group) {
            return AdvanceQueryGroup(owner, group, tick, global);
        });
    }

    /** @copydoc SceneDecisionQueries::AdvanceQueryGroup */
    bool SceneDecisionQueries::AdvanceQueryGroup(AI::AgentHandle owner, std::span<const SceneQueryOccurrence> group, std::uint64_t tick,
                                                 AI::AiWorkBudget &global) {
        auto &budget = budgets_[owner.slot.index];
        if (budget.owner != owner)
            budget = {.owner = owner};
        if (budget.tick != tick) {
            budget.tick = tick;
            budget.remaining = AgentUnits;
        }
        AI::AiWorkBudget agent{budget.remaining};
        const auto beforeGroup = global.Remaining();
        const auto occurrenceOrder = [](const SceneQueryOccurrence &row) {
            return row.order;
        };
        budget.lastConsumer = AdvanceSceneQueryBudgetOrder(group, budget.lastConsumer, occurrenceOrder,
                                                           [this, owner, tick, &agent, &global](const auto &row) {
            const auto task = tasks_[row.index].task.lock();
            if (!task || task->ActiveAgent() != owner)
                return false;
            AI::AiWorkBudget query{AgentUnits};
            const auto before = global.Remaining();
            task->AdvanceQuery(tick, {query, agent, global});
            return global.Remaining() < before;
        });
        budget.remaining = agent.Remaining();
        return global.Remaining() < beforeGroup;
    }

    void SceneDecisionQueries::PruneExpiredTasks() {
        std::erase_if(tasks_, [](const auto &entry) {
            return entry.task.expired();
        });
    }

    std::optional<AI::QueryNavigationAccess> SceneDecisionQueries::ReadQueryNavigation(const Runtime::RuntimeSceneView &scene,
                                                                                       const Runtime::EntityRef querier) const noexcept {
        if (!scope_ || !scope_->navigation.read || !scope_->scene.SameIncarnation(scene))
            return std::nullopt;
        return scope_->navigation.read(scope_->navigation.owner, scene, querier, scope_->tick);
    }

    /** @copydoc SceneDecisionQueries::UsesNavigation */
    bool SceneDecisionQueries::UsesNavigation() const noexcept {
        return std::ranges::any_of(plans_, [](const auto &entry) {
            return AI::UsesBuiltinPointNavigation(*entry.second.plan) || AI::UsesBuiltinNavigationSurface(*entry.second.plan);
        });
    }

    /** @copydoc SceneDecisionQueries::RunAtFixedTick */
    Result<void> SceneDecisionQueries::RunAtFixedTick(AI::AiSceneRuntime &runtime, const Runtime::RuntimeSceneView &scene,
                                                      Math::WorldCoordinate64 origin, std::uint64_t tick, ScenePhysicsHost *physics,
                                                      SceneQueryNavigationSource navigation, SceneQueryDecisionPhase decision) {
        if (scope_ || !scene.IsCurrent() || tick == 0)
            return Result<void>::Failure(MakeError(AI::AIErrors::TaskContextInvalid));
        pendingInspection_.reset();
        if (auto prepared = PrepareCache(scene); prepared.HasError())
            return prepared;
        PruneExpiredTasks();
        TickScope current{runtime, scene, origin, tick, physics, navigation};

        struct Reset final {
            TickScope *&slot;

            ~Reset() {
                slot = nullptr;
            }
        } reset{scope_};

        scope_ = &current;
        const auto scheduler = runtime.TaskSchedulerAtSafePoint();
        if (scheduler.HasError())
            return Result<void>::Failure(scheduler.ErrorValue());
        if (auto published = PublishOutputs(current); published.HasError())
            return published;
        if (auto evaluated =
                decision.run ? decision.run(decision.owner, *scheduler.Value(), tick) : RunDecisionPhase(*scheduler.Value(), tick);
            evaluated.HasError())
            return evaluated;
        AdvanceQueries(tick);
        return Result<void>::Success();
    }

    Result<void> SceneDecisionQueries::PrepareCache(const Runtime::RuntimeSceneView &scene) {
        if (!cacheLimits_ || (cache_ && cache_->IsFor(scene)))
            return Result<void>::Success();
        cache_.reset();
        auto created = AI::QueryResultCache::Create(scene, *cacheLimits_);
        if (created.HasError())
            return Result<void>::Failure(created.ErrorValue());
        try {
            cache_ = std::make_shared<AI::QueryResultCache>(std::move(created).Value());
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(MakeError(AI::AIErrors::EnvironmentQueryLimitExceeded));
        }
        return Result<void>::Success();
    }
}  // namespace Horo::Application::Internal
