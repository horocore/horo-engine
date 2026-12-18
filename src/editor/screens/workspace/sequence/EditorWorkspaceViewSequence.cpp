#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/SequenceDocument.h"
#include "SequenceDocumentView.h"
#include "SequenceWorkspaceDocument.h"
#include "editor/modals/settings/NavigationSettingsDraft.h"
#include "editor/screens/workspace/EditorWorkspaceActiveDocument.h"
#include "editor/screens/workspace/EditorWorkspaceView.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"

namespace Horo::Editor {
    /** @copydoc EditorWorkspaceView::DocumentTabHeight */
    float EditorWorkspaceView::DocumentTabHeight(const WorkspaceDockArea area) const {
        if (area != WorkspaceDockArea::Document)
            return 0.0F;
        return Ui::DocumentTabHeight();
    }

    /** @copydoc EditorWorkspaceView::DrawSequenceDocument */
    bool EditorWorkspaceView::DrawSequenceDocument(const SequenceWorkspaceDocument *document,
                                                   EditorWorkspaceViewCommandData &outCommand) const {
        if (!document)
            return false;
        auto timeline = document->timeline;
        timeline.dirty = document->history.Dirty();
        const SequenceDocumentFrame frame{document->source->identity.instance, document->source->asset, timeline};
        if (const auto intent = DrawSequenceDocumentView(frame, m_context.localization, m_context.theme.fonts)) {
            outCommand.command = EditorWorkspaceViewCommand::UpdateSequenceTimeline;
            outCommand.documentInstance = intent->document;
            outCommand.sequenceTimeline = intent->timeline;
        }
        return true;
    }

    /** @copydoc EditorWorkspaceView::DrawNavigationDocument */
    bool EditorWorkspaceView::DrawNavigationDocument(const ActiveNavigationDocument &document) const {
        if (!document.editor)
            return false;
        DrawNavigationDefinitionEditor(*document.editor, m_context, document.asset);
        return true;
    }
}  // namespace Horo::Editor
