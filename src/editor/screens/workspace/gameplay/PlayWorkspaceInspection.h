#pragma once

/** @file PlayWorkspaceInspection.h @brief Decision and query evidence presented by the workspace during Play. */

#include "editor/gameplay/EditorPlayInspection.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocumentFence.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace Horo::Editor {
    /** @brief Requests focus for a node in the exact opened Decision document revision. */
    struct PlayDecisionGraphFocus final {
        DecisionGraphDocumentFence fence;
        AI::DecisionNodeId node;
        std::uint64_t request{};
    };

    /** @brief Detached Play observations published by the workspace lane before presentation. */
    struct PlayWorkspaceInspection final {
        Runtime::SceneRuntimeId aiPolicyScene;
        std::optional<EditorPlayAiPolicy> aiPolicy; /**< Detached once for the admitted Play Scene, independent of selection. */
        std::optional<EditorPlayDecisionProblem> decisionProblem;
        std::optional<PlayDecisionGraphFocus> decisionGraphFocus;
        bool decisionGraphUnavailable{};
        bool decisionObjectAvailable{};
        std::vector<EditorPlayAgentInspection> agents;
        std::optional<EditorPlayDecisionDebugState> decisionDebug;
        std::optional<EditorPlayDecisionReloadRequest> decisionReload;
        std::optional<EditorPlayDecisionReloadOutcome> decisionReloadOutcome;
        DocumentInstanceId queryDocument;
        EditorPlayQueryInspection queryInspection;
    };
}  // namespace Horo::Editor
