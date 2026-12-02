#include "SourceDocumentCloseActions.h"

#include "Horo/Editor/BlackboardReferenceEdit.h"
#include "Horo/Editor/SourceDocumentErrors.h"
#include "Horo/Editor/SourceSaveRequest.h"
#include "Horo/Editor/UiCanvasEditTypes.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/ai/decisions/DecisionGraphDocumentFence.h"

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
    } // namespace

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
