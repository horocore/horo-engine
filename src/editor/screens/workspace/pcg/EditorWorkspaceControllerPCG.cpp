#include "Horo/Assets/AssetRegistrySnapshot.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "Horo/Editor/SourceFileOpenService.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "Horo/Editor/WorkspaceDocumentTab.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/screen/EditorWorkspaceHostServices.h"
#include "PCGWorkspace.h"
#include "PCGWorkspaceState.h"

#include <algorithm>
#include <cmath>

namespace Horo::Editor {
    /** @copydoc PCGWorkspaceState::PCGWorkspaceState */
    PCGWorkspaceState::PCGWorkspaceState(const std::filesystem::path &root, Assets::AssetId owner,
                                         const EditorWorkspaceProceduralServices &procedural, JobSystem *scheduler,
                                         const ProjectMutationCoordinator *mutations, DurableFileSystem *files)
        : documents(root, owner, PCGWorkspaceCatalog(procedural.catalog.get()).document, mutations, files, procedural.migrator),
          jobs(scheduler), previewInputs(procedural.previewInputs ? std::optional{*procedural.previewInputs} : std::nullopt) {}

    /** @copydoc EditorWorkspaceController::PCGDocuments */
    const PCGGraphDocumentService &EditorWorkspaceController::PCGDocuments() const noexcept {
        return m_pcg->documents;
    }

    /** @copydoc EditorWorkspaceController::HasPCGDocument */
    bool EditorWorkspaceController::HasPCGDocument(DocumentInstanceId instance) const {
        return m_pcg->documents.Snapshot(instance).HasValue();
    }

    /** @copydoc EditorWorkspaceController::CancelPCGCanvasGestures */
    void EditorWorkspaceController::CancelPCGCanvasGestures() {
        for (auto &document : m_viewModel->pcgDocuments)
            CancelPCGCanvasGesture(document.canvas);
    }

    /** @copydoc EditorWorkspaceController::OpenEmbeddedPCGSource */
    void EditorWorkspaceController::OpenEmbeddedPCGSource(const SourceOpenResult &result) {
        const auto &opened = *result.document;
        const auto *asset = m_assetRegistry.FindByPath(result.location.document.Value());
        if (!asset) {
            if (opened.disposition == DocumentOpenDisposition::Opened)
                static_cast<void>(m_documentRegistry.Close(opened.identity.instance));
            m_viewModel->contentBrowserOperationError = "workspace.source_open.unsupported";
            return;
        }
        auto document = m_pcg->documents.Open(asset->id, opened.identity, result.location.absolutePath);
        if (document.HasError()) {
            if (opened.disposition == DocumentOpenDisposition::Opened)
                static_cast<void>(m_documentRegistry.Close(opened.identity.instance));
            LOG_ERROR("editor.pcg_document", "Graph source admission failed: %s", document.ErrorValue().message.c_str());
            m_viewModel->contentBrowserOperationError = "workspace.source_open.unavailable";
            return;
        }
        const auto &snapshot = document.Value();
        if (snapshot.identity.instance != opened.identity.instance) {
            static_cast<void>(m_documentRegistry.Close(opened.identity.instance));
            static_cast<void>(m_workspacePanelHost->FocusDocument(snapshot.identity.instance));
            return;
        }
        if (const auto tab = m_workspacePanelHost->OpenDocument(snapshot.identity.key); tab.HasError()) {
            if (opened.disposition == DocumentOpenDisposition::Opened) {
                static_cast<void>(m_pcg->documents.Close(opened.identity.instance, true));
                static_cast<void>(m_documentRegistry.Close(opened.identity.instance));
            }
            m_viewModel->contentBrowserOperationError = "workspace.source_open.unavailable";
            return;
        }
        RefreshPCGDocumentProjection(snapshot.identity.instance);
    }

    /** @copydoc EditorWorkspaceController::RefreshPCGDocumentProjection */
    void EditorWorkspaceController::RefreshPCGDocumentProjection(DocumentInstanceId instance) {
        const auto snapshot = m_pcg->documents.Snapshot(instance);
        if (snapshot.HasError())
            return;
        static_cast<void>(m_workspacePanelHost->SetDocumentDirty(instance, snapshot.Value().dirty));
        auto &documents = m_viewModel->pcgDocuments;
        auto found = std::ranges::find(documents, instance, [](const auto &entry) {
            return entry.snapshot.identity.instance;
        });
        if (found == documents.end()) {
            documents.emplace_back();
            found = std::prev(documents.end());
        }
        RefreshPCGCanvas(*found, snapshot.Value());
        found->previewAvailable = m_pcg->jobs && m_pcg->previewInputs && HasPCGPreviewGrant();
        UpdatePCGPreviews();
    }

    /** @copydoc EditorWorkspaceController::ExecutePCGDocument */
    Result<void> EditorWorkspaceController::ExecutePCGDocument(DocumentInstanceId instance, const PCGDocumentCommand &command) {
        auto result = m_pcg->documents.Execute(instance, command);
        if (result.HasValue())
            RefreshPCGDocumentProjection(instance);
        return result;
    }

    /** @copydoc EditorWorkspaceController::ReplayPCGDocument */
    Result<void> EditorWorkspaceController::ReplayPCGDocument(DocumentInstanceId instance, const PCGDocumentCommand &command, bool redo) {
        auto result = m_pcg->documents.Replay(instance, command, redo);
        if (result.HasValue())
            RefreshPCGDocumentProjection(instance);
        return result;
    }

    /** @copydoc EditorWorkspaceController::SavePCGDocument */
    Result<Assets::AssetSourcePublication> EditorWorkspaceController::SavePCGDocument(DocumentInstanceId instance,
                                                                                      const PCGDocumentCommand &command) {
        auto result = m_pcg->documents.Save(instance, command);
        RefreshPCGDocumentProjection(instance);
        return result;
    }

    /** @copydoc EditorWorkspaceController::ClosePCGDocument */
    Result<void> EditorWorkspaceController::ClosePCGDocument(DocumentInstanceId instance, bool discardDirty) {
        if (const auto tabs = m_viewModel->DocumentTabs();
            std::ranges::none_of(tabs, [instance](const WorkspaceDocumentTab &tab) {
            return tab.identity.instance == instance;
        }))
            return Result<void>::Failure(MakeError(PCGDocumentError(PCGDocumentCommandFailureReason::Stale)));
        if (const auto closed = m_pcg->documents.Close(instance, discardDirty); closed.HasError())
            return closed;
        RetirePCGPreview(instance);
        std::erase_if(m_viewModel->pcgDocuments, [instance](const auto &entry) {
            return entry.snapshot.identity.instance == instance;
        });
        return m_workspacePanelHost->CloseDocument(instance, WorkspaceDocumentClosePolicy::DiscardChanges);
    }

    /** @copydoc EditorWorkspaceController::HasDirtyPCGDocuments */
    bool EditorWorkspaceController::HasDirtyPCGDocuments() const {
        if (m_pcg->shutdown)
            return false;
        const auto snapshots = m_pcg->documents.Snapshots();
        return snapshots.HasError() || std::ranges::any_of(snapshots.Value(), &PCGDocumentSnapshot::dirty);
    }

    /** @copydoc EditorWorkspaceController::SavePCGDocuments */
    Result<void> EditorWorkspaceController::SavePCGDocuments() {
        if (m_pcg->shutdown)
            return Result<void>::Success();
        auto snapshots = m_pcg->documents.Snapshots();
        if (snapshots.HasError())
            return Result<void>::Failure(snapshots.ErrorValue());
        for (const auto &snapshot : snapshots.Value()) {
            if (!snapshot.dirty)
                continue;
            const auto publication =
                SavePCGDocument(snapshot.identity.instance, MakePCGDocumentCommand(CapturePCGEditorCommandFence(snapshot, true)));
            if (publication.HasError())
                return Result<void>::Failure(publication.ErrorValue());
            if (publication.Value().status != Assets::AssetSourcePublicationStatus::Durable)
                return Result<void>::Failure(*publication.Value().durabilityError);
        }
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::ShutdownPCGDocuments */
    Result<void> EditorWorkspaceController::ShutdownPCGDocuments(bool discardDirty) {
        auto result = m_pcg->documents.Shutdown(!discardDirty, discardDirty);
        if (result.HasValue()) {
            m_pcg->previews.clear();  // Sessions cancel and join before workspace roots retire.
            m_pcg->shutdown = true;
            m_viewModel->pcgDocuments.clear();
        }
        return result;
    }

    /** @copydoc EditorWorkspaceController::FlushPCGAutosave */
    void EditorWorkspaceController::FlushPCGAutosave() {
        if (m_pcg->shutdown)
            return;
        if (const auto recovery = m_pcg->documents.FlushRecovery(); recovery.HasError() && !m_pcg->autosaveErrorPresented) {
            m_pcg->autosaveErrorPresented = true;
            LOG_ERROR("editor.pcg_recovery", "Graph recovery checkpoint failed: %s", recovery.ErrorValue().message.c_str());
        }
    }

    /** @copydoc EditorWorkspaceController::UpdatePCGAutosave */
    void EditorWorkspaceController::UpdatePCGAutosave(float elapsedSeconds, int intervalMinutes) {
        UpdatePCGPreviews();
        if (m_pcg->shutdown || intervalMinutes <= 0 || !std::isfinite(elapsedSeconds) || elapsedSeconds <= 0)
            return;
        if (!HasDirtyPCGDocuments()) {
            m_pcg->autosaveElapsedSeconds = 0;
            return;
        }
        if (m_pcg->autosaveRetrySeconds > 0) {
            m_pcg->autosaveRetrySeconds = std::max(0.0F, m_pcg->autosaveRetrySeconds - elapsedSeconds);
            if (m_pcg->autosaveRetrySeconds > 0)
                return;
        }
        m_pcg->autosaveElapsedSeconds += elapsedSeconds;
        if (m_pcg->autosaveElapsedSeconds < static_cast<float>(intervalMinutes) * 60.0F)
            return;
        if (const auto recovered = m_pcg->documents.FlushRecovery(); recovered.HasError()) {
            m_pcg->autosaveRetrySeconds = 30;
            if (!m_pcg->autosaveErrorPresented)
                LOG_ERROR("editor.pcg_recovery", "Graph autosave failed: %s", recovered.ErrorValue().message.c_str());
            m_pcg->autosaveErrorPresented = true;
            return;
        }
        m_pcg->autosaveElapsedSeconds = 0;
        m_pcg->autosaveRetrySeconds = 0;
        m_pcg->autosaveErrorPresented = false;
    }

    /** @copydoc EditorWorkspaceController::HasActivePCGDocument */
    bool EditorWorkspaceController::HasActivePCGDocument() const noexcept {
        const auto active = m_viewModel->ActiveDocument();
        return std::ranges::any_of(m_viewModel->pcgDocuments, [active](const auto &entry) {
            return active == entry.snapshot.identity.instance;
        });
    }

    /** @copydoc EditorWorkspaceController::ProcessPCGDocumentShortcut */
    bool EditorWorkspaceController::ProcessPCGDocumentShortcut(const EditorWorkspaceViewCommandData &command) {
        using enum EditorWorkspaceViewCommand;
        if (command.command != UndoScene && command.command != RedoScene && command.command != SaveScene &&
            command.command != DeleteSelectedObjects)
            return false;
        const auto active = m_viewModel->ActiveDocument();
        const auto found = std::ranges::find_if(m_viewModel->pcgDocuments, [active](const auto &entry) {
            return active == entry.snapshot.identity.instance;
        });
        if (found == m_viewModel->pcgDocuments.end())
            return false;
        EditorWorkspaceViewCommandData routed;
        routed.command = EditPCGGraph;
        routed.documentInstance = found->snapshot.identity.instance;
        auto action = PCGEditorAction::Save;
        if (command.command == UndoScene)
            action = PCGEditorAction::Undo;
        else if (command.command == RedoScene)
            action = PCGEditorAction::Redo;
        else if (command.command == DeleteSelectedObjects)
            action = PCGEditorAction::RemoveSelection;
        routed.pcgRequest =
            PCGEditorRequest{.action = action, .fence = CapturePCGEditorCommandFence(found->snapshot, true), .presentation = found->canvas};
        return ProcessPCGDocumentCommand(routed);
    }

    /** @copydoc EditorWorkspaceController::ApplyPCGEditorRequest */
    Result<void> EditorWorkspaceController::ApplyPCGEditorRequest(PCGWorkspaceDocument &document, const PCGEditorRequest &request) {
        using enum PCGDocumentCommandFailureReason;
        const auto instance = document.snapshot.identity.instance;
        const auto current = m_pcg->documents.Snapshot(instance);
        if (current.HasError())
            return Result<void>::Failure(current.ErrorValue());
        const auto &snapshot = current.Value();
        const auto &fence = request.fence;
        if (m_viewModel->ActiveDocument() != instance || snapshot.session != fence.session ||
            snapshot.revision != fence.expectedRevision || snapshot.catalogRevision != fence.catalogRevision)
            return Result<void>::Failure(MakeError(PCGDocumentError(Stale)));
        if (fence.cancellation.IsCancellationRequested())
            return Result<void>::Failure(MakeError(PCGDocumentError(Cancelled)));
        if (const auto valid = ValidatePCGCanvas(request.presentation, *snapshot.source); valid.HasError())
            return valid;
        return ExecutePCGEditorRequest(document, request, snapshot);
    }

    /** @copydoc EditorWorkspaceController::ExecutePCGEditorRequest */
    Result<void> EditorWorkspaceController::ExecutePCGEditorRequest(PCGWorkspaceDocument &document, const PCGEditorRequest &request,
                                                                    const PCGDocumentSnapshot &snapshot) {
        using enum PCGEditorAction;
        const auto instance = snapshot.identity.instance;
        const auto &catalog = PCGWorkspaceCatalog(m_viewModel->pcgCatalog.get());
        if (request.action == ApplyProperties) {
            if (!request.authoring)
                return Result<void>::Failure(MakeError(PCGDocumentError(PCGDocumentCommandFailureReason::Invalid)));
            auto prepared = request.authoring->Command(snapshot, catalog.schemas, request.fence.canEdit);
            if (prepared.HasError())
                return Result<void>::Failure(prepared.ErrorValue());
            auto command = std::move(prepared).Value();
            command.cancellation = request.fence.cancellation;
            return ExecutePCGDocument(instance, command);
        }
        if (request.action == Present) {
            document.canvas = request.presentation;
            return Result<void>::Success();
        }
        if (request.action == PreviewRefresh)
            return RequestPCGPreview(instance, request.fence.cancellation);
        if (request.action == PreviewCancel) {
            CancelPCGPreview(instance);
            return Result<void>::Success();
        }
        if (request.action == Save) {
            const auto saved = SavePCGDocument(instance, MakePCGDocumentCommand(request.fence));
            if (saved.HasError())
                return Result<void>::Failure(saved.ErrorValue());
            if (saved.Value().status != Assets::AssetSourcePublicationStatus::Durable)
                return Result<void>::Failure(*saved.Value().durabilityError);
            return Result<void>::Success();
        }
        if (request.action == Undo || request.action == Redo)
            return ReplayPCGDocument(instance, MakePCGDocumentCommand(request.fence), request.action == Redo);
        const auto edit = PreparePCGEdit(request, *snapshot.source, catalog.palette);
        if (edit.HasError())
            return Result<void>::Failure(edit.ErrorValue());
        const auto executed = ExecutePCGDocument(instance, edit.Value());
        if (executed.HasValue() && request.action == CreateNode) {
            const auto id = std::get<PutPCGNode>(edit.Value().operations.front()).value.id;
            document.canvas.selection = {id};
            const auto placement = std::ranges::find(document.canvas.placements, id, &PCGNodePlacement::node);
            if (placement != document.canvas.placements.end())
                placement->position = {-document.canvas.pan.x / document.canvas.zoom, -document.canvas.pan.y / document.canvas.zoom};
        }
        return executed;
    }

    /** @copydoc EditorWorkspaceController::ProcessPCGDocumentCommand */
    bool EditorWorkspaceController::ProcessPCGDocumentCommand(const EditorWorkspaceViewCommandData &command) {
        if (command.command != EditorWorkspaceViewCommand::EditPCGGraph)
            return ProcessPCGDocumentShortcut(command);
        if (!command.documentInstance || !command.pcgRequest)
            return true;
        auto &documents = m_viewModel->pcgDocuments;
        if (const auto found = std::ranges::find(documents, *command.documentInstance,
                                                 [](const auto &entry) {
            return entry.snapshot.identity.instance;
        });
            found != documents.end()) {
            const auto result = ApplyPCGEditorRequest(*found, *command.pcgRequest);
            found->error = result.HasError() ? std::optional{result.ErrorValue()} : std::nullopt;
        }
        return true;
    }
}  // namespace Horo::Editor
