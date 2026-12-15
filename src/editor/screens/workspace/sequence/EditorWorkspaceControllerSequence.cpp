#include "Horo/Editor/SequenceDocument.h"
#include "Horo/Editor/SourceFileOpenService.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "SequenceWorkspaceDocument.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"

#include <algorithm>
#include <memory>

namespace Horo::Editor {
    namespace {
        /** @brief Identifies only commands owned by the sequence document presentation boundary. */
        bool IsSequenceCommand(const EditorWorkspaceViewCommand command) noexcept {
            using enum EditorWorkspaceViewCommand;
            return command == FocusSequenceDocument || command == CloseSequenceDocument || command == UpdateSequenceTimeline;
        }
    }  // namespace

    /** @copydoc EditorWorkspaceController::OpenEmbeddedSequenceSource */
    void EditorWorkspaceController::OpenEmbeddedSequenceSource(const SourceOpenResult &result) {
        const DocumentOpenResult &opened = *result.document;
        auto &sessions = m_viewModel->sequenceDocuments;
        auto loaded = SequenceDocument::Open(opened.identity, result.location.absolutePath);
        if (loaded.HasError()) {
            if (opened.disposition == DocumentOpenDisposition::Opened)
                static_cast<void>(m_documentRegistry.Close(opened.identity.instance));
            m_viewModel->contentBrowserOperationError = "workspace.sequence.invalid";
            return;
        }
        if (const auto sameAsset = std::ranges::find_if(sessions,
                                                        [&](const SequenceWorkspaceDocument &session) {
            return session.source->identity.instance == opened.identity.instance ||
                   session.source->asset.Data().asset == loaded.Value().asset.Data().asset;
        });
            sameAsset != sessions.end()) {
            if (sameAsset->source->identity.instance != opened.identity.instance)
                static_cast<void>(m_documentRegistry.Close(opened.identity.instance));
            if (sameAsset->source->revision != loaded.Value().revision) {
                m_viewModel->contentBrowserOperationError = "workspace.sequence.conflict";
                return;
            }
            static_cast<void>(m_workspacePanelHost->FocusDocument(sameAsset->source->identity.instance));
            return;
        }
        // Source leases are load-time state; bound aggregate residency independently of per-file parser limits.
        if (constexpr std::size_t maximumOpenSequences = 32; sessions.size() >= maximumOpenSequences) {
            static_cast<void>(m_documentRegistry.Close(opened.identity.instance));
            m_viewModel->contentBrowserOperationError = "workspace.sequence.limit";
            return;
        }
        if (const auto tab = m_workspacePanelHost->OpenDocument(opened.identity.key); tab.HasError()) {
            static_cast<void>(m_documentRegistry.Close(opened.identity.instance));
            m_viewModel->contentBrowserOperationError = "workspace.source_open.unavailable";
            return;
        }
        sessions.push_back({std::make_shared<const SequenceDocument>(std::move(loaded).Value()), {}, result.location.absolutePath});
    }

    /** @copydoc EditorWorkspaceController::OpenEmbeddedAuthoredDocument */
    bool EditorWorkspaceController::OpenEmbeddedAuthoredDocument(const SourceOpenResult &result) {
        using enum SourceFileKind;
        if (!result.document || result.route != SourceOpenRoute::EmbeddedWorkspace)
            return false;
        switch (result.classification.kind) {
            case Prefab:
                OpenEmbeddedPrefabSource(result);
                return true;
            case PCGGraph:
                OpenEmbeddedPCGSource(result);
                return true;
            case Sequence:
                OpenEmbeddedSequenceSource(result);
                return true;
            case BlackboardSchema:
                OpenEmbeddedBlackboardSource(result);
                return true;
            case DecisionGraph:
                OpenEmbeddedDecisionGraphSource(result);
                return true;
            case EnvironmentQuery:
                OpenEmbeddedEnvironmentQuerySource(result);
                return true;
            case UiCanvas:
                OpenEmbeddedUiCanvasSource(result);
                return true;
            default:
                return false;
        }
    }

    /** @copydoc EditorWorkspaceController::ProcessSequenceDocumentCommand */
    bool EditorWorkspaceController::ProcessSequenceDocumentCommand(const EditorWorkspaceViewCommandData &cmd) {
        using enum EditorWorkspaceViewCommand;
        if (!IsSequenceCommand(cmd.command))
            return false;
        if (!cmd.documentInstance)
            return true;
        auto &sessions = m_viewModel->sequenceDocuments;
        const auto found = std::ranges::find_if(sessions, [&](const SequenceWorkspaceDocument &session) {
            return session.source->identity.instance == *cmd.documentInstance;
        });
        if (found == sessions.end())
            return true;
        if (cmd.command == FocusSequenceDocument) {
            static_cast<void>(m_workspacePanelHost->FocusDocument(*cmd.documentInstance));
        } else if (cmd.command == CloseSequenceDocument) {
            if (found->history.Dirty() && (!m_durableFiles || !found->Save(ValidatedDocumentProjectRoot(), *m_durableFiles))) {
                m_viewModel->contentBrowserOperationError = "workspace.sequence.conflict";
                return true;
            }
            if (!m_workspacePanelHost->CloseDocument(*cmd.documentInstance).HasError())
                sessions.erase(found);
        } else if (cmd.sequenceTimeline && m_viewModel->ActiveDocument() == cmd.documentInstance) {
            const auto &request = *cmd.sequenceTimeline;
            if (request.edit == SequenceEdit::Undo || request.edit == SequenceEdit::Redo)
                found->source = found->history.Step(found->source, request.edit == SequenceEdit::Redo);
            else if (request.edit == SequenceEdit::Save) {
                if (!m_durableFiles || !found->Save(ValidatedDocumentProjectRoot(), *m_durableFiles))
                    m_viewModel->contentBrowserOperationError = "workspace.sequence.conflict";
            } else if (request.edit != SequenceEdit::None) {
                auto edited = found->history.Apply(found->source, std::span(&request, 1));
                if (edited.HasError()) {
                    found->timeline.draggingKey = false;
                    m_viewModel->contentBrowserOperationError = "workspace.sequence.invalid";
                    return true;
                }
                found->source = std::move(edited).Value();
            }
            found->timeline = request;
            if (request.edit == SequenceEdit::SetKey || request.edit == SequenceEdit::MoveKey)
                found->timeline.selectedFrame = request.playhead;
            found->timeline.edit = SequenceEdit::None;
            found->timeline.Clamp(found->source->asset.Data().durationFrames);
        }
        return true;
    }
}  // namespace Horo::Editor
