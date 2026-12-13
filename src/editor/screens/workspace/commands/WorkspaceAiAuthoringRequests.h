#pragma once

/** @file WorkspaceAiAuthoringRequests.h @brief Typed requests for workspace AI source creation and edits. */

#include "editor/screens/workspace/ai/AiAssetCreationRequests.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardDocumentIntent.h"
#include "editor/screens/workspace/ai/decisions/DecisionExternalIntent.h"
#include "editor/screens/workspace/ai/decisions/graph/DecisionGraphLayoutTypes.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionDocumentIntents.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryCreationRequest.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryWorkspaceIntents.h"

#include <optional>

namespace Horo::Editor {
    /** @brief Passive detached values admitted by the active workspace command and exact document fences. */
    struct WorkspaceAiAuthoringRequests final {
        std::optional<BlackboardWorkspaceRequest> blackboard;
        std::optional<EnvironmentQueryCreationRequest> newEnvironmentQuery;
        std::optional<BlackboardCreationRequest> newBlackboard;
        std::optional<StateMachineCreationRequest> newStateMachine;
        std::optional<TaskDecisionCreationRequest> newTaskDecision;
        std::optional<InitialTreeQueryReviewRequest> initialTreeQueryReview;
        std::optional<EnvironmentQueryEditRequest> environmentQueryEdit;
        std::optional<StateMachineEditRequest> stateMachineEdit;
        std::optional<BehaviorTreeEditRequest> behaviorTreeEdit;
        std::optional<UtilityGraphEditRequest> utilityGraphEdit;
        std::optional<DecisionGraphLayoutRequest> decisionLayoutEdit;
        std::optional<DecisionExternalRequest> decisionExternal;
    };
}  // namespace Horo::Editor
