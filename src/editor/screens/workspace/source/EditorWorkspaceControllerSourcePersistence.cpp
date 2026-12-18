#include "../docking/WorkspacePathText.h"
#include "EditorSourceReviewCommands.h"
#include "EditorWorkspaceSourceState.h"
#include "Horo/Assets/AssetSourcePublication.h"
#include "Horo/Editor/BlackboardReferenceEdit.h"
#include "Horo/Editor/BlackboardSchemaDocument.h"
#include "Horo/Editor/DocumentRecoveryService.h"
#include "Horo/Editor/SequenceDocument.h"
#include "Horo/Editor/SourceEditingCommands.h"
#include "Horo/Editor/SourceFileOpenService.h"
#include "Horo/Editor/UiCanvasDocument.h"
#include "Horo/Editor/WorkspaceDocumentTab.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Foundation/Platform.h"
#include "SourceTabProjection.h"
#include "SourceWorkspacePresentation.h"
#include "editor/modals/settings/NavigationSettingsDraft.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/ai/blackboard/EditorWorkspaceBlackboardState.h"
#include "editor/screens/workspace/sequence/SequenceWorkspaceDocument.h"
#include "editor/screens/workspace/ui_canvas/UiCanvasWorkspaceDocument.h"

#include <algorithm>
#include <cmath>

namespace Horo::Editor {
    /** @copydoc EditorWorkspaceController::SourceSaveOutcome */
    const std::optional<Result<SourceSaveResult>> &EditorWorkspaceController::SourceSaveOutcome() const noexcept {
        return m_sourceState->saveOutcome;
    }

    /** @copydoc EditorWorkspaceController::SourceSaveAllOutcome */
    const std::optional<Result<std::vector<SourceSaveAllItem>>> &EditorWorkspaceController::SourceSaveAllOutcome() const noexcept {
        return m_sourceState->saveAllOutcome;
    }

    /** @copydoc EditorWorkspaceController::SourceCloseOutcome */
    const std::optional<Result<bool>> &EditorWorkspaceController::SourceCloseOutcome() const noexcept {
        return m_sourceState->closeOutcome;
    }

    /** @copydoc EditorWorkspaceController::UpdateSourceAutosave */
    void EditorWorkspaceController::UpdateSourceAutosave(const float elapsedSeconds, const int delaySeconds) {
        auto &transactions = m_sourceState->transactions;
        transactions.UpdateAuditHistory(m_sourceRecoveryJobs, ProjectRoot(), m_mutations, m_durableFiles);
        if (transactions.Poll(SourceDocuments(), m_durableFiles, m_sourceOpenService.get(), m_workspacePanelHost.get(), m_mutations)) {
            transactions.RecordAppliedAudit(m_sourceRecoveryJobs, ProjectRoot(), m_mutations, m_durableFiles);
            RefreshSourceDocumentProjection();
        }
        NativeDurableFileSystem files;
        // Advance every draft, but publish at most one sequence per frame.
        SequenceWorkspaceDocument *due = nullptr;
        for (auto &session : m_viewModel->sequenceDocuments) {
            if (!session.history.Dirty() || session.timeline.conflict || delaySeconds <= 0) {
                session.autosaveElapsed = 0;
                continue;
            }
            if (std::isfinite(elapsedSeconds) && elapsedSeconds > 0)
                session.autosaveElapsed += elapsedSeconds;
            if (session.autosaveElapsed >= delaySeconds && (!due || session.autosaveElapsed > due->autosaveElapsed))
                due = &session;
        }
        if (due) {
            due->autosaveElapsed = 0;
            auto saved = due->Save(ValidatedDocumentProjectRoot(), m_durableFiles ? *m_durableFiles : files);
            if (saved.HasError())
                m_viewModel->contentBrowserOperationError = SequenceSaveMessage(saved.ErrorValue());
            else
                static_cast<void>(m_workspacePanelHost->SetDocumentDirty(due->source->identity.instance, false));
        }
        if (auto outcome = SourceDocuments().UpdateAutosave(elapsedSeconds, delaySeconds, files)) {
            m_sourceState->saveOutcome = std::move(*outcome);
            if (m_sourceState->saveOutcome->HasError())
                LOG_ERROR("editor.source.autosave", "%s", m_sourceState->saveOutcome->ErrorValue().message.c_str());
            RefreshSourceDocumentProjection();
        }
    }

    /** @copydoc EditorWorkspaceController::HasDirtySourceDocuments */
    bool EditorWorkspaceController::HasDirtySourceDocuments() {
        RefreshSourceDocumentProjection();
        RefreshTerrainDocuments();
        for (const auto &[instance, revision] : TerrainDocumentRevisions()) {
            static_cast<void>(revision);
            for (const auto &tab : m_viewModel->DocumentTabs())
                if (tab.identity.instance == instance && tab.dirty)
                    return true;
        }
        return std::ranges::any_of(m_viewModel->DocumentTabs(), [](const WorkspaceDocumentTab &tab) {
            const auto kind = tab.identity.key.kind;
            return tab.dirty && (kind == DocumentKind::Source || kind == DocumentKind::Sequence || kind == DocumentKind::UiCanvas ||
                                 kind == DocumentKind::BlackboardSchema || kind == DocumentKind::DecisionGraph ||
                                 kind == DocumentKind::EnvironmentQuery);
        });
    }

    /** @copydoc EditorWorkspaceController::SaveSourceDocuments */
    Result<void> EditorWorkspaceController::SaveSourceDocuments() {
        if (auto drained = DrainPrefabRecovery(); drained.HasError())
            return drained;
        if (auto drained = DrainUiCanvasRecovery(); drained.HasError())
            return drained;
        NativeDurableFileSystem files;
        m_sourceState->saveAllOutcome = SourceDocuments().SaveAll(files);
        RefreshSourceDocumentProjection();
        if (m_sourceState->saveAllOutcome->HasError())
            return Result<void>::Failure(m_sourceState->saveAllOutcome->ErrorValue());
        for (const auto &item : m_sourceState->saveAllOutcome->Value()) {
            if (item.result.HasError())
                return Result<void>::Failure(item.result.ErrorValue());
            if (item.result.Value().disposition != SourceSaveDisposition::Durable)
                return Result<void>::Failure(*item.result.Value().diagnostic);
        }
        for (auto &session : m_viewModel->sequenceDocuments) {
            if (auto saved = session.Save(ValidatedDocumentProjectRoot(), m_durableFiles ? *m_durableFiles : files); saved.HasError())
                return saved;
            static_cast<void>(m_workspacePanelHost->SetDocumentDirty(session.source->identity.instance, false));
        }
        for (auto &canvas : m_uiCanvasDocuments) {
            if (!canvas.IsDirty())
                continue;
            if (auto saved = SaveUiCanvasSource(canvas); saved.HasError())
                return saved;
        }
        RefreshUiCanvasProjection();
        for (const auto &document : m_blackboardAuthoring->documents) {
            const auto snapshot = document->Snapshot();
            if (snapshot.HasError())
                return Result<void>::Failure(snapshot.ErrorValue());
            if (!snapshot.Value().dirty)
                continue;
            const auto saved = SaveBlackboardDocument(*document, snapshot.Value().revision);
            RefreshBlackboardDocument(*document, saved);
            if (saved.HasError())
                return saved;
        }
        if (auto saved = SaveDecisionGraphDocuments(); saved.HasError())
            return saved;
        if (auto saved = SaveEnvironmentQueryDocuments(); saved.HasError())
            return saved;
        return SaveTerrainDocuments();
    }

    /** @copydoc EditorWorkspaceController::RefreshSourceDocumentProjection */
    void EditorWorkspaceController::RefreshSourceDocumentProjection() {
        auto &host = *m_workspacePanelHost;
        host.RefreshDocuments();
        for (const auto &session : m_viewModel->sequenceDocuments)
            static_cast<void>(host.SetDocumentDirty(session.source->identity.instance, session.history.Dirty()));
        RefreshUiCanvasProjection();
        auto &presentation = m_viewModel->Source();
        auto active = RefreshSourceTabProjection(host, SourceDocuments(), presentation.documents, presentation.history);
        presentation.appliedReview = m_sourceState->transactions.IsAppliedSource(active) ? std::move(active) : SourceDocumentSnapshot{};
    }

    /** @copydoc EditorWorkspaceController::ResolveUiCanvasClose */
    Result<bool> EditorWorkspaceController::ResolveUiCanvasClose(const UiCanvasDocumentStateId state, const SourceCloseDecision decision) {
        if (decision == SourceCloseDecision::Cancel)
            return Result<bool>::Success(true);
        if (decision != SourceCloseDecision::Save && decision != SourceCloseDecision::Discard)
            return Result<bool>::Failure(MakeError(UiCanvasDocumentErrors::InvalidDocument));
        const auto canvas = std::ranges::find_if(m_uiCanvasDocuments, [state](const auto &entry) {
            return entry.Identity().instance == state.instance;
        });
        if (canvas == m_uiCanvasDocuments.end() || canvas->CurrentState() != state)
            return Result<bool>::Failure(MakeError(UiCanvasDocumentErrors::Conflict));
        if (auto drained = DrainUiCanvasRecovery(); drained.HasError())
            return Result<bool>::Failure(drained.ErrorValue());
        if (decision == SourceCloseDecision::Save && canvas->IsDirty()) {
            if (auto saved = SaveUiCanvasSource(*canvas); saved.HasError())
                return Result<bool>::Failure(saved.ErrorValue());
        }
        if ((decision == SourceCloseDecision::Discard || (!canvas->IsDirty() && canvas->HasRecoveryCheckpoint())) && m_mutations &&
            m_durableFiles) {
            DocumentRecoveryService recovery(ProjectRoot(), *m_mutations, *m_durableFiles);
            if (auto discarded = canvas->DiscardRecovery(m_workspaceSession, recovery); discarded.HasError())
                return Result<bool>::Failure(discarded.ErrorValue());
        }
        auto &host = *m_workspacePanelHost;
        if (const auto tab = host.CloseDocument(state.instance, WorkspaceDocumentClosePolicy::DiscardChanges); tab.HasError())
            return Result<bool>::Failure(tab.ErrorValue());
        static_cast<void>(canvas->Close(UiCanvasClosePolicy::DiscardChanges));
        m_uiCanvasDocuments.erase(canvas);
        RefreshUiCanvasProjection();
        return Result<bool>::Success(true);
    }

    /** @copydoc EditorWorkspaceController::CloseUiCanvasSource */
    void EditorWorkspaceController::CloseUiCanvasSource(const DocumentInstanceId instance) {
        const auto canvas = std::ranges::find_if(m_uiCanvasDocuments, [instance](const auto &entry) {
            return entry.Identity().instance == instance;
        });
        if (canvas == m_uiCanvasDocuments.end())
            return;
        // Presentation offers explicit consent for dirty documents. A bare toolbar/tab command never discards data.
        const auto outcome = canvas->IsDirty() ? Result<bool>::Failure(MakeError(UiCanvasDocumentErrors::DirtyDocument))
                                               : ResolveUiCanvasClose(canvas->CurrentState(), SourceCloseDecision::Save);
        if (outcome.HasError()) {
            const auto projection = std::ranges::find_if(m_viewModel->uiCanvasDocuments, [instance](const auto &entry) {
                return entry.identity.instance == instance;
            });
            if (projection != m_viewModel->uiCanvasDocuments.end())
                projection->diagnostic = outcome.ErrorValue();
        }
    }

    /** @copydoc EditorWorkspaceController::UiCanvasStates */
    std::vector<UiCanvasDocumentStateId> EditorWorkspaceController::UiCanvasStates() const {
        std::vector<UiCanvasDocumentStateId> states;
        states.reserve(m_uiCanvasDocuments.size());
        for (const auto &canvas : m_uiCanvasDocuments)
            states.push_back(canvas.CurrentState());
        return states;
    }

    /** @copydoc EditorWorkspaceController::ShutdownUiCanvasDocuments */
    Result<void> EditorWorkspaceController::ShutdownUiCanvasDocuments(const bool discard) {
        if (auto drained = DrainUiCanvasRecovery(); drained.HasError())
            return drained;
        m_uiCanvasRecoveryQueue.clear();
        if (!discard) {
            for (auto &canvas : m_uiCanvasDocuments) {
                if (!canvas.IsDirty() && !canvas.HasRecoveryCheckpoint())
                    continue;
                if (!m_mutations || !m_durableFiles)
                    return Result<void>::Failure(MakeError(Assets::AssetSourceErrors::Authority));
                DocumentRecoveryService recovery(ProjectRoot(), *m_mutations, *m_durableFiles);
                if (auto written = canvas.Autosave(m_workspaceSession, recovery); written.HasError())
                    return written;
            }
        }
        while (!m_uiCanvasDocuments.empty()) {
            const auto state = m_uiCanvasDocuments.back().CurrentState();
            if (discard) {
                if (auto closed = ResolveUiCanvasClose(state, SourceCloseDecision::Discard); closed.HasError())
                    return Result<void>::Failure(closed.ErrorValue());
                continue;
            }
            auto &host = *m_workspacePanelHost;
            if (auto closed = host.CloseDocument(state.instance, WorkspaceDocumentClosePolicy::DiscardChanges); closed.HasError())
                return closed;
            static_cast<void>(m_uiCanvasDocuments.back().Close(UiCanvasClosePolicy::DiscardChanges));
            m_uiCanvasDocuments.pop_back();
        }
        RefreshUiCanvasProjection();
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::ProcessWorkspaceDocumentCommand */
    bool EditorWorkspaceController::ProcessWorkspaceDocumentCommand(const EditorWorkspaceViewCommandData &command) {
        using enum EditorWorkspaceViewCommand;
        if (command.command != FocusWorkspaceDocument && command.command != CloseWorkspaceDocument &&
            command.command != MoveWorkspaceDocument)
            return false;
        if (!command.documentInstance)
            return true;
        auto &host = *m_workspacePanelHost;
        const auto instance = *command.documentInstance;
        if (command.command == FocusWorkspaceDocument) {
            static_cast<void>(host.FocusDocument(instance));
        } else if (command.command == MoveWorkspaceDocument) {
            static_cast<void>(host.MoveDocument(instance, command.documentMoveBefore));
        } else if (const auto source = SourceDocuments().Snapshot(instance); source.HasValue()) {
            if (source.Value().Dirty()) {
                m_sourceState->closeOutcome = Result<bool>::Failure(MakeError(WorkspaceDocumentErrors::DirtyDocument));
            } else {
                NativeDurableFileSystem files;
                m_sourceState->closeOutcome =
                    m_sourceOpenService->ResolveClose({instance, source.Value().Revision(), {}}, SourceCloseDecision::Save, files);
            }
        } else if (const auto sequence = std::ranges::find_if(m_viewModel->sequenceDocuments,
                                                              [instance](const auto &entry) {
            return entry.source->identity.instance == instance;
        });
                   sequence != m_viewModel->sequenceDocuments.end()) {
            EditorWorkspaceViewCommandData close;
            close.command = CloseSequenceDocument;
            close.documentInstance = instance;
            static_cast<void>(ProcessSequenceDocumentCommand(close));
        } else if (CloseEnvironmentQuerySource(instance) || CloseDecisionGraphSource(instance)) {
            return true;
        } else if (auto *blackboard = FindBlackboardDocument(instance)) {
            const auto snapshot = blackboard->Snapshot();
            if (snapshot.HasValue()) {
                if (snapshot.Value().dirty)
                    RefreshBlackboardDocument(*blackboard, Result<void>::Failure(MakeError(BlackboardDocumentErrors::Dirty)));
                else
                    static_cast<void>(ResolveBlackboardClose({instance, snapshot.Value().revision}, SourceCloseDecision::Save));
            }
        } else if (HasPCGDocument(instance)) {
            static_cast<void>(ClosePCGDocument(instance, false));
        } else if (const auto canvas = std::ranges::find_if(m_uiCanvasDocuments,
                                                            [instance](const auto &entry) {
            return entry.Identity().instance == instance;
        });
                   canvas != m_uiCanvasDocuments.end()) {
            CloseUiCanvasSource(instance);
        } else {
            // Navigation's owner processes its request at the existing settings safe point.
            for (const auto &tab : m_viewModel->navigationDocuments)
                if (tab.identity.instance == instance)
                    tab.editor->requestClose = true;
        }
        return true;
    }

    /** @copydoc EditorWorkspaceController::ProcessSourceDocumentCommand */
    bool EditorWorkspaceController::ProcessSourceDocumentCommand(const EditorWorkspaceViewCommandData &command) {
        using Feedback = Proposals::SourceTransactionFeedback;
        auto &transactions = m_sourceState->transactions;
        const bool undo = command.command == EditorWorkspaceViewCommand::UndoSourceReview;
        const bool validationMayRetire = undo && m_sourceState->validation && transactions.Status().feedback != Feedback::Preparing;
        if (ProcessSourceReviewCommand(transactions, command, SourceDocuments(), m_sourceRecoveryJobs, ProjectRoot(), m_durableFiles,
                                       m_sourceOpenService.get(), m_mutations)) {
            if (undo) {
                if (validationMayRetire) {
                    const auto feedback = transactions.Status().feedback;
                    // A structural restore may need the same I/O lane as the retired validation.
                    if (feedback == Feedback::Preparing || feedback == Feedback::Undone)
                        RevokeSourceReviewValidation();
                }
                RefreshSourceDocumentProjection();
            }
            return true;
        }
        NativeDurableFileSystem files;
        switch (command.command) {
            case EditorWorkspaceViewCommand::BuildSourceReview:
            case EditorWorkspaceViewCommand::TestSourceReview:
                RunSourceReviewValidation(command);
                return true;
            case EditorWorkspaceViewCommand::SourceLanguage:
                if (command.sourceLanguage)
                    ProcessSourceLanguageAction(*command.sourceLanguage);
                return true;
            case EditorWorkspaceViewCommand::SourceDocumentInteraction:
                m_viewModel->Source().editingResult =
                    command.sourceInteraction ? SubmitSourceEditingCommand(SourceDocuments(), *command.sourceInteraction)
                                              : Result<SourceEditingPublication>::Failure(MakeError(SourceDocumentErrors::Invalid));
                return true;
            case EditorWorkspaceViewCommand::SaveSourceDocument:
                if (command.sourceSave)
                    m_sourceState->saveOutcome = SourceDocuments().Save(*command.sourceSave, files);
                else
                    m_sourceState->saveOutcome = Result<SourceSaveResult>::Failure(MakeError(SourceDocumentErrors::Invalid));
                return true;
            case EditorWorkspaceViewCommand::SaveSourceDocumentAs:
                if (command.sourceSave && command.stringPayload)
                    m_sourceState->saveOutcome =
                        m_sourceOpenService->SaveAs(*command.sourceSave, WorkspaceNativePath(*command.stringPayload), files);
                else
                    m_sourceState->saveOutcome = Result<SourceSaveResult>::Failure(MakeError(SourceDocumentErrors::Invalid));
                return true;
            case EditorWorkspaceViewCommand::SaveAllSourceDocuments:
                m_sourceState->saveAllOutcome = SourceDocuments().SaveAll(files);
                return true;
            case EditorWorkspaceViewCommand::CloseSourceDocument:
                if (command.sourceSave)
                    m_sourceState->closeOutcome =
                        m_sourceOpenService->ResolveClose(*command.sourceSave, command.sourceCloseDecision, files);
                else
                    m_sourceState->closeOutcome = Result<bool>::Failure(MakeError(SourceDocumentErrors::Invalid));
                return true;
            default:
                return false;
        }
    }
}  // namespace Horo::Editor
