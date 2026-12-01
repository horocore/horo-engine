#pragma once

/** @file EditorPlayInspection.h @brief Detached Play inspection values and commands for Editor presentation. */
#include "Horo/AI/AIIdentity.h"
#include "Horo/AI/AITaskScheduler.h"
#include "Horo/AI/DecisionIdentity.h"
#include "Horo/AI/EnvironmentQuerySchema.h"
#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Runtime/Scene/EntityIdentity.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace Horo::AI {
    struct AiAgentInspectionSnapshot;
    class DecisionStepTrace;
    struct QueryDebugSnapshot;
}  // namespace Horo::AI

namespace Horo::Editor {
    /** @brief Exact live entity and authenticated cooked query requested by the active EQS document. */
    struct EditorPlayQueryInspectionSelection final {
        Runtime::EntityRef owner;
        AI::QueryId query;
        Sha256Digest cooked;
        bool operator==(const EditorPlayQueryInspectionSelection &) const = default;
    };

    struct EditorPlayQueryInspection final {
        bool admitted{};
        std::shared_ptr<const AI::QueryDebugSnapshot> snapshot;
    };

    /** @brief Runtime stage reported by an exact completed Decision tick. */
    enum class EditorPlayDecisionPhase : std::uint8_t {
        Evaluate,
        Commit,
        TaskProvider
    };

    /** @brief Detached runtime Problem from the selected Play scene. */
    struct EditorPlayDecisionProblem final {
        Runtime::SceneRuntimeId scene;
        std::uint64_t tick{};
        AI::AgentId agent;
        EditorPlayDecisionPhase phase{};
        Error error;
        std::optional<Runtime::EntityRef> entity; /**< Available only when the runtime verified the original entity generation. */
        AI::DecisionGraphAssetId graph;           /**< Cooked graph identity when the failing callback reported a source. */
        AI::DecisionNodeId node;                  /**< Cooked source node within graph, when available. */
    };

    /** @brief Copied Navigation registration for the exact selected Play entity. */
    struct EditorPlayAgentNavigation final {
        std::uint64_t profile{};
        std::uint64_t filter{};
        bool enabled{};
    };

    /** @brief Scheduler and subsystem budgets admitted by the active Play Scene. */
    struct EditorPlayAiPolicy final {
        AI::AiTaskSchedulerSettings scheduler;
        std::size_t perceptionLimit{};
        std::optional<std::size_t> scenePerceptionWork;
        std::size_t queryLimit{};
        std::optional<AI::QueryResultCacheLimits> queryCache;
    };

    /** @brief Owned observations captured for the exact Play Scene and agent. */
    struct EditorPlayAgentInspection final {
        Runtime::EntityRef owner;
        AI::AgentHandle agent;
        std::uint64_t tick{};
        std::shared_ptr<const AI::AiAgentInspectionSnapshot> snapshot;
        std::optional<EditorPlayAgentNavigation> navigation;
        std::shared_ptr<const AI::DecisionStepTrace> decisionTrace;
        std::optional<EditorPlayAiPolicy> policy;
    };

    /** @brief A node in one exact cooked graph occurrence. */
    struct EditorPlayDecisionBreakpoint final {
        AI::DecisionGraphAssetId graph;
        AI::DecisionNodeId node;
        std::uint32_t occurrence{};
        bool operator==(const EditorPlayDecisionBreakpoint &) const = default;
    };

    /** @brief Owner-lane commands scoped to the current Editor Play inspection view. */
    enum class EditorPlayDecisionDebugAction : std::uint8_t {
        Pause,
        Step,
        Resume,
        SetBreakpoint,
        ClearBreakpoint
    };

    struct EditorPlayDecisionDebugCommand final {
        AI::AgentHandle agent;
        EditorPlayDecisionDebugAction action{};
        std::optional<EditorPlayDecisionBreakpoint> breakpoint;
    };

    struct EditorPlayDecisionDebugState final {
        AI::AgentHandle agent;
        bool paused{};
        bool stepPending{};
        std::optional<EditorPlayDecisionBreakpoint> breakpoint;
        std::shared_ptr<const AI::DecisionStepTrace> trace;
    };
}  // namespace Horo::Editor
