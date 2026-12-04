#include "WorkspaceAiHistoryTarget.h"

#include "WorkspaceAiDocumentCommands.h"
#include "editor/screens/workspace/EditorWorkspaceActiveDocument.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardWorkspaceDocument.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocument.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryWorkspaceDocument.h"

#include <optional>

namespace Horo::Editor {
    namespace {
        /** @brief Translates the shared history action to its owner-specific operation. */
        template <typename Operation>
        [[nodiscard]] std::optional<Operation> DocumentOperation(const WorkspaceHistoryShortcut action) {
            switch (action) {
                case WorkspaceHistoryShortcut::Save:
                    return Operation::Save;
                case WorkspaceHistoryShortcut::Redo:
                    return Operation::Redo;
                case WorkspaceHistoryShortcut::Undo:
                    return Operation::Undo;
            }
            return {};
        }
    }  // namespace

    /** @copydoc WorkspaceAiHistoryTarget::WorkspaceAiHistoryTarget */
    WorkspaceAiHistoryTarget::WorkspaceAiHistoryTarget(const EditorWorkspaceViewModel &view) {
        if (const auto *blackboard = FindActiveBlackboardDocument(view)) {
            document_ = blackboard;
            return;
        }
        if (const auto *query = FindActiveEnvironmentQueryDocument(view)) {
            if (query->settings || query->perception)
                document_ = query;
            else
                document_ = ReadOnly{};
            return;
        }
        if (const auto *decision = FindActiveDecisionGraphDocument(view)) {
            if (decision->editable)
                document_ = decision;
            else
                document_ = ReadOnly{};
        }
    }

    /** @copydoc WorkspaceAiHistoryTarget::OwnsHistory */
    bool WorkspaceAiHistoryTarget::OwnsHistory() const noexcept {
        return !std::holds_alternative<std::monostate>(document_);
    }

    /** @copydoc WorkspaceAiHistoryTarget::CanRequestHistory */
    bool WorkspaceAiHistoryTarget::CanRequestHistory() const noexcept {
        return OwnsHistory() && !std::holds_alternative<ReadOnly>(document_);
    }

    /** @copydoc WorkspaceAiHistoryTarget::MakeCommand */
    EditorWorkspaceViewCommandData WorkspaceAiHistoryTarget::MakeCommand(const WorkspaceHistoryShortcut action) const {
        if (const auto *blackboard = std::get_if<const BlackboardWorkspaceDocument *>(&document_)) {
            if (const auto operation = DocumentOperation<BlackboardDocumentOperation>(action)) {
                const auto &snapshot = (*blackboard)->snapshot;
                return {.command = EditorWorkspaceViewCommand::BlackboardDocument,
                        .ai = WorkspaceAiAuthoringRequests{
                            .blackboard = BlackboardWorkspaceRequest{.fence = {snapshot.document.instance, snapshot.revision},
                                                                     .operation = *operation}}};
            }
        }
        if (const auto *query = std::get_if<const EnvironmentQueryWorkspaceDocument *>(&document_)) {
            if (const auto operation = DocumentOperation<EnvironmentQueryEditAction>(action))
                return MakeEnvironmentQueryEditCommand(**query, *operation);
        }
        if (const auto *decision = std::get_if<const DecisionGraphWorkspaceDocument *>(&document_)) {
            if (const auto operation = DocumentOperation<DecisionHistoryAction>(action))
                return MakeDecisionHistoryCommand(**decision, *operation);
        }
        return {};
    }
}  // namespace Horo::Editor
