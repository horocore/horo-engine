#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "SourceDocumentView.h"
#include "editor/screens/workspace/EditorWorkspaceView.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"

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
        m_sourceSession.Reset();
    }

    /** @copydoc EditorWorkspaceView::DrawSourceDocument */
    bool EditorWorkspaceView::DrawSourceDocument(const bool active, const SourceDocumentViewFrame *frame,
                                                 EditorWorkspaceViewCommandData &outCommand) const {
        if (!active) {
            m_sourceSession.ClearFocus();
            return false;
        }
        if (!frame) {
            Ui::ErrorText(m_context.localization.Get("editor", "workspace.source_open.unavailable").c_str(), m_context.theme.fonts);
            return true;
        }
        auto output = DrawSourceDocumentView(m_sourceSession, *frame, m_context, outCommand.command != EditorWorkspaceViewCommand::None);
        if (output.textInputOwned)
            outCommand.sourceTextInputOwned = *output.textInputOwned;
        std::visit(SourceRequestWriter{outCommand}, std::move(output.action));
        return true;
    }
}  // namespace Horo::Editor
