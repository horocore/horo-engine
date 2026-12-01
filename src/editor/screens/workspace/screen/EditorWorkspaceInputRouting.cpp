#include "EditorWorkspaceInputRouting.h"
#include "editor/screens/workspace/commands/WorkspaceAiDocumentCommands.h"

#include "editor/input/WorkspaceHistoryShortcut.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"

#include <algorithm>
#include <array>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Projects a shared history shortcut into the active document's operation type. */
        template <typename Operation>
        std::optional<Operation> DocumentHistoryOperation(const std::optional<WorkspaceHistoryShortcut> shortcut) {
            if (!shortcut)
                return {};
            using enum WorkspaceHistoryShortcut;
            switch (*shortcut) {
                case Save:
                    return Operation::Save;
                case Redo:
                    return Operation::Redo;
                case Undo:
                    return Operation::Undo;
            }
            return {};
        }

        /** @brief Runs scene shortcuts only after the workspace's application/text/popup priority has admitted them. */
        void RouteSceneInput(Input::InputRouter &router, const Input::InputContextToken &context, const EditorWorkspaceViewModel &model,
                             EditorWorkspaceViewCommandData &command, const bool activePCGDocument) {
            const auto pressed = [&](const char *id) {
                return router.ReadAction(context, Input::ActionId{id}).pressed;
            };
            if (activePCGDocument) {
                if (pressed(kActionDelete))
                    command.command = EditorWorkspaceViewCommand::DeleteSelectedObjects;
                return;
            }
            constexpr std::array tools{std::pair{kActionToolSelect, EditorTransformTool::Select},
                                       std::pair{kActionToolMove, EditorTransformTool::Move},
                                       std::pair{kActionToolRotate, EditorTransformTool::Rotate},
                                       std::pair{kActionToolScale, EditorTransformTool::Scale}};
            for (const auto &[action, tool] : tools) {
                if (pressed(action)) {
                    command.command = EditorWorkspaceViewCommand::ChangeTransformTool;
                    command.transformToolPayload = tool;
                    return;
                }
            }
            if (!model.primarySelection)
                return;
            if (pressed(kActionDuplicate)) {
                command.command = EditorWorkspaceViewCommand::DuplicateObject;
                command.objectPayload = model.primarySelection;
            } else if (pressed(kActionDelete)) {
                command.command = EditorWorkspaceViewCommand::DeleteObject;
                command.objectPayload = model.primarySelection;
            }
        }
    }  // namespace

    /** @copydoc RouteWorkspaceInputAction */
    void RouteWorkspaceInputAction(Input::InputRouter &router, const Input::InputContextToken &context,
                                   const EditorWorkspaceViewModel &model, EditorWorkspaceViewCommandData &command,
                                   const bool activePCGDocument, const WorkspaceInputCapture capture) {
        const bool allowHistory = !command.sourceTextInputOwned && !capture.textInputRequested && !capture.popupOpen;
        const auto readHistory = [&] { return ReadWorkspaceHistoryShortcut(router, context, allowHistory); };
        const auto blackboard = std::ranges::find_if(model.blackboardDocuments, [&](const auto &entry) {
            return entry.snapshot.document.instance == model.workspacePanelHost.ActiveDocument();
        });
        if (blackboard != model.blackboardDocuments.end()) {
            const auto &snapshot = blackboard->snapshot;
            if (const auto operation = DocumentHistoryOperation<BlackboardDocumentOperation>(readHistory())) {
                command.command = EditorWorkspaceViewCommand::BlackboardDocument;
                command.blackboard =
                    BlackboardWorkspaceRequest{.fence = {snapshot.document.instance, snapshot.revision}, .operation = *operation};
            }
            return;
        }
        const auto query = std::ranges::find_if(model.environmentQueryDocuments, [&](const auto &entry) {
            return entry.identity.instance == model.workspacePanelHost.ActiveDocument();
        });
        if (query != model.environmentQueryDocuments.end()) {
            if (!query->settings && !query->perception)
                return;
            if (const auto operation = DocumentHistoryOperation<EnvironmentQueryEditAction>(readHistory()))
                command = MakeEnvironmentQueryEditCommand(*query, *operation);
            return;
        }
        const auto decision = std::ranges::find_if(model.decisionGraphDocuments, [&](const auto &entry) {
            return entry.identity.instance == model.workspacePanelHost.ActiveDocument();
        });
        if (decision != model.decisionGraphDocuments.end()) {
            if (!decision->editable)
                return;
            if (const auto operation = DocumentHistoryOperation<DecisionHistoryAction>(readHistory()))
                command = MakeDecisionHistoryCommand(*decision, *operation);
            return;
        }
        const auto history = readHistory();
        if (history == WorkspaceHistoryShortcut::Save) {
            command.command = EditorWorkspaceViewCommand::SaveScene;
            for (const auto &source : model.sourceDocuments) {
                if (source.Identity().instance == model.workspacePanelHost.ActiveDocument()) {
                    command.command = EditorWorkspaceViewCommand::SaveSourceDocument;
                    command.sourceSave = SourceSaveRequest{source.Identity().instance, source.Revision(), {}};
                    break;
                }
            }
            return;
        }
        if (history) {
            command.command = history == WorkspaceHistoryShortcut::Redo ? EditorWorkspaceViewCommand::RedoScene
                                                                       : EditorWorkspaceViewCommand::UndoScene;
            return;
        }
        if (!allowHistory)
            return;
        RouteSceneInput(router, context, model, command, activePCGDocument);
    }
}  // namespace Horo::Editor
