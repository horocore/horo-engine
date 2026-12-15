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

        /** @brief Apply one active document intent, keeping failures attached to the original draft. */
        const char *ApplyTimeline(SequenceWorkspaceDocument &session, SequenceTimelineState request, const std::filesystem::path &root,
                                  DurableFileSystem *files) {
            if (!request.recording || request.compact)
                session.history.EndRecording();
            if (request.edit == SequenceEdit::Reload) {
                auto loaded = session.history.Reload(session.source, session.path);
                if (loaded.HasError()) {
                    return "workspace.sequence.invalid";
                }
                session.source = std::move(loaded).Value();
                session.timeline = {};
                return nullptr;
            }
            if (request.edit == SequenceEdit::Undo || request.edit == SequenceEdit::Redo)
                session.source = session.history.Step(session.source, request.edit == SequenceEdit::Redo);
            else if (request.edit == SequenceEdit::Save) {
                if (!files || !session.Save(root, *files))
                    return "workspace.sequence.conflict";
            } else if (request.edit != SequenceEdit::None) {
                auto edited = session.history.Apply(session.source, std::span(&request, 1));
                if (edited.HasError()) {
                    session.timeline.draggingKey = false;
                    return "workspace.sequence.invalid";
                }
                session.source = std::move(edited).Value();
            }
            request.conflict = session.timeline.conflict;
            if (request.edit == SequenceEdit::AddProperty)
                request.selectedTrack = session.source->asset.Data().tracks.back().id.stableValue;
            session.timeline = request;
            if (request.edit == SequenceEdit::SetKey || request.edit == SequenceEdit::MoveKey || request.edit == SequenceEdit::RecordKey)
                session.timeline.selectedFrame = request.playhead;
            session.timeline.edit = SequenceEdit::None;
            session.timeline.Clamp(session.source->asset.Data().durationFrames);
            return nullptr;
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
                sameAsset->timeline.conflict = true;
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
            if (const auto *error = ApplyTimeline(*found, *cmd.sequenceTimeline, ValidatedDocumentProjectRoot(), m_durableFiles))
                m_viewModel->contentBrowserOperationError = error;
        }
        return true;
    }
}  // namespace Horo::Editor
