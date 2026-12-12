#include "Horo/AI/AISceneActivation.h"

#include "AISceneRuntimeDetail.h"
#include "Horo/AI/AIErrors.h"
#include "Horo/AI/AIRuntimeCapability.h"
#include "Horo/AI/DecisionGraphCompiler.h"
#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"

#include <algorithm>
#include <functional>
#include <limits>
#include <memory>
#include <new>
#include <ranges>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Horo::AI {
    namespace {
        /** @brief Detaches diagnostics and their nested storage in the original scene-owner image before module unload. */
        std::shared_ptr<const Telemetry::OperationContext> CaptureHostDiagnostics(const Telemetry::OperationContext &context) {
            const auto fields = context.diagnosticContext.Fields();
            auto diagnosticContext = context.diagnosticContext.IsIsolationBoundary()
                                         ? Log::LogContextSnapshot::Isolated({fields.begin(), fields.end()})
                                         : Log::LogContextSnapshot{{fields.begin(), fields.end()}};
            return std::make_shared<const Telemetry::OperationContext>(context.operationId, context.parentOperationId,
                                                                       std::move(diagnosticContext));
        }

        template <typename T> [[nodiscard]] Result<T> Failure(const ErrorCodeDescriptor &descriptor, std::string message) {
            return Result<T>::Failure(MakeError(descriptor, std::move(message)));
        }

        [[nodiscard]] Result<void> Failure(const ErrorCodeDescriptor &descriptor, std::string message) {
            return Result<void>::Failure(MakeError(descriptor, std::move(message)));
        }

        using Detail::AgentRuntimeState;
        using Detail::CancelOwnedWork;
        using Detail::EntityRefHash;
        using Detail::FindAgent;
        using Detail::ShutdownStateContents;

        /** @brief Withdraws the exact generation before cancellation callbacks can complete its tasks or replace the Scene. */
        void StopAgent(std::shared_ptr<Detail::AiSceneRuntimeState> state, AgentRuntimeState &slot, AiAgentActivationState terminal) {
            AgentRuntimeState detached{.record = slot.record,
                                       .blackboard = std::move(slot.blackboard),
                                       .task = std::move(slot.task),
                                       .sensing = std::move(slot.sensing),
                                       .cancellation = slot.cancellation};
            slot.record.state = terminal;
            slot.record.hasBlackboard = false;
            slot.record.stagedCapabilities = {};
            slot.retired = terminal == AiAgentActivationState::Retired;
            ++state->revision;
            detached.cancellation.RequestCancellation();
            // The scheduler and its provider may reenter the host. Only detached storage is safe after this call.
            if (state->scheduler)
                static_cast<void>(state->scheduler->Unregister(detached.record.handle));
            CancelOwnedWork(detached);
        }

        /** @brief Copies the agent record with the task lifecycle's current execution state. */
        [[nodiscard]] AiAgentRuntimeRecord InspectRecord(const AgentRuntimeState &slot) {
            auto record = slot.record;
            record.hasRunningTask = slot.task && slot.task->State() == AiTaskState::Running;
            return record;
        }

        [[nodiscard]] const AiControllerDescriptor *FindDescriptor(const std::span<const AiControllerDescriptor> descriptors,
                                                                   const ControllerTypeId controller) noexcept {
            const auto found = std::ranges::find(descriptors, controller, &AiControllerDescriptor::controller);
            return found == descriptors.end() ? nullptr : std::to_address(found);
        }

        [[nodiscard]] bool HasCapabilities(const AiCapabilitySet available, const AiCapabilitySet required) noexcept {
            return (required.bits & ~available.bits) == 0;
        }

        [[nodiscard]] Result<AiSceneActivationBinding> MakeBinding(const Runtime::RuntimeSceneView &scene) {
            if (!scene.IsCurrent() || !scene.RuntimeId().IsValid())
                return Failure<AiSceneActivationBinding>(AIErrors::SceneActivationInvalid,
                                                         "The RuntimeScene view is stale or has no valid runtime identity.");
            const auto incarnation = AiRuntimeIncarnation::Create(scene.RuntimeId().value);
            if (incarnation.HasError())
                return Result<AiSceneActivationBinding>::Failure(incarnation.ErrorValue());
            return Result<AiSceneActivationBinding>::Success(
                AiSceneActivationBinding{.incarnation = incarnation.Value(), .scene = scene.RuntimeId()});
        }

        /** @brief Binds cooked plans for the restored active population, including agents authored to start manually. */
        Result<void> BindRestoredCookedPlans(std::span<AgentRuntimeState> agents, std::span<const AiControllerDescriptor> descriptors) {
            for (auto &agent : agents) {
                if (agent.record.state != AiAgentActivationState::Active) {
                    agent.cookedPlan.reset();
                    continue;
                }
                const auto *descriptor = FindDescriptor(descriptors, agent.record.controller->controller);
                if (!descriptor)
                    return Result<void>::Failure(MakeError(AIErrors::ControllerDescriptorMissing));
                agent.cookedPlan = descriptor->cookedPlan;
            }
            return Result<void>::Success();
        }
    }  // namespace

    namespace Detail {
        /** @copydoc AiSceneRuntimeState::AiSceneRuntimeState */
        AiSceneRuntimeState::AiSceneRuntimeState() noexcept : captureDiagnostics(&CaptureHostDiagnostics) {}

        /** @copydoc EntityRefHash::operator() */
        std::size_t EntityRefHash::operator()(const Runtime::EntityRef &entity) const noexcept {
            std::size_t result = std::hash<std::uint64_t>{}(entity.runtime.value);
            result ^=
                std::hash<std::uint32_t>{}(entity.entity.index) + static_cast<std::size_t>(0x9e3779b9U) + (result << 6U) + (result >> 2U);
            result ^= std::hash<std::uint32_t>{}(entity.entity.generation) + static_cast<std::size_t>(0x9e3779b9U) + (result << 6U) +
                      (result >> 2U);
            return result;
        }

        /** @copydoc CancelOwnedWork */
        void CancelOwnedWork(AgentRuntimeState &agent) noexcept {
            agent.cancellation.RequestCancellation();
            agent.sensing.reset();
            if (agent.task) {
                (void)agent.task->RequestCancellation(AiTaskCancellationReason::OwnerShutdown);
                (void)agent.task->RetireAgentGeneration();
                if (const Result<bool> claimed = agent.task->ClaimCleanup(); claimed.HasValue() && claimed.Value())
                    (void)agent.task->CompleteCleanup();
                agent.task.reset();
            }
            if (agent.blackboard) {
                (void)agent.blackboard->TeardownAtBlackboardSync();
                agent.blackboard.reset();
            }
            agent.record.hasBlackboard = false;
            agent.record.stagedCapabilities = {};
        }

        /** @copydoc FindAgent */
        AgentRuntimeState *FindAgent(AiSceneRuntimeState &state, const AgentHandle handle) noexcept {
            if (!handle.IsValid() || handle.incarnation != state.binding.incarnation || handle.slot.index >= state.agents.size())
                return nullptr;
            AgentRuntimeState &candidate = state.agents[handle.slot.index];
            if (candidate.retired || candidate.record.handle != handle)
                return nullptr;
            return &candidate;
        }

        /** @copydoc ValidateCurrentCookedDecisions */
        Result<void> ValidateCurrentCookedDecisions(const std::span<const AgentRuntimeState> agents) {
            if (std::ranges::any_of(agents, [](const auto &agent) {
                return agent.cookedPlan && !agent.cookedPlan->IsCurrent();
            }))
                return Result<void>::Failure(
                    MakeError(AIErrors::ControllerDescriptorIncompatible, "AI cooked decision provider retired before Scene publication."));
            return Result<void>::Success();
        }

        /** @copydoc ShutdownStateContents */
        void ShutdownStateContents(AiSceneRuntimeState &state) noexcept {
            state.closed = true;
            if (state.scheduler)
                state.scheduler->Shutdown();
            for (AgentRuntimeState &agent : state.agents)
                CancelOwnedWork(agent);
            state.agents.clear();
            state.agentsByOwner.clear();
            state.perceptionExecution.reset();
            state.perceptionSpatial = nullptr;
        }
    }  // namespace Detail

    namespace {
        [[nodiscard]] Result<void> ValidateSceneInputs(const std::span<const AiSceneAgentDescriptor> agents,
                                                       const std::span<const AiControllerDescriptor> descriptors,
                                                       const AiSceneActivationBinding binding) {
            try {
                std::vector<AiSceneComponentView> views;
                views.reserve(agents.size());
                {
                    std::unordered_set<std::uint64_t> descriptorTypes;
                    descriptorTypes.reserve(descriptors.size());
                    for (const AiControllerDescriptor &descriptor : descriptors) {
                        if (const Result<void> valid = ValidateAiControllerDescriptor(descriptor); valid.HasError())
                            return Result<void>::Failure(valid.ErrorValue());
                        if (!descriptorTypes.insert(descriptor.controller.Value()).second)
                            return Failure(AIErrors::DescriptorConflict,
                                           "AI controller descriptor identities must be unique in one activation catalog.");
                    }
                }
                {
                    std::unordered_set<Runtime::EntityRef, EntityRefHash> owners;
                    owners.reserve(agents.size());
                    for (const AiSceneAgentDescriptor &agent : agents) {
                        views.push_back({.agent = &agent.agent, .controller = agent.controller ? &*agent.controller : nullptr});
                        if (!agent.owner.IsValid() || agent.owner.runtime != binding.scene || !owners.insert(agent.owner).second)
                            return Failure(AIErrors::SceneActivationInvalid,
                                           "AI scene agents must reference unique live entity generations.");
                    }
                }
                return ValidateAiSceneComponents(views);
            } catch (const std::bad_alloc &) {
                return Failure(AIErrors::AgentCapacityExceeded, "AI scene admission could not allocate bounded validation storage.");
            }
        }

        /** @brief Admitted schema metadata retained even while an agent is disabled. */
        struct AgentSchemaPublication final {
            std::shared_ptr<const BlackboardSchema> schema;
            BlackboardInstanceBinding binding;
        };

        /** @brief Resolves an inert controller schema without activating the agent or mutating any catalog. */
        [[nodiscard]] AgentSchemaPublication ResolveAgentSchema(const AiControllerDescriptor *descriptor,
                                                                const std::optional<AiControllerComponent> &controller,
                                                                const AgentHandle handle) {
            if (descriptor == nullptr || !controller || ValidateAiControllerBinding(*controller, *descriptor).HasError())
                return {};
            const auto schema = descriptor->blackboardSchema;
            return {.schema = schema,
                    .binding = {.agent = handle,
                                .schema = schema->Identity(),
                                .schemaVersion = schema->Version(),
                                .schemaGeneration = 1,
                                .instanceGeneration = 1}};
        }

        [[nodiscard]] Result<void> PrepareAgentRuntimeState(const AiSceneActivationBinding binding, const AiSceneAgentDescriptor &input,
                                                            const std::span<const AiControllerDescriptor> descriptors,
                                                            const AiSceneRuntimeSettings &settings, const std::uint32_t slotIndex,
                                                            std::optional<AgentRuntimeState> &prepared,
                                                            const std::uint32_t generation = 1) {
            prepared.reset();
            const bool sceneStartup = input.agent.enabled && input.agent.startupPolicy == AiStartupPolicy::OnSceneActivation;
            const bool controllerStartup =
                input.controller && input.controller->enabled && input.controller->startupPolicy == AiStartupPolicy::OnSceneActivation;
            const AgentHandle handle{binding.incarnation, Horo::Handle<AgentHandleTag>{slotIndex, generation}};
            const AiControllerDescriptor *descriptor =
                input.controller ? FindDescriptor(descriptors, input.controller->controller) : nullptr;
            const bool shouldStart = sceneStartup && controllerStartup;
            const bool needsPerception = input.controller && input.controller->requiredCapabilities.Contains(AiCapability::Perception);
            const auto authoredEndpoints = needsPerception && descriptor ? descriptor->perceptionEndpoints : nullptr;
            if (shouldStart && descriptor) {
                if (const auto valid = ValidateAiControllerBinding(*input.controller, *descriptor); valid.HasError())
                    return valid;
            }
            const ErrorCodeDescriptor *missing = descriptor ? nullptr : &AIErrors::ControllerDescriptorMissing;
            if (descriptor && needsPerception && settings.requirePerceptionEndpoints && !authoredEndpoints)
                missing = &AIErrors::PerceptionDependencyMissing;
            if (shouldStart && missing && settings.missingController == AiMissingControllerPolicy::Reject)
                return Result<void>::Failure(MakeError(*missing));
            const auto schemaPublication = ResolveAgentSchema(descriptor, input.controller, handle);
            const auto endpoints =
                authoredEndpoints ? std::make_shared<const AiControllerPerceptionEndpoints>(*authoredEndpoints) : nullptr;
            if (!shouldStart || missing) {
                prepared.emplace(
                    AgentRuntimeState{.record = AiAgentRuntimeRecord{.handle = handle,
                                                                     .owner = input.owner,
                                                                     .agent = input.agent,
                                                                     .controller = input.controller,
                                                                     .state = shouldStart && missing ? AiAgentActivationState::Degraded
                                                                                                     : AiAgentActivationState::Disabled},
                                      .schema = schemaPublication.schema,
                                      .perceptionEndpoints = endpoints,
                                      .blackboardBinding = schemaPublication.binding});
                return Result<void>::Success();
            }

            if (!HasCapabilities(settings.availableCapabilities, input.controller->requiredCapabilities))
                return Failure(AIErrors::CapabilityUnavailable, "An enabled AI controller requires an unavailable host capability.");

            auto blackboard = BlackboardInstance::Create(schemaPublication.binding, schemaPublication.schema);
            if (blackboard.HasError())
                return Result<void>::Failure(blackboard.ErrorValue());

            prepared.emplace(AgentRuntimeState{
                .record = AiAgentRuntimeRecord{.handle = handle,
                                               .owner = input.owner,
                                               .agent = input.agent,
                                               .controller = input.controller,
                                               .stagedCapabilities = input.controller->requiredCapabilities,
                                               .state = AiAgentActivationState::Active,
                                               .hasBlackboard = true,
                                               .hasRunningTask = false},
                .schema = schemaPublication.schema,
                .perceptionEndpoints = endpoints,
                .cookedPlan = descriptor->cookedPlan,
                .blackboardBinding = schemaPublication.binding,
                .blackboard = std::move(blackboard).Value(),
            });
            return Result<void>::Success();
        }

        [[nodiscard]] Result<std::unique_ptr<Detail::AiSceneRuntimeState>> BuildSceneState(
            const AiSceneActivationBinding binding, const std::span<const AiSceneAgentDescriptor> agents,
            const std::span<const AiControllerDescriptor> descriptors, const AiSceneRuntimeSettings &settings) {
            std::unique_ptr<Detail::AiSceneRuntimeState> state;
            try {
                state = std::make_unique<Detail::AiSceneRuntimeState>();
                state->binding = binding;
                state->agents.reserve(agents.size());
                state->agentsByOwner.reserve(agents.size());
                for (const AiSceneAgentDescriptor &input : agents) {
                    state->lastAgentIdentity = std::max(state->lastAgentIdentity, input.agent.agent.Value());
                    std::optional<AgentRuntimeState> prepared;
                    const std::size_t slotIndex = state->agents.size();
                    if (const Result<void> ready = PrepareAgentRuntimeState(binding, input, descriptors, settings,
                                                                            static_cast<std::uint32_t>(slotIndex), prepared);
                        ready.HasError()) {
                        ShutdownStateContents(*state);
                        return Result<std::unique_ptr<Detail::AiSceneRuntimeState>>::Failure(ready.ErrorValue());
                    }
                    if (prepared) {
                        state->agents.push_back(std::move(*prepared));
                        state->agentsByOwner.emplace(input.owner, slotIndex);
                    }
                }
                if (auto capacity = Detail::ValidatePerceptionCapacity(state->agents); capacity.HasError())
                    return Result<std::unique_ptr<Detail::AiSceneRuntimeState>>::Failure(capacity.ErrorValue());
            } catch (const std::bad_alloc &) {
                if (state != nullptr)
                    ShutdownStateContents(*state);
                return Failure<
                    std::unique_ptr<Detail::AiSceneRuntimeState>>(AIErrors::AgentCapacityExceeded,
                                                                  "AI scene activation could not allocate bounded runtime storage.");
            }
            return Result<std::unique_ptr<Detail::AiSceneRuntimeState>>::Success(std::move(state));
        }
    }  // namespace

    /** @copydoc Detail::PrepareStructuralAgents */
    Result<std::vector<Detail::AgentRuntimeState>> Detail::PrepareStructuralAgents(
        const AiSceneActivationBinding binding, const std::span<const AiSceneAgentDescriptor> agents,
        const std::span<const AiControllerDescriptor> descriptors, const AiSceneRuntimeSettings &settings,
        const std::span<const Horo::Handle<AgentHandleTag>> slots) {
        if (const auto valid = ValidateSceneInputs(agents, descriptors, binding); valid.HasError())
            return Result<std::vector<AgentRuntimeState>>::Failure(valid.ErrorValue());
        std::vector<AgentRuntimeState> result;
        result.reserve(agents.size());
        for (std::size_t index = 0; index < agents.size(); ++index) {
            std::optional<AgentRuntimeState> prepared;
            if (const auto ready = PrepareAgentRuntimeState(binding, agents[index], descriptors, settings, slots[index].index, prepared,
                                                            slots[index].generation);
                ready.HasError())
                return Result<std::vector<AgentRuntimeState>>::Failure(ready.ErrorValue());
            result.push_back(std::move(*prepared));
        }
        return Result<std::vector<AgentRuntimeState>>::Success(std::move(result));
    }

    /** @copydoc AiSceneRuntime::MakeStructuralParticipant */
    std::unique_ptr<Runtime::SceneStructuralParticipant> AiSceneRuntime::MakeStructuralParticipant(
        const std::span<const AiControllerDescriptor> descriptors, std::optional<AiScenePerceptionGroupInput> perception) {
        if (!IsOwnerThread() || (controllerCatalog_ && (!descriptors.empty() || perception)))
            return {};
        return Detail::MakeStructuralParticipant(*this, descriptors, std::move(perception));
    }

    /** @copydoc AiSceneSnapshot::Find */
    Result<AiAgentRuntimeRecord> AiSceneSnapshot::Find(const AgentHandle handle) const {
        if (const Result<void> valid = ValidateAiRuntimeHandle(handle, binding_.incarnation); valid.HasError())
            return Result<AiAgentRuntimeRecord>::Failure(valid.ErrorValue());
        if (handle.slot.index >= slotLookup_.size() || !slotLookup_[handle.slot.index].has_value())
            return Failure<AiAgentRuntimeRecord>(AIErrors::HandleInvalid, "The AI agent handle is not resident in this scene publication.");
        const AiAgentRuntimeRecord &found = agents_[*slotLookup_[handle.slot.index]];
        if (found.handle != handle)
            return Failure<AiAgentRuntimeRecord>(AIErrors::HandleInvalid, "The AI agent handle is not resident in this scene publication.");
        return Result<AiAgentRuntimeRecord>::Success(found);
    }

    AiSceneActivationCandidate::AiSceneActivationCandidate(AiSceneRuntime &runtime, const AiSceneActivationBinding binding,
                                                           std::shared_ptr<Detail::AiSceneRuntimeState> state,
                                                           const std::uint64_t publicationToken) noexcept
        : runtime_(&runtime), binding_(binding), state_(std::move(state)), publicationToken_(publicationToken) {}

    AiSceneActivationCandidate::~AiSceneActivationCandidate() {
        Shutdown();
    }

    /** @copydoc AiSceneActivationCandidate::PreparePerception */
    Result<void> AiSceneActivationCandidate::PreparePerception(const Runtime::RuntimeSceneView &scene,
                                                               const AiScenePerceptionActivationInput &input) {
        if (runtime_->IsShutdown())
            return Result<void>::Failure(MakeError(AIErrors::RuntimeUnavailable));
        if (!state_)
            return Result<void>::Failure(MakeError(AIErrors::SceneActivationInvalid));
        if (!input.positions)
            return Result<void>::Failure(MakeError(AIErrors::PerceptionDependencyMissing));
        try {
            const auto positions = input.positions(scene);
            if (positions.HasError())
                return Result<void>::Failure(positions.ErrorValue());
            if (runtime_->IsShutdown())
                return Result<void>::Failure(MakeError(AIErrors::RuntimeUnavailable));
            auto prepared = Detail::PerceptionGroupPublication::PrepareScene(input.spatial, scene, 1, positions.Value(), input.filtering,
                                                                             state_->agents);
            if (prepared.HasError())
                return Result<void>::Failure(prepared.ErrorValue());
            if (input.execution) {
                auto admitted = Detail::PreparePerceptionSenses(*state_, *input.execution, {}, state_->agents);
                if (admitted.HasError())
                    return admitted;
                state_->perceptionExecution = input.execution;
            }
            state_->perceptionSpatial = &input.spatial;
            perception_ = std::make_unique<Detail::PerceptionGroupPublication>(std::move(prepared).Value());
            return Result<void>::Success();
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(MakeError(AIErrors::AgentCapacityExceeded));
        }
    }

    /** @copydoc AiSceneActivationCandidate::ValidatePublication */
    Result<void> AiSceneActivationCandidate::ValidatePublication() const {
        if (!runtime_->IsOwnerThread())
            return Result<void>::Failure(MakeError(AIErrors::RuntimeUnavailable));
        if (published_)
            return Result<void>::Success();
        if (state_ == nullptr)
            return Failure(AIErrors::SceneActivationInvalid, "The AI scene activation candidate has no owned staged state.");
        if (auto valid = runtime_->ValidateCandidate(binding_, publicationToken_); valid.HasError())
            return valid;
        if (state_->controllerCatalog != runtime_->controllerCatalog_)
            return Result<void>::Failure(MakeError(AIErrors::DecisionAssetActivationInvalid));
        if (restoreCancellation_.IsCancellationRequested())
            return Result<void>::Failure(MakeError(AIErrors::CanonicalRestoreCancelled));
        if (restoredScene_ && !restoredScene_->IsCurrent())
            return Result<void>::Failure(MakeError(AIErrors::CanonicalRestoreStale));
        if (perception_ && !perception_->IsCurrent())
            return Result<void>::Failure(MakeError(AIErrors::PerceptionSpatialStale));
        if (state_->perceptionExecution && !state_->perceptionExecution->generation->CanAdmit())
            return Result<void>::Failure(MakeError(AIErrors::RuntimeUnavailable));
        return Detail::ValidateCurrentCookedDecisions(state_->agents);
    }

    /** @copydoc AiSceneActivationCandidate::Publish */
    void AiSceneActivationCandidate::Publish() noexcept {
        if (!runtime_->IsOwnerThread() || published_ || state_ == nullptr)
            return;
        published_ = runtime_->PublishCandidate(state_, binding_, publicationToken_);
        if (published_ && perception_)
            perception_->Publish();
    }

    /** @copydoc AiSceneActivationCandidate::Shutdown */
    void AiSceneActivationCandidate::Shutdown() noexcept {
        if (!runtime_->IsOwnerThread())
            return;
        if (state_ != nullptr) {
            runtime_->ShutdownState(*state_);
            state_.reset();
        }
        if (published_) {
            if (perception_)
                perception_->RetireScene();
            runtime_->RetirePublication(publicationToken_);
            published_ = false;
        }
        perception_.reset();
    }

    /** @copydoc AiSceneRuntime::Create */
    Result<AiSceneRuntime> AiSceneRuntime::Create(const AiSceneRuntimeSettings settings) {
        if (!settings.IsValid())
            return Failure<AiSceneRuntime>(AIErrors::AgentCapacityExceeded, "AI scene runtime settings exceed a bounded product limit.");
        return Result<AiSceneRuntime>::Success(AiSceneRuntime{settings, std::nullopt});
    }

    Result<AiSceneRuntime> AiSceneRuntime::Create(const AiSceneRuntimeSettings settings, AiSceneCookedDecisionExecution execution) {
        if (!settings.IsValid())
            return Failure<AiSceneRuntime>(AIErrors::AgentCapacityExceeded, "AI scene runtime settings exceed a bounded product limit.");
        if (!execution.HasMatchingTiming())
            return Failure<AiSceneRuntime>(AIErrors::SchedulerPolicyInvalid,
                                           "Cooked decisions require an explicit matching timing policy.");
        if (const auto validated = AiTaskScheduler::ValidateSettings(execution.scheduler); validated.HasError())
            return Result<AiSceneRuntime>::Failure(validated.ErrorValue());
        return Result<AiSceneRuntime>::Success(AiSceneRuntime{settings, std::move(execution)});
    }

    AiSceneRuntime::AiSceneRuntime(const AiSceneRuntimeSettings settings, std::optional<AiSceneCookedDecisionExecution> execution) noexcept
        : settings_(settings), decisionExecution_(std::move(execution)) {}

    AiSceneRuntime::AiSceneRuntime(AiSceneRuntime &&other) noexcept
        : owner_(other.owner_), settings_(other.settings_), decisionExecution_(std::move(other.decisionExecution_)),
          controllerCatalog_(std::move(other.controllerCatalog_)), active_(std::move(other.active_)),
          nextPublicationToken_(other.nextPublicationToken_), lastPublishedToken_(other.lastPublishedToken_),
          lastPublishedIncarnation_(other.lastPublishedIncarnation_), shutdown_(other.shutdown_) {
        other.shutdown_ = true;
    }

    AiSceneRuntime::~AiSceneRuntime() {
        BeginShutdown();
    }

    /** @copydoc AiSceneRuntime::PrepareScene */
    Result<std::unique_ptr<AiSceneActivationCandidate>> AiSceneRuntime::PrepareScene(
        const AiSceneActivationBinding binding, const std::span<const AiSceneAgentDescriptor> agents,
        const std::span<const AiControllerDescriptor> descriptors) {
        return PrepareSceneInternal(binding, agents, descriptors, nullptr);
    }

    /** @copydoc AiSceneRuntime::PrepareRestoredScene */
    Result<std::unique_ptr<AiSceneActivationCandidate>> AiSceneRuntime::PrepareRestoredScene(
        const Runtime::RuntimeSceneView &scene, std::span<const AiControllerDescriptor> descriptors, const AiCanonicalState &state,
        std::span<const BlackboardSchemaMigration> migrations, CancellationToken cancellation) {
        using Candidate = Result<std::unique_ptr<AiSceneActivationCandidate>>;
        if (IsShutdown())
            return Candidate::Failure(MakeError(AIErrors::RuntimeUnavailable));
        const auto binding = MakeBinding(scene);
        if (binding.HasError())
            return Candidate::Failure(binding.ErrorValue());
        if (active_ && active_->binding.scene == binding.Value().scene)
            return Candidate::Failure(MakeError(AIErrors::CanonicalRestoreStale));
        if (state.agents.size() > settings_.maximumAgents || migrations.size() > MaximumAiSchemaMigrations)
            return Candidate::Failure(MakeError(AIErrors::CanonicalStateInvalid));
        try {
            std::vector<AiSceneAgentDescriptor> agents;
            agents.reserve(state.agents.size());
            for (std::size_t index = 0; index < scene.SlotCount(); ++index) {
                if (cancellation.IsCancellationRequested())
                    return Candidate::Failure(MakeError(AIErrors::CanonicalRestoreCancelled));
                const auto entity = scene.EntityAt(index);
                if (!entity || (!entity->components->aiAgent && !entity->components->aiController))
                    continue;
                if (agents.size() == state.agents.size())
                    return Candidate::Failure(MakeError(AIErrors::CanonicalStateInvalid));
                agents.push_back(
                    {entity->entity, entity->components->aiAgent.value_or(AiAgentComponent{}), entity->components->aiController});
            }
            const Detail::SceneRestoreInput restore{scene, state, migrations, cancellation};
            return PrepareSceneInternal(binding.Value(), agents, descriptors, &restore);
        } catch (const std::bad_alloc &) {
            return Candidate::Failure(MakeError(AIErrors::BlackboardStorageUnavailable));
        }
    }

    /** @copydoc AiSceneRuntime::PrepareSceneInternal */
    Result<std::unique_ptr<AiSceneActivationCandidate>> AiSceneRuntime::PrepareSceneInternal(
        const AiSceneActivationBinding binding, const std::span<const AiSceneAgentDescriptor> agents,
        std::span<const AiControllerDescriptor> descriptors, const Detail::SceneRestoreInput *restore) {
        if (IsShutdown())
            return Failure<std::unique_ptr<AiSceneActivationCandidate>>(AIErrors::RuntimeUnavailable,
                                                                        "The AI scene runtime is unavailable on this thread.");
        if (!binding.IsValid())
            return Failure<std::unique_ptr<AiSceneActivationCandidate>>(AIErrors::SceneActivationInvalid,
                                                                        "The AI scene activation binding is invalid.");
        if (agents.size() > settings_.maximumAgents)
            return Failure<std::unique_ptr<AiSceneActivationCandidate>>(AIErrors::AgentCapacityExceeded,
                                                                        "The AI scene exceeds its configured agent capacity.");
        const auto catalog = controllerCatalog_;
        if (catalog) {
            if (restore || !descriptors.empty())
                return Failure<std::unique_ptr<AiSceneActivationCandidate>>(AIErrors::DecisionAssetActivationInvalid,
                                                                            "Use the owned controller catalog for Scene activation.");
            descriptors = *catalog;
        }

        if (const Result<void> valid = ValidateSceneInputs(agents, descriptors, binding); valid.HasError())
            return Result<std::unique_ptr<AiSceneActivationCandidate>>::Failure(valid.ErrorValue());

        auto state = BuildSceneState(binding, agents, descriptors, settings_);
        if (state.HasError())
            return Result<std::unique_ptr<AiSceneActivationCandidate>>::Failure(state.ErrorValue());
        std::unique_ptr<Detail::AiSceneRuntimeState> ownedState = std::move(state).Value();
        ownedState->controllerCatalog = catalog;
        if (restore) {
            ownedState->sceneOwner = restore->scene;
            if (const auto restored = Detail::RestoreDetachedScene(*ownedState, *restore, settings_); restored.HasError())
                return Result<std::unique_ptr<AiSceneActivationCandidate>>::Failure(restored.ErrorValue());
            if (const auto plans = BindRestoredCookedPlans(ownedState->agents, descriptors); plans.HasError())
                return Result<std::unique_ptr<AiSceneActivationCandidate>>::Failure(plans.ErrorValue());
        }

        if (nextPublicationToken_ == std::numeric_limits<std::uint64_t>::max()) {
            ShutdownStateContents(*ownedState);
            return Failure<std::unique_ptr<AiSceneActivationCandidate>>(AIErrors::SceneActivationInvalid,
                                                                        "AI scene publication generation is exhausted.");
        }
        const std::uint64_t publicationToken = nextPublicationToken_++;
        try {
            std::shared_ptr<Detail::AiSceneRuntimeState> retainedState = std::move(ownedState);
            if (auto scheduled = PrepareCookedDecisionScheduler(retainedState); scheduled.HasError())
                return Result<std::unique_ptr<AiSceneActivationCandidate>>::Failure(scheduled.ErrorValue());
            auto candidate = std::make_unique<AiSceneActivationCandidate>(*this, binding, std::move(retainedState), publicationToken);
            if (restore) {
                candidate->restoredScene_ = restore->scene;
                candidate->restoreCancellation_ = restore->cancellation;
            }
            return Result<std::unique_ptr<AiSceneActivationCandidate>>::Success(std::move(candidate));
        } catch (const std::bad_alloc &) {
            if (ownedState != nullptr)
                ShutdownStateContents(*ownedState);
            return Failure<std::unique_ptr<AiSceneActivationCandidate>>(AIErrors::AgentCapacityExceeded,
                                                                        "AI scene activation candidate storage is unavailable.");
        }
    }

    /** @copydoc AiSceneRuntime::ConfigureTaskSchedulerAtSafePoint */
    Result<void> AiSceneRuntime::ConfigureTaskSchedulerAtSafePoint(JobSystem &jobs, const AiTaskSchedulerSettings &settings) const {
        if (IsShutdown() || !active_ || active_->scheduler)
            return Result<void>::Failure(MakeError(AIErrors::RuntimeUnavailable));
        auto scheduler = AiTaskScheduler::Create(jobs, active_->binding.incarnation, settings);
        if (scheduler.HasError())
            return Result<void>::Failure(scheduler.ErrorValue());
        active_->scheduler = std::move(scheduler).Value();
        return Result<void>::Success();
    }

    /** @copydoc AiSceneRuntime::RegisterDecisionAtSafePoint */
    Result<void> AiSceneRuntime::RegisterDecisionAtSafePoint(const AgentHandle agent, const AiAgentSchedulePolicy &policy,
                                                             std::shared_ptr<const void> image,
                                                             std::shared_ptr<IAiScheduledDecision> executor) const {
        // Preserve callback-before-image destruction on every rejection, including an inactive Scene.
        struct PinnedExecutor final {
            std::shared_ptr<const void> image;
            std::shared_ptr<IAiScheduledDecision> executor;
        };

        PinnedExecutor captured{std::move(image), std::move(executor)};
        if (IsShutdown() || !active_ || !active_->scheduler)
            return Result<void>::Failure(MakeError(AIErrors::RuntimeUnavailable));
        const auto *slot = FindAgent(*active_, agent);
        if (!slot || slot->record.state != AiAgentActivationState::Active)
            return Result<void>::Failure(MakeError(AIErrors::HandleInvalid));
        return active_->scheduler->Register(agent, slot->record.agent.agent, policy, std::move(captured.image),
                                            std::move(captured.executor), slot->cancellation.Token());
    }

    /** @copydoc AiSceneRuntime::TaskSchedulerAtSafePoint */
    Result<AiTaskScheduler *> AiSceneRuntime::TaskSchedulerAtSafePoint() const {
        if (IsShutdown() || !active_ || !active_->scheduler)
            return Result<AiTaskScheduler *>::Failure(MakeError(AIErrors::RuntimeUnavailable));
        return Result<AiTaskScheduler *>::Success(active_->scheduler.get());
    }

    /** @copydoc AiSceneRuntime::StartTaskAtSafePoint */
    Result<TaskHandle> AiSceneRuntime::StartTaskAtSafePoint(const AgentHandle agent, const TaskId taskDefinition) const {
        if (IsShutdown() || active_ == nullptr)
            return Failure<TaskHandle>(AIErrors::RuntimeUnavailable, "The AI scene runtime is not active.");
        try {
            return Detail::StartOwnedTask(*active_, agent, taskDefinition);
        } catch (const std::bad_alloc &) {
            return Result<TaskHandle>::Failure(MakeError(AIErrors::TaskCapacityExceeded));
        }
    }

    /** @copydoc AiSceneRuntime::DisableAtSafePoint */
    Result<void> AiSceneRuntime::DisableAtSafePoint(const AgentHandle agent) const {
        if (IsShutdown() || active_ == nullptr)
            return Failure(AIErrors::RuntimeUnavailable, "The AI scene runtime is not active.");
        if (active_->revision == std::numeric_limits<std::uint64_t>::max())
            return Result<void>::Failure(MakeError(AIErrors::CanonicalRestoreStale, "The AI mutation revision is exhausted."));
        if (const Result<void> valid = ValidateAiRuntimeHandle(agent, active_->binding.incarnation); valid.HasError())
            return valid;
        AgentRuntimeState *slot = FindAgent(*active_, agent);
        if (slot == nullptr)
            return Failure(AIErrors::HandleInvalid, "The AI agent handle is stale or retired.");
        if (slot->record.state == AiAgentActivationState::Disabled)
            return Result<void>::Success();
        StopAgent(active_, *slot, AiAgentActivationState::Disabled);
        return Result<void>::Success();
    }

    /** @copydoc AiSceneRuntime::RetireOwnerAtSafePoint */
    Result<std::size_t> AiSceneRuntime::RetireOwnerAtSafePoint(const Runtime::EntityRef owner) const {
        if (IsShutdown() || active_ == nullptr)
            return Failure<std::size_t>(AIErrors::RuntimeUnavailable, "The AI scene runtime is not active.");
        if (active_->revision == std::numeric_limits<std::uint64_t>::max())
            return Result<std::size_t>::Failure(MakeError(AIErrors::CanonicalRestoreStale, "The AI mutation revision is exhausted."));
        if (!owner.IsValid() || owner.runtime != active_->binding.scene)
            return Failure<std::size_t>(AIErrors::HandleInvalid, "The AI entity owner is stale or belongs to another scene.");
        // Scene admission permits only one agent per exact entity generation.
        const auto found = active_->agentsByOwner.find(owner);
        if (found == active_->agentsByOwner.end())
            return Result<std::size_t>::Success(0);
        auto &slot = active_->agents[found->second];
        if (slot.retired || slot.record.owner != owner)
            return Result<std::size_t>::Success(0);
        active_->agentsByOwner.erase(found);
        StopAgent(active_, slot, AiAgentActivationState::Retired);
        return Result<std::size_t>::Success(1);
    }

    /** @copydoc AiSceneRuntime::Snapshot */
    Result<AiSceneSnapshot> AiSceneRuntime::Snapshot() const {
        if (IsShutdown() || active_ == nullptr)
            return Failure<AiSceneSnapshot>(AIErrors::RuntimeUnavailable, "The AI scene runtime is not active.");
        AiSceneSnapshot snapshot;
        snapshot.binding_ = active_->binding;
        try {
            snapshot.slotLookup_.resize(active_->agents.size());
            snapshot.agents_.reserve(active_->agents.size());
            for (std::size_t slotIndex = 0; slotIndex < active_->agents.size(); ++slotIndex) {
                const AgentRuntimeState &slot = active_->agents[slotIndex];
                if (slot.retired)
                    continue;
                snapshot.slotLookup_[slotIndex] = snapshot.agents_.size();
                snapshot.agents_.push_back(InspectRecord(slot));
            }
        } catch (const std::bad_alloc &) {
            return Failure<AiSceneSnapshot>(AIErrors::AgentCapacityExceeded, "AI scene snapshot storage exceeded its bounded capacity.");
        }
        return Result<AiSceneSnapshot>::Success(std::move(snapshot));
    }

    /** @copydoc AiSceneRuntime::Find */
    Result<AiAgentRuntimeRecord> AiSceneRuntime::Find(const AgentHandle agent) const {
        if (IsShutdown() || active_ == nullptr)
            return Failure<AiAgentRuntimeRecord>(AIErrors::RuntimeUnavailable, "The AI scene runtime is not active.");
        if (const Result<void> valid = ValidateAiRuntimeHandle(agent, active_->binding.incarnation); valid.HasError())
            return Result<AiAgentRuntimeRecord>::Failure(valid.ErrorValue());
        const AgentRuntimeState *slot = FindAgent(*active_, agent);
        if (slot == nullptr)
            return Failure<AiAgentRuntimeRecord>(AIErrors::HandleInvalid, "The AI agent handle is stale or retired.");
        return Result<AiAgentRuntimeRecord>::Success(InspectRecord(*slot));
    }

    /** @copydoc AiSceneRuntime::ActiveBinding */
    Result<AiSceneActivationBinding> AiSceneRuntime::ActiveBinding() const {
        if (IsShutdown() || active_ == nullptr)
            return Failure<AiSceneActivationBinding>(AIErrors::RuntimeUnavailable, "The AI scene runtime is not active.");
        return Result<AiSceneActivationBinding>::Success(active_->binding);
    }

    Result<AiSceneActivationBinding> AiSceneRuntime::ActiveBinding(const Runtime::RuntimeSceneView &scene) const {
        auto binding = ActiveBinding();
        if (binding.HasError())
            return binding;
        if (!scene.IsCurrent() || scene.RuntimeId() != binding.Value().scene ||
            (active_->sceneOwner && !active_->sceneOwner->SameIncarnation(scene)))
            return Failure<AiSceneActivationBinding>(AIErrors::SceneActivationInvalid, "The Scene is not the active AI owner.");
        return binding;
    }

    /** @copydoc AiSceneRuntime::BeginShutdown */
    void AiSceneRuntime::BeginShutdown() noexcept {
        if (IsShutdown())
            return;
        shutdown_ = true;
        // Detach before scheduler cancellation can reenter through the published Scene candidate.
        RetirePublication(lastPublishedToken_);
    }

    Result<void> AiSceneRuntime::ValidateCandidate(const AiSceneActivationBinding &binding, const std::uint64_t publicationToken) const {
        if (IsShutdown())
            return Failure(AIErrors::RuntimeUnavailable, "The AI scene runtime is unavailable on this thread.");
        if (!binding.IsValid())
            return Failure(AIErrors::SceneActivationInvalid, "The AI scene activation binding is invalid.");
        if (publicationToken <= lastPublishedToken_)
            return Failure(AIErrors::SceneActivationInvalid, "A newer AI scene activation has already published.");
        if (binding.incarnation <= lastPublishedIncarnation_)
            return Failure(AIErrors::SceneActivationInvalid, "The AI runtime incarnation must advance before publication.");
        return Result<void>::Success();
    }

    bool AiSceneRuntime::PublishCandidate(std::shared_ptr<Detail::AiSceneRuntimeState> &state, const AiSceneActivationBinding &binding,
                                          const std::uint64_t publicationToken) noexcept {
        if (IsShutdown() || publicationToken <= lastPublishedToken_ || binding.incarnation <= lastPublishedIncarnation_ ||
            state == nullptr || state->binding != binding || state->controllerCatalog != controllerCatalog_)
            return false;
        std::shared_ptr<Detail::AiSceneRuntimeState> previous = std::move(active_);
        active_ = std::move(state);
        lastPublishedToken_ = publicationToken;
        lastPublishedIncarnation_ = binding.incarnation;
        if (previous != nullptr)
            ShutdownStateContents(*previous);
        // Retirement callbacks can publish a newer scene or shut down this runtime.
        return active_ && lastPublishedToken_ == publicationToken;
    }

    void AiSceneRuntime::ShutdownState(Detail::AiSceneRuntimeState &state) const noexcept {
        ShutdownStateContents(state);
    }

    void AiSceneRuntime::RetirePublication(const std::uint64_t publicationToken) noexcept {
        if (!active_ || publicationToken != lastPublishedToken_)
            return;
        std::shared_ptr<Detail::AiSceneRuntimeState> previous = std::move(active_);
        ShutdownStateContents(*previous);
    }

    /** @copydoc AiSceneActivationParticipant::PrepareAuthoredScene */
    Result<std::unique_ptr<AiSceneActivationCandidate>> AiSceneActivationParticipant::PrepareAuthoredScene(
        const Runtime::RuntimeSceneDefinition &definition, const Runtime::RuntimeSceneView &scene) {
        using Candidate = Result<std::unique_ptr<AiSceneActivationCandidate>>;
        const auto binding = MakeBinding(scene);
        if (binding.HasError())
            return Candidate::Failure(binding.ErrorValue());

        std::vector<AiSceneAgentDescriptor> agents;
        try {
            agents.reserve(definition.Entities().size());
            for (const Runtime::RuntimeEntityDefinition &entity : definition.Entities()) {
                if (!entity.components.aiAgent && !entity.components.aiController)
                    continue;
                const std::optional<Runtime::EntityRef> owner = scene.Find(entity.object);
                if (!owner)
                    return Candidate::Failure(
                        MakeError(AIErrors::SceneActivationInvalid, "An AI component references an entity absent from the runtime scene."));
                agents.push_back(AiSceneAgentDescriptor{.owner = *owner,
                                                        .agent = entity.components.aiAgent.value_or(AiAgentComponent{}),
                                                        .controller = entity.components.aiController});
            }
        } catch (const std::bad_alloc &) {
            return Candidate::Failure(
                MakeError(AIErrors::AgentCapacityExceeded, "AI scene component projection exceeded its bounded storage."));
        }
        return runtime_->PrepareScene(binding.Value(), agents, descriptors_);
    }

    /** @copydoc AiSceneActivationParticipant::Prepare */
    Result<std::unique_ptr<Runtime::SceneActivationCandidate>> AiSceneActivationParticipant::Prepare(
        const Runtime::RuntimeSceneDefinition &definition, const Runtime::RuntimeSceneView &scene) {
        using Candidate = Result<std::unique_ptr<Runtime::SceneActivationCandidate>>;
        if (runtime_->IsShutdown() || (runtime_->controllerCatalog_ && (perception_ || restore_)))
            return Candidate::Failure(MakeError(AIErrors::RuntimeUnavailable));
        const auto restored = restore_ ? restore_(scene) : Result<AiSceneRestoredPopulation>::Success({});
        if (restored.HasError())
            return Candidate::Failure(restored.ErrorValue());
        const auto &selection = restored.Value();
        auto candidate = selection.state ? runtime_->PrepareRestoredScene(scene, descriptors_, *selection.state, {}, selection.cancellation)
                                         : PrepareAuthoredScene(definition, scene);
        if (candidate.HasError())
            return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Failure(candidate.ErrorValue());
        if (!selection.state)
            candidate.Value()->state_->sceneOwner = scene;
        if (perception_) {
            if (auto staged = candidate.Value()->PreparePerception(scene, *perception_); staged.HasError())
                return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Failure(staged.ErrorValue());
        }
        return Result<std::unique_ptr<Runtime::SceneActivationCandidate>>::Success(std::move(candidate).Value());
    }
}  // namespace Horo::AI

namespace Horo::AI::Detail {
    /** @copydoc StartOwnedTask */
    Result<TaskHandle> StartOwnedTask(AiSceneRuntimeState &state, const AgentHandle agent, const TaskId taskDefinition,
                                      CancellationToken capabilityCancellation, const Telemetry::OperationContext *diagnostics) {
        if (state.revision == std::numeric_limits<std::uint64_t>::max())
            return Result<TaskHandle>::Failure(MakeError(AIErrors::CanonicalRestoreStale, "The AI mutation revision is exhausted."));
        if (!taskDefinition.IsValid())
            return Failure<TaskHandle>(AIErrors::TaskContextInvalid, "An AI task requires a valid persistent task identity.");
        if (const Result<void> valid = ValidateAiRuntimeHandle(agent, state.binding.incarnation); valid.HasError())
            return Result<TaskHandle>::Failure(valid.ErrorValue());
        AgentRuntimeState *slot = FindAgent(state, agent);
        if (slot == nullptr || slot->record.state != AiAgentActivationState::Active)
            return Failure<TaskHandle>(AIErrors::HandleInvalid, "The AI agent handle is stale or disabled.");
        if (slot->task != nullptr)
            return Failure<TaskHandle>(AIErrors::TaskTransitionInvalid, "The AI agent already owns a running task.");
        if (state.nextTaskSlot == Horo::Handle<TaskHandleTag>::InvalidIndex)
            return Failure<TaskHandle>(AIErrors::TaskCapacityExceeded, "The AI task handle slot range is exhausted.");

        const TaskHandle task{state.binding.incarnation, {state.nextTaskSlot, 1}};
        auto lifecycle = std::make_unique<AiTaskLifecycle>();
        if (const Result<AiTaskTransitionDisposition> started =
                lifecycle->Start(AiTaskOperationContext{.taskDefinition = taskDefinition,
                                                        .task = task,
                                                        .agent = agent,
                                                        .cancellation = slot->cancellation.Token(),
                                                        .capabilityCancellation = capabilityCancellation,
                                                        .diagnostics = diagnostics ? state.captureDiagnostics(*diagnostics) : nullptr});
            started.HasError())
            return Result<TaskHandle>::Failure(started.ErrorValue());
        ++state.nextTaskSlot;
        ++state.revision;
        slot->task = std::move(lifecycle);
        return Result<TaskHandle>::Success(task);
    }

}  // namespace Horo::AI::Detail

namespace Horo::AI {
    /** @copydoc AiSceneRuntime::CapabilityAtSafePoint */
    AiRuntimeCapability AiSceneRuntime::CapabilityAtSafePoint() const {
        return AiRuntimeCapability{IsShutdown() ? std::weak_ptr<Detail::AiSceneRuntimeState>{} : active_, owner_};
    }
}  // namespace Horo::AI
