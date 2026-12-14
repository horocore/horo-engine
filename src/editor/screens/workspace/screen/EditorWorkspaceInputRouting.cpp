#include "EditorWorkspaceInputRouting.h"

#include "Horo/Editor/SourceDocumentSnapshot.h"
#include "editor/input/WorkspaceInputShortcut.h"
#include "editor/screens/workspace/EditorWorkspaceActiveDocument.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/commands/WorkspaceAiHistoryTarget.h"

#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Gives a focused graph the history slot while leaving read-only input unconsumed. */
        void RouteAiHistory(Input::InputRouter &router, const Input::InputContextToken &context, const WorkspaceShortcutContext &focus,
                            const WorkspaceAiHistoryTarget &target, EditorWorkspaceViewCommandData &command) {
            if (!target.CanRequestHistory())
                return;
            const auto shortcut = ReadWorkspaceInputShortcut(router, context, focus);
            if (const auto *history = std::get_if<WorkspaceHistoryShortcut>(&shortcut)) {
                auto staged = target.MakeCommand(*history);
                command.command = staged.command;
                command.ai = std::move(staged.ai);
            }
        }

        /** @brief Adds the selection evidence for an admitted scene shortcut. */
        void ApplySceneShortcut(const WorkspaceInputShortcut &shortcut, const EditorWorkspaceViewModel &model,
                                EditorWorkspaceViewCommandData &command) {
            if (const auto *tool = std::get_if<EditorTransformTool>(&shortcut)) {
                command.command = EditorWorkspaceViewCommand::ChangeTransformTool;
                command.transformToolPayload = *tool;
                return;
            }
            const auto *selection = std::get_if<WorkspaceSelectionShortcut>(&shortcut);
            if (!selection)
                return;
            if (*selection == WorkspaceSelectionShortcut::DeleteGraphSelection) {
                command.command = EditorWorkspaceViewCommand::DeleteSelectedObjects;
                return;
            }
            command.command = *selection == WorkspaceSelectionShortcut::DuplicateObject ? EditorWorkspaceViewCommand::DuplicateObject
                                                                                        : EditorWorkspaceViewCommand::DeleteObject;
            command.objectPayload = model.primarySelection;
        }

        /** @brief Saves the focused source publication or sends Save to the current scene owner. */
        void StageWorkspaceSave(const EditorWorkspaceViewModel &model, EditorWorkspaceViewCommandData &command) {
            command.command = EditorWorkspaceViewCommand::SaveScene;
            if (const auto *source = FindActiveSourceDocument(model)) {
                command.command = EditorWorkspaceViewCommand::SaveSourceDocument;
                command.sourceSave = SourceSaveRequest{source->Identity().instance, source->Revision(), {}};
            }
        }
    }  // namespace

    /** @copydoc RouteWorkspaceInputAction */
    void RouteWorkspaceInputAction(Input::InputRouter &router, const Input::InputContextToken &context,
                                   const EditorWorkspaceViewModel &model, EditorWorkspaceViewCommandData &command,
                                   const bool activePCGDocument, const WorkspaceInputCapture capture) {
        WorkspaceShortcutContext focus{.textInputOwned = command.sourceTextInputOwned || capture.textInputRequested,
                                       .popupOpen = capture.popupOpen};
        const WorkspaceAiHistoryTarget aiHistory{model};
        if (aiHistory.OwnsHistory()) {
            RouteAiHistory(router, context, focus, aiHistory, command);
            return;
        }
        focus.sceneTarget = model.primarySelection ? WorkspaceSceneShortcutTarget::ObjectSelection : WorkspaceSceneShortcutTarget::Viewport;
        if (activePCGDocument)
            focus.sceneTarget = WorkspaceSceneShortcutTarget::PCGGraph;
        const auto shortcut = ReadWorkspaceInputShortcut(router, context, focus);
        if (const auto *history = std::get_if<WorkspaceHistoryShortcut>(&shortcut)) {
            if (*history == WorkspaceHistoryShortcut::Save)
                StageWorkspaceSave(model, command);
            else
                command.command = *history == WorkspaceHistoryShortcut::Redo ? EditorWorkspaceViewCommand::RedoScene
                                                                             : EditorWorkspaceViewCommand::UndoScene;
            return;
        }
        ApplySceneShortcut(shortcut, model, command);
    }
}  // namespace Horo::Editor
