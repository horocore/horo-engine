#include "SourceDocumentView.h"
#include "Horo/Editor/WorkspaceDocumentTab.h"
#include "editor/screens/workspace/EditorWorkspaceView.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/source_editor/SourceEditorSession.h"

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

            void operator()(SourceLanguageIntent request) const {
                output.command = EditorWorkspaceViewCommand::RequestSourceLanguage;
                output.sourceLanguageIntent = std::move(request);
            }

            void operator()(SourceCompletionIntent request) const {
                output.command = EditorWorkspaceViewCommand::ApplySourceCompletion;
                output.sourceCompletionIntent = std::move(request);
            }

            void operator()(SourceReferenceIntent request) const {
                output.command = EditorWorkspaceViewCommand::OpenSourceReference;
                output.sourceReferenceIntent = std::move(request);
            }

            void operator()(SourceSymbolIntent request) const {
                output.command = EditorWorkspaceViewCommand::SelectSourceSymbol;
                output.sourceSymbolIntent = std::move(request);
            }

            void operator()(SourceCodeActionIntent request) const {
                output.command = EditorWorkspaceViewCommand::ReviewSourceCodeAction;
                output.sourceCodeActionIntent = std::move(request);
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
