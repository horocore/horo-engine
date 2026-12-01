#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "SourceDocumentView.h"
#include "editor/screens/workspace/EditorWorkspaceView.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/source_editor/HoroScriptAuthoringConfig.h"

#include <algorithm>
#include <cstddef>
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
    bool EditorWorkspaceView::DrawSourceDocument(const EditorWorkspaceViewModel &viewModel,
                                                 EditorWorkspaceViewCommandData &outCommand) const {
        const auto active = viewModel.workspacePanelHost.ActiveDocument();
        const auto tabs = viewModel.workspacePanelHost.DocumentTabs();
        m_sourceSession.Retain(tabs);
        const auto tab = std::ranges::find_if(tabs, [active](const WorkspaceDocumentTab &candidate) {
            return candidate.identity.instance == active;
        });
        if (tab == tabs.end() || tab->identity.key.kind != DocumentKind::Source) {
            m_sourceSession.ClearFocus();
            return false;
        }
        const auto index = static_cast<std::size_t>(std::count_if(tabs.begin(), tab, [](const WorkspaceDocumentTab &candidate) {
            return candidate.identity.key.kind == DocumentKind::Source;
        }));
        if (index >= viewModel.sourceDocuments.size() || viewModel.sourceDocuments[index].Revision() == 0) {
            Ui::ErrorText(m_context.localization.Get("editor", "workspace.source_open.unavailable").c_str(), m_context.theme.fonts);
            return true;
        }
        const auto &source = viewModel.sourceDocuments[index];
        const auto identity = source.Identity();
        const auto &path = identity.key.source;
        const auto family = ClassifySourceLanguage(path.Value());
        const auto diagnostics = viewModel.sourceLanguageDiagnostics.find(tab->identity.instance);
        const SourceDocumentViewFrame frame{
            .source = source,
            .editingResult = viewModel.sourceEditingResult,
            .focus = viewModel.sourceLanguageFocus,
            .diagnostics = diagnostics == viewModel.sourceLanguageDiagnostics.end() ? nullptr : diagnostics->second,
            .language = {.completions = viewModel.sourceCompletions,
                         .references = viewModel.sourceReferences,
                         .symbols = viewModel.sourceSymbols,
                         .codeActions = viewModel.sourceCodeActions,
                         .codeActionPreview = viewModel.sourceCodeActionPreview ? &*viewModel.sourceCodeActionPreview : nullptr,
                         .hover = viewModel.sourceLanguageHover ? &*viewModel.sourceLanguageHover : nullptr,
                         .status = viewModel.sourceLanguageStatus ? &*viewModel.sourceLanguageStatus : nullptr,
                         .family = family,
                         .scriptModuleBound = family == SourceLanguage::HoroScript &&
                                              Language::FindScriptModuleSourceBinding(viewModel.sourceScriptBindings, path),
                         .configured = viewModel.sourceLanguageConfigured,
                         .unavailable = viewModel.sourceLanguageUnavailable},
            .instance = tab->identity.instance,
            .history = index < viewModel.sourceHistory.size() ? viewModel.sourceHistory[index] : SourceHistoryState{},
            .dirty = tab->dirty,
            .appliedReview = source.IsCurrent() && source.SharesStateWith(viewModel.appliedReviewSource),
        };
        auto output = DrawSourceDocumentView(m_sourceSession, frame, m_context, outCommand.command != EditorWorkspaceViewCommand::None);
        if (output.textInputOwned)
            outCommand.sourceTextInputOwned = *output.textInputOwned;
        std::visit(SourceRequestWriter{outCommand}, std::move(output.action));
        return true;
    }
}  // namespace Horo::Editor
