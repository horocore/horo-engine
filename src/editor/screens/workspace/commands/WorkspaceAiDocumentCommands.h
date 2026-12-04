#pragma once

/** @file WorkspaceAiDocumentCommands.h @brief Adapts AI document projections to fenced workspace commands. */

#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/commands/WorkspaceAiAuthoringRequests.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocument.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryWorkspaceDocument.h"

#include <optional>
#include <utility>

namespace Horo::Editor {
    /** @brief Makes an exact Query edit or history command for the active workspace document. */
    inline EditorWorkspaceViewCommandData MakeEnvironmentQueryEditCommand(const EnvironmentQueryWorkspaceDocument &document,
                                                                          EnvironmentQueryEditAction action,
                                                                          std::optional<AI::BuiltinPointQuerySettings> settings = {},
                                                                          EnvironmentQueryStageChange stageChange = {}) {
        return {.command = EditorWorkspaceViewCommand::EditEnvironmentQuery,
                .ai = WorkspaceAiAuthoringRequests{.environmentQueryEdit =
                                                       EnvironmentQueryEditRequest{{document.identity.instance, document.revision},
                                                                                   action,
                                                                                   std::move(settings),
                                                                                   std::move(stageChange),
                                                                                   document.recovery}}};
    }

    /** @brief Routes the shared Decision save/undo/redo action to the focused family. */
    inline EditorWorkspaceViewCommandData MakeDecisionHistoryCommand(const DecisionGraphWorkspaceDocument &document,
                                                                     DecisionHistoryAction action) {
        if (document.family == AI::DecisionPlanKind::Utility) {
            auto operation = UtilityGraphEditOperation::Save;
            if (action == DecisionHistoryAction::Undo)
                operation = UtilityGraphEditOperation::Undo;
            if (action == DecisionHistoryAction::Redo)
                operation = UtilityGraphEditOperation::Redo;
            return {.command = EditorWorkspaceViewCommand::EditDecisionUtilityGraph,
                    .ai = WorkspaceAiAuthoringRequests{.utilityGraphEdit = UtilityGraphEditRequest{.instance = document.identity.instance,
                                                                                                   .revision = document.revision,
                                                                                                   .operation = operation}}};
        }
        if (document.family == AI::DecisionPlanKind::BehaviorTree) {
            auto operation = BehaviorTreeEditOperation::Save;
            if (action == DecisionHistoryAction::Undo)
                operation = BehaviorTreeEditOperation::Undo;
            if (action == DecisionHistoryAction::Redo)
                operation = BehaviorTreeEditOperation::Redo;
            return {.command = EditorWorkspaceViewCommand::EditDecisionBehaviorTree,
                    .ai = WorkspaceAiAuthoringRequests{.behaviorTreeEdit = BehaviorTreeEditRequest{.instance = document.identity.instance,
                                                                                                   .revision = document.revision,
                                                                                                   .operation = operation}}};
        }
        auto operation = StateMachineEditOperation::Save;
        if (action == DecisionHistoryAction::Undo)
            operation = StateMachineEditOperation::Undo;
        if (action == DecisionHistoryAction::Redo)
            operation = StateMachineEditOperation::Redo;
        return {.command = EditorWorkspaceViewCommand::EditDecisionStateMachine,
                .ai = WorkspaceAiAuthoringRequests{.stateMachineEdit = StateMachineEditRequest{.instance = document.identity.instance,
                                                                                               .revision = document.revision,
                                                                                               .operation = operation}}};
    }
}  // namespace Horo::Editor
