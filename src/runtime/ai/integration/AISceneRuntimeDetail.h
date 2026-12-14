#pragma once

#include "Horo/AI/AISceneActivation.h"
#include "Horo/AI/PerceptionSenseScene.h"

#include <functional>
#include <thread>
#include <unordered_map>

namespace Horo::AI::Detail {
    /** @brief One listener implementation and the exact query envelope admitted before factory construction. */
    struct ScenePerceptionSense final {
        std::unique_ptr<PerceptionSenseInstance> instance;
        PerceptionSpatialQuery query;
    };

    /** @brief Whole cost needed before entering a single native sense. */
    [[nodiscard]] constexpr std::size_t PerceptionSenseWorkUnits(const PerceptionSenseContract &contract) noexcept {
        return contract.workUnits + PerceptionSenseGeneration::ValidationWorkUnits + 1;
    }

    /** @brief One agent's owned native runtime, discarded before releasing any executable lease. */
    struct SceneAgentPerception final {
        AIPerceptionMemory memory;
        std::vector<ScenePerceptionSense> senses;
        std::size_t workUnits{};
        std::optional<Error> suspension;                   /**< Original provider fault once no listener remains active. */
        std::optional<AiInspectionFailure> partialFailure; /**< First quarantined fault while another listener remains active. */
        std::size_t projectionCapacity{};
        std::size_t projectionDrops{};
        std::uint64_t projectedTick{};
        std::uint64_t projectedSpatialRevision{};
        std::weak_ptr<const BlackboardValueAuthorization>
            projectedAuthorization; /**< Exact committed lease, observed for canonical capture. */
        std::size_t nextSense{};
        std::size_t eventDrops{};
    };

    /** @brief Separates a provider fault from a failure of the Scene's sensing window. */
    struct SceneSensePollOutcome final {
        PerceptionSenseSceneResult observation;
        std::optional<Error> providerFailure;
    };

    /** @brief The two allowances charged by one Scene sense. */
    struct SceneSensePollBudget final {
        AiWorkBudget &agent;
        AiWorkBudget &global;
    };

    /** @brief Stages one sense under its exact Scene window and retains the original local provider failure. */
    [[nodiscard]] Result<SceneSensePollOutcome> PollSceneSense(const Runtime::RuntimeSceneView &scene,
                                                               const PerceptionSpatialBroadphase &spatial,
                                                               PerceptionSenseInstance &instance, const PerceptionSpatialQuery &query,
                                                               std::uint64_t tick, AIPerceptionMemory &memory, SceneSensePollBudget budget);

    /** @brief Scene-owner storage; transient work is deliberately outside canonical snapshots. */
    struct AgentRuntimeState final {
        AiAgentRuntimeRecord record;
        std::shared_ptr<const BlackboardSchema> schema;
        std::shared_ptr<const AiControllerPerceptionEndpoints> perceptionEndpoints;
        std::shared_ptr<const CookedDecisionPlan> cookedPlan;
        BlackboardInstanceBinding blackboardBinding;
        std::unique_ptr<BlackboardInstance> blackboard;
        std::unique_ptr<AiTaskLifecycle> task;
        std::shared_ptr<SceneAgentPerception>
            sensing; /**< A synchronous sensing pass pins the provider through callback-side retirement. */
        CancellationSource cancellation;
        bool retired{};
    };

    /** @brief One opt-in preallocated trace and its exact Scene scheduler authority. */
    struct SceneDecisionReplayPending final {
        AgentHandle agent;
        AgentId subject;
        std::uint64_t tick{};
        std::uint64_t schedulerRevision{};
        std::shared_ptr<const CookedDecisionPlan> plan;
        const IAiScheduledDecision *executor{}; /**< Observed only while comparing the live evaluator address. */
        std::shared_ptr<DecisionStepTrace> trace;
        std::optional<AiReplayDecisionObservation> observed;
        bool replay{};
        bool evaluationStarted{};          /**< The selected Decision began evaluating its frozen input. */
        bool resourcePublicationChanged{}; /**< A Scene resource transaction committed after evaluation began. */
    };

    /** @brief Complete spatial candidate prepared against the current owner and detached entity evidence. */
    struct PerceptionGroupPublication final {
        PerceptionSpatialBroadphase *owner{};
        std::shared_ptr<const PerceptionSpatialSnapshot> previous;
        std::shared_ptr<const PerceptionSpatialSnapshot> next;
        Runtime::RuntimeSceneView preparedScene; /**< Captured revision for preparation and weak incarnation for retirement. */

        /** @brief Projects the complete detached initial population or a committed recapture using the same position rules. */
        [[nodiscard]] static Result<PerceptionGroupPublication> PrepareScene(PerceptionSpatialBroadphase &spatial,
                                                                             const Runtime::RuntimeSceneView &scene, std::uint64_t revision,
                                                                             std::span<const AiScenePerceptionPosition> positions,
                                                                             const PerceptionFilteringPolicy &filtering,
                                                                             std::span<const AgentRuntimeState> agents);
        /** @brief Projects exact new and surviving endpoints before any structural publication. */
        [[nodiscard]] static Result<std::optional<PerceptionGroupPublication>> Prepare(
            PerceptionSpatialBroadphase &spatial, const std::optional<AiScenePerceptionGroupInput> &input,
            const Runtime::RuntimeSceneView &scene, std::span<const Runtime::RuntimeEntityView> created,
            std::span<const Runtime::EntityRef> destroyed, std::span<const AgentRuntimeState> additions,
            const Runtime::SceneStructuralHierarchyView &hierarchy);
        /** @brief Fences a concurrent owner mutation during aggregate preparation. @return True for the same retained predecessor. */
        [[nodiscard]] bool IsCurrent() const noexcept;
        /** @brief Publishes detached spatial state while every Scene owner commits. */
        void Publish() noexcept;
        /** @brief Revokes only the retiring Scene's spatial authority, including later structural revisions. */
        void RetireScene() noexcept;
    };

    /** @brief Exact Scene/entity generation hash for the owner index. */
    struct EntityRefHash final {
        [[nodiscard]] std::size_t operator()(const Runtime::EntityRef &entity) const noexcept;
    };

    /** @brief One published AI population and its owner-thread mutation fence. */
    struct AiSceneRuntimeState final {
        /** @brief Original-host copier; no provider or module callback can be installed here. */
        using DiagnosticCapture = std::shared_ptr<const Telemetry::OperationContext> (*)(const Telemetry::OperationContext &);

        /** @brief Binds original-host allocation authority before exposing any capability. */
        AiSceneRuntimeState() noexcept;

        /** @brief Retires exact source facts at structural publication and wakes surviving watchers. */
        void RetirePerceptionSources(std::span<const PerceptionSourceRef> sources) noexcept;

        const DiagnosticCapture captureDiagnostics; /**< Immutable original host image allocation authority. */
        const std::thread::id owner{std::this_thread::get_id()};
        AiSceneActivationBinding binding;
        std::optional<Runtime::RuntimeSceneView> sceneOwner; /**< Weak identity of the Scene that published this population. */
        std::shared_ptr<const std::vector<AiControllerDescriptor>> controllerCatalog; /**< Exact opt-in catalog for this population. */
        std::vector<AgentRuntimeState> agents;
        std::unordered_multimap<Runtime::EntityRef, std::size_t, EntityRefHash> agentsByOwner;
        std::uint32_t nextTaskSlot{};
        std::uint64_t revision{1};
        std::uint64_t lastAgentIdentity{}; /**< Owner-issued prefab identity high-water; advanced only with aggregate publication. */
        std::unique_ptr<AiTaskScheduler> scheduler;
        std::optional<SceneDecisionReplayPending> decisionReplay;
        std::optional<AiScenePerceptionExecution> perceptionExecution;
        PerceptionSpatialBroadphase *perceptionSpatial{}; /**< Exact publisher borrowed for the same activation lifetime. */
        std::uint64_t lastPerceptionTick{};
        std::size_t nextPerceptionAgent{};
        std::optional<Error> perceptionPollFailure; /**< Same-tick retries cannot replay native callbacks. */
        bool replacingDecision{};                   /**< Owner-lane fence across replacement provider callbacks. */
        bool closed{};
        bool activatingPerception{}; /**< Owner-lane fence across Perception factory callbacks. */
        bool pollingPerception{};    /**< Memory is private until all sense callbacks finish and failures are resolved. */
        bool projectingPerception{}; /**< Blackboard observers can read committed memory but cannot start another publication. */
    };

    /** @brief Resolves node declarations to unique admitted listener identities. */
    [[nodiscard]] Result<std::vector<PerceptionListenerTypeId>> ResolveCookedPerceptionWatches(
        const CookedDecisionPlan &plan, const AiControllerPerceptionEndpoints &endpoints,
        std::span<const DecisionWakePerceptionDependency> dependencies);

    /** @brief Resolves an exact live agent generation. @param state Owning publication. @param handle Requested handle. @return Slot or
     * null. */
    [[nodiscard]] AgentRuntimeState *FindAgent(AiSceneRuntimeState &state, AgentHandle handle) noexcept;
    /** @brief Admits one task through the scene-owned lifecycle and mutation fence. */
    [[nodiscard]] Result<TaskHandle> StartOwnedTask(AiSceneRuntimeState &state, AgentHandle agent, TaskId task,
                                                    CancellationToken capabilityCancellation = {},
                                                    const Telemetry::OperationContext *diagnostics = nullptr);
    /** @brief Cancels tasks and invalidates blackboard leases before releasing transient resources. @param agent Owned slot. */
    void CancelOwnedWork(AgentRuntimeState &agent) noexcept;
    /** @brief Revalidates provider generations before the aggregate admits new cooked agents. */
    [[nodiscard]] Result<void> ValidateCurrentCookedDecisions(std::span<const AgentRuntimeState> agents);
    /** @brief Tears down every owned agent. @param state Detached or active population. */
    void ShutdownStateContents(AiSceneRuntimeState &state) noexcept;

    /** @brief Borrowed restore inputs used only during the detached AI activation preparation. */
    struct SceneRestoreInput final {
        const Runtime::RuntimeSceneView &scene;
        const AiCanonicalState &state;
        std::span<const BlackboardSchemaMigration> migrations;
        const CancellationToken &cancellation;
    };

    /** @brief Applies canonical values to private AI stages before any scheduler is constructed. */
    [[nodiscard]] Result<void> RestoreDetachedScene(AiSceneRuntimeState &destination, const SceneRestoreInput &input,
                                                    const AiSceneRuntimeSettings &settings);

    /** @brief Stages native factories and aggregate maximum work for exactly the next resident population. */
    [[nodiscard]] Result<void> PreparePerceptionSenses(AiSceneRuntimeState &state, const AiScenePerceptionExecution &policy,
                                                       std::span<const AgentRuntimeState> residents, std::span<AgentRuntimeState> additions,
                                                       std::span<const std::size_t> removals = {});

    /** @brief Rejects a staged registration set that would exceed the canonical spatial owner's bounds. */
    [[nodiscard]] Result<void> ValidatePerceptionCapacity(std::span<const AgentRuntimeState> residents,
                                                          std::span<const AgentRuntimeState> additions = {},
                                                          std::span<const std::size_t> removals = {});

    /** @brief Builds one detached structural adapter against a retained owner publication. */
    [[nodiscard]] std::unique_ptr<Runtime::SceneStructuralParticipant> MakeStructuralParticipant(
        AiSceneRuntime &runtime, std::span<const AiControllerDescriptor> descriptors,
        std::optional<AiScenePerceptionGroupInput> perception);

    /** @brief Validates and constructs detached agents with exact destination slots and generations. */
    [[nodiscard]] Result<std::vector<AgentRuntimeState>> PrepareStructuralAgents(AiSceneActivationBinding binding,
                                                                                 std::span<const AiSceneAgentDescriptor> agents,
                                                                                 std::span<const AiControllerDescriptor> descriptors,
                                                                                 const AiSceneRuntimeSettings &settings,
                                                                                 std::span<const Horo::Handle<AgentHandleTag>> slots);
}  // namespace Horo::AI::Detail
