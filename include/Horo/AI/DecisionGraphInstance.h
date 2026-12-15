#pragma once
/** @file DecisionGraphInstance.h
 * @brief Host-driven BT/HSM/Utility composition with independently allocated call occurrences and no scheduler ownership.
 */
#include "Horo/AI/AiDecisionTaskReservation.h"
#include "Horo/AI/DecisionGraphCompiler.h"
#include "Horo/AI/DecisionStepTrace.h"
#include "Horo/AI/LocalLearnedPolicy.h"

namespace Horo::AI {
    class IDecisionQueryTaskBinder;

    /** @brief Actual owner-issued range and operation identity; compilation never invents task/provider identities. */
    struct DecisionGraphInstanceBinding final {
        BlackboardInstanceBinding blackboard;
        AiTaskOperationContext operation;
        std::uint32_t firstTaskSlot{};
        std::uint64_t availableTaskSlots{};
        std::uint32_t firstTaskGeneration{1};
    };

    /** @brief One committed host observation. Every member call sees the same frozen agent blackboard and tick.
     * Current M3 calls require the same admitted agent schema across the closure; mismatched schemas fail compilation.
     * There is no implicit key conversion, mutable-document access or hidden blackboard owner.
     */
    struct DecisionGraphStepInput final {
        std::uint64_t tick{};
        BlackboardInstanceBinding current;
        const BlackboardSnapshot &blackboard;
        std::span<const StateMachineEventId> events;
        AiWorkBudget *utilityAgentBudget{};  /**< Required for closures containing Utility. Borrowed for this Step only. */
        AiWorkBudget *utilityGlobalBudget{}; /**< Host-issued global allowance, shared across all evaluated occurrences. */
        AiTaskResumeReason treeResumeReason{AiTaskResumeReason::FixedTick}; /**< Frozen scheduler wake for Behavior Tree tasks. */
    };

    /** @brief One revision-scoped feature tensor and the host's exact model, target and task admission. */
    struct LocalPolicyUtilityInput final {
        const LocalLearnedPolicy &model;
        const AiCapabilityDescriptorSet &tasks;
        std::span<const LocalPolicyFeature> features;
        Sha256Digest expectedModel;
        LocalPolicyTargetId target;
        std::uint32_t tensorSchemaVersion{};
        std::uint64_t blackboardRevision{};
        AiWorkBudget &work;
        CancellationToken cancellation;
    };

    /** @brief One complete executable allocation; actual decision kernels own their existing traversal/task semantics.
     * @details Create preallocates every possible call occurrence, including mutually exclusive HSM states and
     * parallel repeated references. Only selected occurrences enter execution. The host calls Step at its existing
     * AI decision boundary; this object creates no jobs, frame callbacks, Scene authority or task manager.
     */
    class DecisionGraphInstance final {
    public:
        /** @brief Creates a graph with an explicit non-Scene host's exclusive logical namespace.
         * @param plan Complete compiled closure. @param providers Exact compiler-captured executable generation.
         * @param binding Host-owned schema, parent operation and exclusive task range.
         * @return Owned graph or typed admission/storage failure before execution.
         * @details Scene hosts use the owner-issued reservation overload. This metadata does not acquire Scene authority.
         */
        [[nodiscard]] static Result<std::unique_ptr<DecisionGraphInstance>> Create(std::shared_ptr<const CookedDecisionPlan> plan,
                                                                                   std::shared_ptr<const DecisionNodeGeneration> providers,
                                                                                   DecisionGraphInstanceBinding binding);
        /** @brief Creates a graph using the actual Scene AI allocator's exclusive reservation and schema publication.
         * @param plan Complete current closure. @param providers Exact executable generation captured by the compiler.
         * @param reservation Move-only actual owner scope; consumed on success or failure without reclaiming indices.
         * @param operation Admitted parent operation; its cancellation and capability ancestors are preserved.
         * Its ownerCancellation is replaced by the reservation's actual agent-parented scope.
         * @return Owned graph retaining the reservation or typed schema/capacity/lifetime/storage failure.
         * @details Provider factories run only after owner/schema/range admission. Children use the real range with fresh
         * slot generations; the graph's destruction cancels the reservation. The raw binding overload remains for
         * explicit non-Scene composition/test owners; raw metadata is never a substitute for this actual Scene reservation.
         */
        [[nodiscard]] static Result<std::unique_ptr<DecisionGraphInstance>> Create(std::shared_ptr<const CookedDecisionPlan> plan,
                                                                                   std::shared_ptr<const DecisionNodeGeneration> providers,
                                                                                   AiDecisionTaskReservation reservation,
                                                                                   AiTaskOperationContext operation);
        /** @brief Creates a Scene graph using the exact provider generation already retained by its cooked closure.
         * @param plan Complete current closure. @param reservation Actual Scene owner's exclusive task range.
         * @param operation Admitted parent operation.
         * @return Same binding and lifecycle result as the explicit provider overload.
         */
        [[nodiscard]] static Result<std::unique_ptr<DecisionGraphInstance>> Create(std::shared_ptr<const CookedDecisionPlan> plan,
                                                                                   AiDecisionTaskReservation reservation,
                                                                                   AiTaskOperationContext operation);
        /** @brief Creates a Scene graph with explicit owner admission of authored query tasks.
         * @param plan Complete current closure. @param reservation Actual Scene owner's exclusive task range.
         * @param operation Exact parent operation. @param queryTasks Owner binder retained through occurrence teardown.
         * @return Owned graph or a typed admission or storage failure.
         */
        [[nodiscard]] static Result<std::unique_ptr<DecisionGraphInstance>> Create(std::shared_ptr<const CookedDecisionPlan> plan,
                                                                                   AiDecisionTaskReservation reservation,
                                                                                   AiTaskOperationContext operation,
                                                                                   std::shared_ptr<IDecisionQueryTaskBinder> queryTasks);
        /** @brief Logical composition-adapter allocation per occurrence; family kernels report their own extents. */
        [[nodiscard]] static std::uint64_t CoreStorageBytes(const DecisionCompiledGraph &graph) noexcept;
        [[nodiscard]] Result<AiTaskState> Step(const DecisionGraphStepInput &input);
        /** @brief Prefer the model's proposal only among eligible actions of a root Utility selector.
         * @details Tensors are borrowed for one owner-lane step. Inference is bounded by the separate host allowance.
         * The existing selector handles an unavailable, stale or ineligible proposal, and live actions keep their lease.
         */
        [[nodiscard]] Result<AiTaskState> StepWithLocalPolicy(const DecisionGraphStepInput &input, const LocalPolicyUtilityInput &policy);
        /** @brief Advances one fully admitted scheduler slice without partially evaluating a tick.
         * @param input Exact committed observation for the requested tick.
         * @param budget Scheduler-owned allowance for the current slice.
         * @return Task state, empty on exhaustion, or an original typed error. Unsupported plan shapes fail admission.
         * @details The complete graph allowance is charged before provider work. Exhaustion leaves the graph
         * unchanged. Already revoked work is retired even when the slice has no allowance.
         */
        [[nodiscard]] Result<std::optional<AiTaskState>> StepBudgeted(const DecisionGraphStepInput &input, AiWorkBudget &budget);
        /** @brief Advances one fully reserved root Utility slice with optional model preference.
         * @details Using the scheduler allowance as the inference allowance selects the authored Utility fallback.
         */
        [[nodiscard]] Result<std::optional<AiTaskState>> StepBudgetedWithLocalPolicy(const DecisionGraphStepInput &input,
                                                                                     AiWorkBudget &budget,
                                                                                     const LocalPolicyUtilityInput &policy,
                                                                                     DecisionStepTrace *trace = nullptr);
        /** @brief Advances a root Utility slice with optional model preference and task diagnostics.
         * @param input Exact committed observation for the requested tick.
         * @param budget Scheduler-owned allowance for the current slice.
         * @param policy Model proposal input and independent inference allowance.
         * @param trace Optional caller-reserved decision evidence.
         * @param providerFailure Optional advisory destination for the first live provider callback error.
         * @return The same scheduler slice outcome as the overload without task diagnostics.
         */
        [[nodiscard]] Result<std::optional<AiTaskState>> StepBudgetedWithLocalPolicy(
            const DecisionGraphStepInput &input, AiWorkBudget &budget, const LocalPolicyUtilityInput &policy, DecisionStepTrace *trace,
            std::optional<DecisionProviderFailure> *providerFailure);
        /** @brief Advances a budgeted step and optionally reports the first raw task callback error.
         * @param input Exact committed observation for the requested tick.
         * @param budget Scheduler-owned allowance for the current slice.
         * @param providerFailure Caller-owned advisory destination. Cleared for an admitted step without a live callback error.
         * @return The same scheduler slice outcome as the overload without diagnostics.
         */
        [[nodiscard]] Result<std::optional<AiTaskState>> StepBudgeted(const DecisionGraphStepInput &input, AiWorkBudget &budget,
                                                                      std::optional<DecisionProviderFailure> *providerFailure);
        /** @brief Observes the same scheduler slice after admission and before returning its one original outcome.
         * @param input Exact committed observation. @param budget Normal scheduler allowance.
         * @param trace Caller-reserved decision evidence; unchanged when admission or allowance fails.
         * @param providerFailure Optional original provider error observer.
         * @return Original budgeted step result. Recording grants no extra work or callbacks. */
        [[nodiscard]] Result<std::optional<AiTaskState>> StepBudgetedWithTrace(
            const DecisionGraphStepInput &input, AiWorkBudget &budget, DecisionStepTrace &trace,
            std::optional<DecisionProviderFailure> *providerFailure = nullptr);
        /** @brief Advances the same runtime with opt-in bounded, redacted decision evidence.
         * @param input The committed tick and immutable blackboard snapshot used by every occurrence.
         * @param trace Caller-owned destination. Invalid, off-owner or reentrant admission leaves it untouched.
         * @return The same lifecycle outcome or original typed failure as Step.
         */
        [[nodiscard]] Result<AiTaskState> StepWithTrace(const DecisionGraphStepInput &input, DecisionStepTrace &trace);
        /** @brief Tests for a mailbox wake or a running graph that needs to retire a withdrawn provider.
         * @return False off the owner lane or while a step is in progress. */
        [[nodiscard]] bool HasPendingTaskWake() const noexcept;
        /** @brief Rechecks live graph authority at the separate Gameplay intent dispatch phase.
         * @return True on the owner lane while the graph and its exact provider generation still admit dispatch. */
        [[nodiscard]] bool CanDispatchIntents() const noexcept;
        /** @brief Checks whether the root Utility graph can accept a preference for a new action selection.
         * @return True on the owner lane when the active root has yet to select an action and can still step. */
        [[nodiscard]] bool NeedsUtilityPreference() const noexcept;
        /** @brief Copies the earliest fixed deadline across active trees, Utility actions and running State Machines.
         * @return No deadline when the graph cannot be observed or has no active deadline. */
        [[nodiscard]] std::optional<std::uint64_t> NextFixedWakeTick() const noexcept;
        /** @brief Retires transient tasks so the same reserved graph can resume from its authored root.
         * @return Success, or a typed ownership or reset failure. Completed graphs keep their terminal outcome.
         * @details A failed reset leaves execution closed. The owning Scene retains its agent and Blackboard.
         */
        [[nodiscard]] Result<void> SuspendForRelevance();
        [[nodiscard]] Result<void> Cancel(AiTaskCancellationReason reason);
        ~DecisionGraphInstance();

    private:
        friend class AiSceneRuntime;
        struct OccurrenceState;
        struct CallAdapter;
        struct ActionAdapter;
        struct UtilityAdapter;
        struct StepObservation;
        struct StepScope;
        /** @brief Shares non-Scene and reserved Scene construction while retaining the optional query owner. */
        [[nodiscard]] static Result<std::unique_ptr<DecisionGraphInstance>> CreateBound(
            std::shared_ptr<const CookedDecisionPlan> plan, std::shared_ptr<const DecisionNodeGeneration> providers,
            DecisionGraphInstanceBinding binding, std::shared_ptr<IDecisionQueryTaskBinder> queryTasks);
        /** @brief Admits the exclusive Scene reservation before constructing any occurrences. */
        [[nodiscard]] static Result<std::unique_ptr<DecisionGraphInstance>> CreateReserved(
            std::shared_ptr<const CookedDecisionPlan> plan, std::shared_ptr<const DecisionNodeGeneration> providers,
            AiDecisionTaskReservation reservation, AiTaskOperationContext operation, std::shared_ptr<IDecisionQueryTaskBinder> queryTasks);
        /** @brief Rebinds an executable-equivalent closure without discarding active call state or mailboxes.
         * @param candidate Current cooked revision of the same root.
         * @return True after a no-callback compatible replacement, false for a safely restartable mismatch, or owner error.
         * @pre The Scene owner has validated its exact predecessor and completed the current scheduler tick. */
        [[nodiscard]] Result<bool> TryRetainCompatibleClosure(const std::shared_ptr<const CookedDecisionPlan> &candidate);
        /** @brief Checks whether the entire live closure can be retained without changing any occurrence. */
        [[nodiscard]] Result<bool> ValidateRetainedClosure(const std::shared_ptr<const CookedDecisionPlan> &candidate) const;
        /** @brief Rebinds every occurrence after successful validation under the same owner fence. */
        void PublishRetainedClosure(const std::shared_ptr<const CookedDecisionPlan> &candidate) noexcept;
        /** @brief Validates one occurrence's layout, callback bindings and instance before any rebind. */
        [[nodiscard]] Result<bool> ValidateRetainedOccurrence(std::size_t index, const CookedDecisionPlan &candidate) const;
        /** @brief Rebinds one validated occurrence without restarting work or invoking a provider. */
        void PublishRetainedOccurrence(std::size_t index, const CookedDecisionPlan &candidate) noexcept;
        /** @brief Shares the exact evaluation path for traced and untraced steps. */
        [[nodiscard]] Result<AiTaskState> StepImpl(const DecisionGraphStepInput &input, DecisionStepTrace *trace);
        /** @brief Admits one scheduler slice before writing optional evidence. */
        [[nodiscard]] Result<std::optional<AiTaskState>> StepBudgetedImpl(const DecisionGraphStepInput &input, AiWorkBudget &budget,
                                                                          DecisionStepTrace *trace,
                                                                          std::optional<DecisionProviderFailure> *providerFailure,
                                                                          const LocalPolicyUtilityInput *policy = nullptr);
        /** @brief Initializes and seals optional evidence around an already admitted execution. */
        [[nodiscard]] Result<AiTaskState> StepRecorded(const DecisionGraphStepInput &input, DecisionStepTrace *trace,
                                                       std::optional<DecisionProviderFailure> *providerFailure = nullptr,
                                                       const LocalPolicyUtilityInput *policy = nullptr);
        /** @brief Runs one admitted step using the existing evaluation and cancellation boundaries. */
        [[nodiscard]] Result<AiTaskState> StepValidated(const DecisionGraphStepInput &input, DecisionStepTrace *trace,
                                                        std::optional<DecisionProviderFailure> *providerFailure,
                                                        const LocalPolicyUtilityInput *policy);
        /** @brief Correlates a record to the exact compiled call and its stable caller. */
        [[nodiscard]] DecisionTraceOccurrence TraceOccurrence(std::size_t index) const noexcept;
        /** @brief Copies exact active task identities, without advancing or calling any Decision providers. */
        [[nodiscard]] std::size_t CopyActiveTasks(std::span<DecisionActiveTask> output) const noexcept;
        /** @brief Copies the state and last transition reported by the actual HSM kernel. */
        void TraceMachine(std::size_t index, const StateMachineStepResult &step) const noexcept;
        /** @brief Copies the complete bounded committed transition chain, including before a later failure. */
        void TraceMachineTransitions(std::size_t index) const noexcept;
        [[nodiscard]] static Result<void> Admit(const std::shared_ptr<const CookedDecisionPlan> &plan,
                                                const std::shared_ptr<const DecisionNodeGeneration> &providers,
                                                const DecisionGraphInstanceBinding &binding);
        /** @brief Requires host allowances only for closures that contain Utility. */
        [[nodiscard]] bool UtilityBudgetsAvailable(const DecisionGraphStepInput &input) const noexcept;
        [[nodiscard]] Result<void> ValidateStep(const DecisionGraphStepInput &input) const;
        /** @brief Borrows the active tree or selected Utility action of one occurrence. */
        [[nodiscard]] static const BehaviorTreeInstance *ActiveAction(const OccurrenceState &occurrence) noexcept;
        [[nodiscard]] Result<void> BuildOccurrence(std::size_t index, IDecisionQueryTaskBinder *queryTasks);
        [[nodiscard]] Result<void> ResetOccurrence(std::size_t index);
        [[nodiscard]] Result<AiTaskState> Advance(std::size_t index);
        /** @brief Advances one Utility occurrence using its canonical task kernel and host allowances. */
        [[nodiscard]] Result<AiTaskState> AdvanceUtility(std::size_t index);
        [[nodiscard]] TaskId InferUtilityPreference(const LocalPolicyUtilityInput &policy,
                                                    const DecisionGraphStepInput &input) const noexcept;
        /** @brief Prepares Utility action runners with disjoint owner-issued task slots. */
        [[nodiscard]] Result<void> BuildUtility(std::size_t index, IDecisionQueryTaskBinder *queryTasks);
        /** @brief Advances one admitted state-machine occurrence and captures its optional step evidence. */
        [[nodiscard]] Result<AiTaskState> AdvanceMachine(std::size_t index);
        [[nodiscard]] Result<AiTaskState> Call(std::size_t parent, DecisionNodeId node, bool entering);
        [[nodiscard]] Result<void> BeginCall(std::size_t parent, DecisionNodeId node);
        void EndCall(std::size_t parent, DecisionNodeId node, AiTaskCancellationReason reason) noexcept;
        void StopOccurrence(std::size_t index, AiTaskCancellationReason reason) noexcept;
        /** @brief Retires the closure from leaves to root. */
        void StopOccurrences(AiTaskCancellationReason reason) noexcept;
        [[nodiscard]] std::size_t FindChild(std::size_t parent, DecisionNodeId node) const noexcept;
        [[nodiscard]] AiTaskOperationContext Operation(std::size_t index, TaskId task, std::uint32_t offset,
                                                       std::uint32_t generation) const;
        [[nodiscard]] bool Available() const noexcept;
        std::shared_ptr<const CookedDecisionPlan> plan_;
        std::shared_ptr<const DecisionNodeGeneration> providers_;
        DecisionGraphInstanceBinding binding_;
        std::vector<std::unique_ptr<OccurrenceState>> occurrences_;
        std::thread::id owner_;
        bool usesUtility_{};
        bool evaluating_{};
        bool shutdown_{};
        std::uint64_t lastTick_{};
        const StepObservation *input_{};
        DecisionStepTrace *trace_{};
        std::optional<AiDecisionTaskReservation> reservation_;
    };

    /** @brief Planned canonical HSM additions, to be placed on the existing source/runner types, not a parallel runner.
     * StateMachineState owns optional DecisionSubplanCall plus explicit DecisionStateTerminal.
     * StateMachineTransition owns optional child AiTaskState guard, valid only for a source state with a call.
     * Entry: ancestor-first entry action, then that state's child starts on its update boundary.
     * Update: normal action followed by one child step, before transition selection.
     * Exit: descendant-first child cancellation/cleanup precedes that state's exit action.
     * Terminal state: complete entry first, publish its explicit outcome without further update/transition work.
     * Owner cancellation: cancel/cleanup children, invoke no new state entry/update/exit actions after revocation.
     * Re-entry: reset only that occurrence subtree and advance existing nonwrapping task generations.
     */
}  // namespace Horo::AI
