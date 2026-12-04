#pragma once
/** @file AIRuntimeCapability.h
 * @brief Revocable owner-thread AI access without a runtime pointer or backend service.
 */
#include "Horo/AI/AICapabilityDescriptors.h"
#include "Horo/AI/AISceneComponents.h"
#include "Horo/AI/AITaskLifecycle.h"
#include "Horo/AI/BlackboardInstance.h"
#include "Horo/Runtime/Scene/EntityIdentity.h"

#include <memory>
#include <thread>

namespace Horo::AI {
    class AiSceneRuntime;

    namespace Detail {
        struct AiSceneRuntimeState;
    }

    /** @brief Copied facts about one exact executing task. */
    struct AiCapabilityTaskSnapshot final {
        TaskHandle handle;
        TaskId definition;
        AiTaskState state{AiTaskState::Idle};
        std::optional<AiTaskTerminalResult> terminal;
        std::shared_ptr<const Telemetry::OperationContext> diagnostics; /**< Original host-owned immutable capture, empty when omitted. */
    };

    /**
     * @brief Scene-owner-issued access shared by native and script adapters.
     * @details Calls execute synchronously on the issuing simulation safe-point thread. The weak publication
     * never retains a scene. Replacement, shutdown, disabled agents, and cancelled grants fail closed.
     * Handles are process-local and must never be persisted. Blackboard writes use the existing atomic batch owner.
     */
    class AiRuntimeCapability final {
    public:
        AiRuntimeCapability() = default;
        /** @brief Checks the exact publication and simulation thread without looking up an agent.
         * @return Success or typed unavailable/revoked-owner failure. */
        [[nodiscard]] Result<void> ValidateAtSafePoint() const;
        /** @brief Resolves a durable ID in the exact bound publication. @param agent Authored identity. @return Exact handle or typed
         * failure. */
        [[nodiscard]] Result<AgentHandle> ResolveAgent(AgentId agent) const;
        /** @brief Reads the exact live entity of an admitted AI agent.
         * @param agent Exact active agent generation. @return Copied Scene identity or a typed stale/owner error.
         */
        [[nodiscard]] Result<Runtime::EntityRef> ResolveAgentOwner(AgentHandle agent) const;
        /** @brief Captures the exact admitted agent's cancellation ancestry for host-owned work.
         * @param agent Exact active generation.
         * @return Detached read-only cancellation token, or a typed stale/owner failure.
         * @details Capture on the Scene owner lane. The token does not own the Scene or any provider and
         * is revoked on disable, despawn, restore and shutdown before old work can publish.
         */
        [[nodiscard]] Result<CancellationToken> CaptureAgentLifetime(AgentHandle agent) const;
        /** @brief Starts an admitted definition. @param agent Exact agent. @param task Inert registered metadata. @param cancellation Grant
         * lifetime.
         * @param diagnostics Copied operation lineage. @return Exact task or typed failure. */
        [[nodiscard]] Result<TaskHandle> StartTask(AgentHandle agent, const AiCapabilityTaskDescriptor &task,
                                                   CancellationToken cancellation, const Telemetry::OperationContext &diagnostics) const;
        /** @brief Starts without constructing a caller-side diagnostic container.
         * @param agent Exact agent. @param task Registered metadata. @param cancellation Grant lifetime.
         * @return Exact task execution or typed failure. */
        [[nodiscard]] Result<TaskHandle> StartTask(AgentHandle agent, const AiCapabilityTaskDescriptor &task,
                                                   CancellationToken cancellation = {}) const;
        /** @brief Copies current task facts. @param agent Exact agent. @param task Exact execution. @return Owned facts or stale failure.
         */
        [[nodiscard]] Result<AiCapabilityTaskSnapshot> InspectTask(AgentHandle agent, TaskHandle task) const;
        /** @brief Cancels an exact execution idempotently. @param agent Exact agent. @param task Exact execution. @return Transition or
         * typed failure. */
        [[nodiscard]] Result<AiTaskTransitionDisposition> CancelTask(AgentHandle agent, TaskHandle task) const;
        /** @brief Cancels the exact execution while preserving the downstream cancellation reason.
         * @param agent Exact agent. @param task Exact execution. @param reason Original owner reason.
         * @return Transition or typed failure.
         */
        [[nodiscard]] Result<AiTaskTransitionDisposition> CancelTask(AgentHandle agent, TaskHandle task,
                                                                     AiTaskCancellationReason reason) const;
        /** @brief Publishes successful completion through the common lifecycle. @param agent Exact agent. @param task Exact execution.
         * @return Transition or typed failure; cancellation takes precedence. */
        [[nodiscard]] Result<AiTaskTransitionDisposition> CompleteTask(AgentHandle agent, TaskHandle task) const;
        /** @brief Publishes downstream failure without replacing a terminal result.
         * @param agent Exact agent. @param task Exact execution. @param failure Original typed cause and family.
         * @return Transition or typed failure.
         */
        [[nodiscard]] Result<AiTaskTransitionDisposition> FailTask(AgentHandle agent, TaskHandle task, AiTaskFailureDetail failure) const;
        /** @brief Releases terminal resources exactly once; running work must be completed or cancelled first.
         * @param agent Exact agent. @param task Exact execution. @return Success or typed lifecycle failure. */
        [[nodiscard]] Result<void> ReleaseTask(AgentHandle agent, TaskHandle task) const;
        /** @brief Reads one copied value without copying a whole blackboard. @param agent Exact agent. @param key Stable key. @return Value
         * or typed failure. */
        [[nodiscard]] Result<std::optional<BlackboardValue>> ReadBlackboard(AgentHandle agent, BlackboardKeyId key) const;
        /** @brief Creates a detached revision-fenced batch. @param agent Exact agent. @return Batch or typed failure. */
        [[nodiscard]] Result<BlackboardWriteBatch> BeginBlackboardWrite(AgentHandle agent) const;
        /** @brief Atomically commits a detached batch. @param agent Exact agent. @param batch Owned candidate. @return Changes or typed
         * failure. */
        [[nodiscard]] Result<BlackboardCommitResult> CommitBlackboardWrite(AgentHandle agent, BlackboardWriteBatch batch) const;

    private:
        /** @brief Checks common admission and forwards optional diagnostics to original host capture. */
        [[nodiscard]] Result<TaskHandle> StartTaskCaptured(AgentHandle agent, const AiCapabilityTaskDescriptor &task,
                                                           CancellationToken cancellation,
                                                           const Telemetry::OperationContext *diagnostics) const;
        friend class AiSceneRuntime;
        [[nodiscard]] Result<BlackboardCommitResult> CommitBlackboardWrite(AgentHandle agent, BlackboardWriteBatch &batch,
                                                                           bool notifyAuthorizationRefresh) const;

        AiRuntimeCapability(std::weak_ptr<Detail::AiSceneRuntimeState> state, std::thread::id owner) noexcept
            : state_(std::move(state)), owner_(owner) {}

        /** @brief Checks issuing thread and exact publication before any mutable access. */
        [[nodiscard]] Result<std::shared_ptr<Detail::AiSceneRuntimeState>> Lock() const;
        std::weak_ptr<Detail::AiSceneRuntimeState> state_;
        std::thread::id owner_;
    };
}  // namespace Horo::AI
