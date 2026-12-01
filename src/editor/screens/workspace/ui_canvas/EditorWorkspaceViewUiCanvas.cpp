#include "UiCanvasWorkspaceAction.h"
#include "UiCanvasWorkspaceDocument.h"
#include "editor/screens/workspace/EditorWorkspaceView.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"

#include <utility>

namespace Horo::Editor {
    /** @copydoc EditorWorkspaceView::TakeUiCanvasWorkspaceAction */
    UiCanvasWorkspaceAction EditorWorkspaceView::TakeUiCanvasWorkspaceAction() {
        return m_uiCanvasView.TakeWorkspaceAction();
    }

    /** @copydoc EditorWorkspaceView::DrawUiCanvasDocument */
    bool EditorWorkspaceView::DrawUiCanvasDocument(const UiCanvasWorkspaceDocument *document,
                                                   EditorWorkspaceViewCommandData &outCommand) const {
        UiCanvasWorkspaceAction action;
        if (!m_uiCanvasView.Draw(document, action))
            return false;
        if (action.kind == UiCanvasActionKind::None)
            return true;

        m_uiCanvasView.StageWorkspaceAction(std::move(action));
        outCommand.command = EditorWorkspaceViewCommand::UiCanvas;
        return true;
    }
}  // namespace Horo::Editor
