#include "SourceDocumentView.h"
#include "Horo/Editor/WorkspaceDocumentTab.h"
#include "editor/screens/workspace/EditorWorkspaceView.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/source_editor/SourceEditorSession.h"

#include <memory>
#include <utility>
#include <variant>

namespace Horo::Editor {
    namespace {
        /** @brief Keeps command arbitration in the workspace while preserving exact source action payloads. */
        struct SourceRequestWriter final {
            EditorWorkspaceViewCommandData &output;

            void operator()(std::monostate) const {}

            void operator()(SourceSaveRequest request) const {
                output.command = EditorWorkspaceViewCommand::SaveSourceDocument;
                output.sourceSave = std::move(request);
            }

            void operator()(SourceEditingCommand request) const {
                output.command = EditorWorkspaceViewCommand::SourceDocumentInteraction;
                output.sourceInteraction = std::move(request);
            }

            void operator()(SourceLanguageAction action) const {
                output.sourceLanguage = std::make_shared<const SourceLanguageAction>(std::move(action));
                output.command = EditorWorkspaceViewCommand::SourceLanguage;
            }
        };
    }  // namespace

    /** @copydoc EditorWorkspaceView::ResetSourceSession */
    void EditorWorkspaceView::ResetSourceSession() noexcept {
        m_uiCanvasView.Reset();
        m_sourceSession->Reset();
    }

    /** @copydoc EditorWorkspaceView::StageSourceReview */
    bool EditorWorkspaceView::StageSourceReview(std::shared_ptr<const SourceReviewOverlay> overlay) {
        return m_sourceSession->StageReview(std::move(overlay));
    }

    /** @copydoc EditorWorkspaceView::ReadSourceSelection */
    std::optional<SourceContextRange> EditorWorkspaceView::ReadSourceSelection(const SourceDocumentSnapshot &snapshot) const {
        return m_sourceSession->ReadSelection(snapshot);
    }

    /** @copydoc EditorWorkspaceView::DrawFocusedSourceDocument */
    bool EditorWorkspaceView::DrawFocusedSourceDocument(const EditorWorkspaceViewModel &viewModel,
                                                        EditorWorkspaceViewCommandData &outCommand) const {
        auto output = Horo::Editor::DrawFocusedSourceDocument(*m_sourceSession, viewModel.DocumentTabs(), viewModel.ActiveDocument(),
                                                              viewModel.Source(), m_context,
                                                              outCommand.command != EditorWorkspaceViewCommand::None);
        if (!output)
            return false;
        if (output->textInputOwned)
            outCommand.sourceTextInputOwned = *output->textInputOwned;
        std::visit(SourceRequestWriter{outCommand}, std::move(output->action));
        return true;
    }
}  // namespace Horo::Editor
