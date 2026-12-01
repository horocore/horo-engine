#include "UiCanvasWorkspaceAction.h"
#include "UiCanvasWorkspaceDocument.h"
#include "editor/screens/workspace/EditorWorkspaceView.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace Horo::Editor {
    namespace {
        constexpr std::array CanvasRoutes{
            EditorWorkspaceViewCommand::None,
            EditorWorkspaceViewCommand::UiCanvasSelect,
            EditorWorkspaceViewCommand::UiCanvasCreate,
            EditorWorkspaceViewCommand::UiCanvasMove,
            EditorWorkspaceViewCommand::UiCanvasSearch,
            EditorWorkspaceViewCommand::UiCanvasUndo,
            EditorWorkspaceViewCommand::UiCanvasRedo,
            EditorWorkspaceViewCommand::UiCanvasSave,
            EditorWorkspaceViewCommand::UiCanvasApplyPresentation,
            EditorWorkspaceViewCommand::UiCanvasSelectTheme,
            EditorWorkspaceViewCommand::UiCanvasUpdatePreview,
            EditorWorkspaceViewCommand::UiCanvasCommitLayout,
            EditorWorkspaceViewCommand::UiCanvasReload,
            EditorWorkspaceViewCommand::UiCanvasRecover,
            EditorWorkspaceViewCommand::UiCanvasDiscardRecovery,
        };
        static_assert(CanvasRoutes.size() == static_cast<std::size_t>(UiCanvasActionKind::Count));
    }  // namespace

    /** @copydoc EditorWorkspaceView::DrawUiCanvasDocument */
    bool EditorWorkspaceView::DrawUiCanvasDocument(const EditorWorkspaceViewModel &viewModel,
                                                   EditorWorkspaceViewCommandData &outCommand) const {
        const auto active = viewModel.workspacePanelHost.ActiveDocument();
        const auto document = std::ranges::find_if(viewModel.uiCanvasDocuments, [active](const auto &entry) {
            return entry.identity.instance == active;
        });
        UiCanvasWorkspaceAction action;
        const auto *selected = document == viewModel.uiCanvasDocuments.end() ? nullptr : &*document;
        if (!m_uiCanvasView.Draw(selected, action))
            return false;
        if (action.kind == UiCanvasActionKind::None)
            return true;

        outCommand.command = CanvasRoutes[static_cast<std::size_t>(action.kind)];
        outCommand.documentInstance = action.document;
        outCommand.uiCanvasState = action.state;
        outCommand.uiCanvasRecovery = std::move(action.recovery);
        outCommand.uiCanvasElement = action.element;
        outCommand.uiCanvasKind = action.elementKind;
        outCommand.uiCanvasPreviewState = std::move(action.preview);
        outCommand.uiCanvasLayoutDelta = action.layoutDelta;
        outCommand.uiCanvasMove = std::move(action.move);
        outCommand.uiCanvasPresentation = std::move(action.presentation);
        outCommand.uiCanvasSelectionRevision = action.selectionRevision;
        outCommand.uiCanvasDocumentRevision = action.documentRevision;
        outCommand.uiCanvasInspectorAssets = action.assets;
        outCommand.uiCanvasInspectorStyles = action.styles;
        outCommand.uiCanvasInspectorResourcePublication = action.resourcePublication;
        outCommand.uiCanvasTheme = action.theme;
        if (action.search)
            outCommand.stringPayload = std::move(action.search);
        return true;
    }
}  // namespace Horo::Editor
