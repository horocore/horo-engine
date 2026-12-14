#include "SourceDocumentCloseActions.h"

#include "Horo/Editor/BlackboardReferenceEdit.h"
#include "Horo/Editor/EditorModalHost.h"
#include "Horo/Editor/SourceDocumentErrors.h"
#include "Horo/Editor/SourceDocumentService.h"
#include "Horo/Editor/SourceSaveRequest.h"
#include "Horo/Editor/UiCanvasEditTypes.h"
#include "WorkspaceSourceDocumentCommands.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/ai/WorkspaceAiPresentation.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardWorkspaceDocument.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocument.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocumentFence.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryDocumentFence.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryWorkspaceDocument.h"
#include "editor/screens/workspace/ui_canvas/UiCanvasWorkspaceDocument.h"

#include <algorithm>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Captures the exact workspace state consumed by the corresponding controller method. */
        template <auto Resolve, typename Request>
        SourceDocumentCloseModal::Close BindClose(EditorWorkspaceController &controller, Request request) {
            return [&controller, request](const SourceCloseDecision decision) {
                return (controller.*Resolve)(request, decision);
            };
        }
    }  // namespace

    /** @copydoc BindSourceDocumentClose(EditorWorkspaceController&,SourceSaveRequest) */
    SourceDocumentCloseModal::Close BindSourceDocumentClose(EditorWorkspaceController &controller, SourceSaveRequest request) {
        return [&controller, request = std::move(request)](const SourceCloseDecision decision) {
            EditorWorkspaceViewCommandData command;
            command.command = EditorWorkspaceViewCommand::CloseSourceDocument;
            command.sourceSave = request;
            command.sourceCloseDecision = decision;
            controller.ProcessCommand(command);
            const auto &outcome = controller.SourceCloseOutcome();
            return outcome ? *outcome : Result<bool>::Failure(MakeError(SourceDocumentErrors::Invalid));
        };
    }

    /** @copydoc BindSourceDocumentClose(EditorWorkspaceController&,UiCanvasDocumentStateId) */
    SourceDocumentCloseModal::Close BindSourceDocumentClose(EditorWorkspaceController &controller, UiCanvasDocumentStateId state) {
        return BindClose<&EditorWorkspaceController::ResolveUiCanvasClose>(controller, state);
    }

    /** @copydoc BindSourceDocumentClose(EditorWorkspaceController&,BlackboardDocumentFence) */
    SourceDocumentCloseModal::Close BindSourceDocumentClose(EditorWorkspaceController &controller, BlackboardDocumentFence fence) {
        return BindClose<&EditorWorkspaceController::ResolveBlackboardClose>(controller, fence);
    }

    /** @copydoc BindSourceDocumentClose(EditorWorkspaceController&,DecisionGraphDocumentFence) */
    SourceDocumentCloseModal::Close BindSourceDocumentClose(EditorWorkspaceController &controller, DecisionGraphDocumentFence fence) {
        return BindClose<&EditorWorkspaceController::ResolveDecisionGraphClose>(controller, fence);
    }

    /** @copydoc BindSourceDocumentClose(EditorWorkspaceController&,EnvironmentQueryDocumentFence) */
    SourceDocumentCloseModal::Close BindSourceDocumentClose(EditorWorkspaceController &controller, EnvironmentQueryDocumentFence fence) {
        return BindClose<&EditorWorkspaceController::ResolveEnvironmentQueryClose>(controller, fence);
    }
}  // namespace Horo::Editor

namespace Horo::Editor::WorkspaceScreenDetail {
    /** @copydoc WorkspaceSourceDocumentCommands::OpenCloseModal */
    bool WorkspaceSourceDocumentCommands::OpenCloseModal(EditorWorkspaceController &controller,
                                                         const EditorWorkspaceViewCommandData &command, EditorModalHost &modalHost,
                                                         const EditorGuiContext &context) {
        if (!command.documentInstance)
            return false;
        const auto instance = *command.documentInstance;
        const auto open = [&](SourceDocumentCloseModal::Close close, const std::string &name) {
            static_cast<void>(
                modalHost.OpenRoot(std::make_unique<SourceDocumentCloseModal>(context, closeLifetime_, std::move(close), name)));
            return true;
        };
        const auto snapshot = controller.SourceDocuments().Snapshot(instance);
        if (snapshot.HasValue() && snapshot.Value().Dirty()) {
            const SourceSaveRequest request{instance, snapshot.Value().Revision(), {}};
            return open(BindSourceDocumentClose(controller, request), snapshot.Value().Identity().key.source.Value());
        }
        const auto &view = controller.ViewModel();
        const auto canvas = std::ranges::find_if(view.uiCanvasDocuments, [instance](const auto &document) {
            return document.identity.instance == instance && document.dirty;
        });
        if (canvas != view.uiCanvasDocuments.end())
            return open(BindSourceDocumentClose(controller, canvas->state), canvas->identity.key.source.Value());
        const auto query = std::ranges::find_if(view.Ai().environmentQueryDocuments, [instance](const auto &entry) {
            return entry.identity.instance == instance && entry.dirty;
        });
        if (query != view.Ai().environmentQueryDocuments.end()) {
            const EnvironmentQueryDocumentFence fence{instance, query->revision};
            return open(BindSourceDocumentClose(controller, fence), query->identity.key.source.Value());
        }
        const auto blackboard = std::ranges::find_if(view.Ai().blackboardDocuments, [instance](const auto &document) {
            return document.snapshot.document.instance == instance && document.snapshot.dirty;
        });
        if (blackboard != view.Ai().blackboardDocuments.end()) {
            const auto &schema = blackboard->snapshot;
            const BlackboardDocumentFence fence{instance, schema.revision};
            return open(BindSourceDocumentClose(controller, fence), schema.document.key.source.Value());
        }
        const auto graph = std::ranges::find_if(view.Ai().decisionGraphDocuments, [instance](const auto &document) {
            return document.identity.instance == instance && document.dirty;
        });
        if (graph == view.Ai().decisionGraphDocuments.end())
            return false;
        const DecisionGraphDocumentFence fence{instance, graph->revision};
        return open(BindSourceDocumentClose(controller, fence), graph->identity.key.source.Value());
    }
}  // namespace Horo::Editor::WorkspaceScreenDetail
