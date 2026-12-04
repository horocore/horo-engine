#pragma once

/** @file EditorPlayInspectionState.h @brief Detached Decision and Query observations from the current Play Scene. */

#include "EditorPlayDecisionDebugCommand.h"
#include "Horo/AI/AIIdentity.h"
#include "Horo/AI/DecisionIdentity.h"
#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Runtime/Scene/EntityIdentity.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace Horo::AI {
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

    /** @brief Admission and detached evidence for the selected Play query. */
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

    /** @brief Current debugger state and retained trace for the displayed live Agent. */
    struct EditorPlayDecisionDebugState final {
        AI::AgentHandle agent;
        bool paused{};
        bool stepPending{};
        std::optional<EditorPlayDecisionBreakpoint> breakpoint;
        std::shared_ptr<const AI::DecisionStepTrace> trace;
    };
}  // namespace Horo::Editor
