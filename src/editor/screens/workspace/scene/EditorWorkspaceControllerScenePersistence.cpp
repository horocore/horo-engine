#include "../docking/WorkspacePathText.h"
#include "Horo/Editor/EditorWorkspaceEvents.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "editor/core/document/SceneDocumentPersistence.h"
#include "editor/core/document/SceneFileWatchService.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/scene/EditorWorkspaceSceneDocumentState.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>

namespace Horo::Editor {
    /** @copydoc EditorWorkspaceController::UpdateAutosave */
    void EditorWorkspaceController::UpdateAutosave(const float elapsedSeconds, const int intervalMinutes) {
        UpdatePCGAutosave(elapsedSeconds, intervalMinutes);
        UpdatePrefabAutosave(elapsedSeconds, intervalMinutes);
        UpdateUiCanvasAutosave(elapsedSeconds, intervalMinutes);
        UpdateAiDocumentRecovery(elapsedSeconds, intervalMinutes);
        const auto currentState = SceneState().document.State();
        const auto dirty = SceneState().document.IsDirty();
        if (m_requestedSceneRecovery && (!dirty || !m_requestedSceneRecovery->Matches(SceneState().document.Revision(), currentState)))
            m_requestedSceneRecovery.reset();
        if (!dirty) {
            m_autosaveElapsedSeconds = 0.0F;
            if (std::isfinite(elapsedSeconds) && elapsedSeconds > 0.0F)
                m_autosaveRetryDelaySeconds = std::max(0.0F, m_autosaveRetryDelaySeconds - elapsedSeconds);
            if (m_autosaveRetryDelaySeconds == 0.0F)
                RetireCleanSceneAutosave();
            return;
        }
        if (intervalMinutes <= 0 || !std::isfinite(elapsedSeconds) || elapsedSeconds <= 0.0F || m_viewModel->recoveryAvailable ||
            m_autosaveSuppressedForDiscard)
            return;
        if (currentState == m_lastAutosavedState)
            return;
        if (m_autosaveRetryDelaySeconds > 0.0F) {
            m_autosaveRetryDelaySeconds = std::max(0.0F, m_autosaveRetryDelaySeconds - elapsedSeconds);
            if (m_autosaveRetryDelaySeconds > 0.0F)
                return;
        }

        m_autosaveElapsedSeconds += elapsedSeconds;
        const float intervalSeconds = static_cast<float>(intervalMinutes) * 60.0F;
        using Checkpoint = SceneDocumentState::ApprovalCheckpoint;
        const auto checkpoint = SceneState().approvalCheckpoint;
        const bool approvalUndone =
            m_sceneAutosaveFingerprint &&
            (checkpoint == Checkpoint::Undone || (checkpoint == Checkpoint::Recorded && currentState < m_lastAutosavedState));
        if (m_requestedSceneRecovery || approvalUndone || m_autosaveElapsedSeconds >= intervalSeconds)
            WriteAutosaveRecovery();
    }

    /** @copydoc EditorWorkspaceController::FlushAutosave */
    void EditorWorkspaceController::FlushAutosave() {
        FlushPrefabAutosave();
        FlushAiDocumentRecovery();
        FlushPCGAutosave();
        if (!SceneState().document.IsDirty())
            RetireCleanSceneAutosave();
        else if (!m_viewModel->recoveryAvailable && !m_autosaveSuppressedForDiscard &&
                 SceneState().document.State() != m_lastAutosavedState)
            WriteAutosaveRecovery();
    }

    /** @copydoc EditorWorkspaceController::RetireCleanSceneAutosave */
    void EditorWorkspaceController::RetireCleanSceneAutosave() {
        if (!m_sceneAutosaveFingerprint || m_viewModel->recoveryAvailable || m_mutations == nullptr || m_durableFiles == nullptr)
            return;
        const auto discarded = DiscardProjectSceneRecovery(ProjectRoot(), *m_mutations, *m_durableFiles, &*m_sceneAutosaveFingerprint);
        if (discarded.HasError()) {
            m_autosaveRetryDelaySeconds = 30.0F;
            LOG_WARN("editor.scene_recovery", "Could not retire the superseded recovery checkpoint: %s",
                     discarded.ErrorValue().message.c_str());
            return;
        }
        m_lastAutosavedState = {};
        m_sceneAutosaveFingerprint.reset();
        m_autosaveRetryDelaySeconds = 0.0F;
    }

    /** @copydoc EditorWorkspaceController::WriteAutosaveRecovery */
    void EditorWorkspaceController::WriteAutosaveRecovery() {
        if (!m_defaultScenePath.has_value() || m_mutations == nullptr || m_durableFiles == nullptr)
            return;
        const SceneDocumentSnapshot snapshot = SceneState().document.Snapshot();
        const auto approval = m_requestedSceneRecovery && m_requestedSceneRecovery->Matches(snapshot.revision, snapshot.state)
                                  ? m_requestedSceneRecovery
                                  : std::nullopt;
        auto written = WriteProjectSceneRecovery(ProjectRoot(), *m_defaultScenePath, snapshot, SceneState().document.SavedRevision(),
                                                 SceneState().document.SavedState(), *m_mutations, *m_durableFiles, approval);
        if (written.HasError()) {
            m_autosaveRetryDelaySeconds = 30.0F;
            LOG_ERROR("editor.scene_recovery", "Autosave recovery write failed: %s", written.ErrorValue().message.c_str());
            return;
        }
        m_lastAutosavedState = snapshot.state;
        m_sceneAutosaveFingerprint = std::move(written).Value();
        using Checkpoint = SceneDocumentState::ApprovalCheckpoint;
        SceneState().approvalCheckpoint = approval ? Checkpoint::Recorded : Checkpoint::None;
        if (approval && m_requestedSceneRecovery == approval)
            m_requestedSceneRecovery.reset();
        m_autosaveElapsedSeconds = 0.0F;
        m_autosaveRetryDelaySeconds = 0.0F;
        LOG_INFO("editor.scene_recovery", "Autosaved recovery revision %llu for '%s'.",
                 static_cast<unsigned long long>(snapshot.revision.value), WorkspacePathText(*m_defaultScenePath).c_str());
    }

    bool EditorWorkspaceController::CommitSceneSave(const DocumentRevision revision, const DocumentStateId state,
                                                    SceneFileFingerprint fingerprint, const DocumentChangeKind kind,
                                                    const std::optional<std::filesystem::path> &newActivePath) {
        if (const Result<void> marked = SceneState().document.MarkSaved(revision, state); marked.HasError()) {
            LOG_ERROR("editor.scene_document", "Saved scene state could not be acknowledged: %s", marked.ErrorValue().message.c_str());
            return false;
        }
        if (newActivePath.has_value())
            m_defaultScenePath = *newActivePath;
        m_requestedSceneRecovery.reset();
        m_sceneFingerprint = std::move(fingerprint);
        if (m_sceneFileWatch != nullptr)
            m_sceneFileWatch->Reset();
        m_viewModel->sceneExternalConflict = false;
        m_sceneFileWatchErrorPresented = false;
        m_sceneFileWatchElapsedSeconds = 0.0F;
        if (const Result<void> recoveryDiscarded = DiscardProjectSceneRecovery(ProjectRoot(), *m_mutations, *m_durableFiles);
            recoveryDiscarded.HasError()) {
            LOG_WARN("editor.scene_recovery", "Saved scene but could not clean recovery state: %s",
                     recoveryDiscarded.ErrorValue().message.c_str());
        } else {
            m_viewModel->recoveryAvailable = false;
            m_lastAutosavedState = {};
            m_sceneAutosaveFingerprint.reset();
        }
        m_autosaveSuppressedForDiscard = false;
        m_dataBus.Publish(SceneDocumentChangedEvent{SceneState().document.Revision(),
                                                    SceneState().document.State(),
                                                    kind,
                                                    SceneState().document.IsDirty(),
                                                    {}});
        RefreshSceneProjections();
        return true;
    }

    /** @copydoc EditorWorkspaceController::SaveScene */
    void EditorWorkspaceController::SaveScene(const bool overwriteConflict) {
        if (auto drained = DrainPrefabRecovery(); drained.HasError()) {
            LOG_ERROR("editor.scene_document", "Prefab recovery is still active: %s", drained.ErrorValue().message.c_str());
            return;
        }
        if (m_navigationSettings) {
            if (const auto saved = SaveNavigationDocuments(); saved.HasError())
                LOG_ERROR("editor.navigation_document", "Coordinated save failed: %s", saved.ErrorValue().message.c_str());
            return;  // The canonical active Scene participated in the same source-save session.
        }
        if (!m_defaultScenePath.has_value() || m_mutations == nullptr || m_durableFiles == nullptr) {
            LOG_ERROR("editor.scene_document", "Save rejected because the project scene path or "
                                               "durable writer services are unavailable.");
            return;
        }

        const SceneDocumentSnapshot snapshot = SceneState().document.Snapshot();
        if (!m_sceneFingerprint.has_value()) {
            LOG_ERROR("editor.scene_document", "Save rejected because the canonical scene identity is unavailable.");
            return;
        }
        const Result<ProjectSceneSaveResult> saved = SaveProjectScene(ProjectRoot(), *m_defaultScenePath, snapshot, *m_sceneFingerprint,
                                                                      overwriteConflict, *m_mutations, *m_durableFiles);
        if (saved.HasError()) {
            LOG_ERROR("editor.scene_document", "Scene save failed for '%s': %s", WorkspacePathText(*m_defaultScenePath).c_str(),
                      saved.ErrorValue().message.c_str());
            return;
        }
        if (saved.Value().status == ProjectSceneSaveStatus::Conflict) {
            m_viewModel->sceneExternalConflict = true;
            LOG_WARN("editor.scene_document", "Save paused because '%s' changed outside this document session.",
                     WorkspacePathText(*m_defaultScenePath).c_str());
            return;
        }

        if (!CommitSceneSave(snapshot.revision, snapshot.state, saved.Value().fingerprint, DocumentChangeKind::SaveStateChanged))
            return;
        LOG_INFO("editor.scene_document", "Saved scene revision %llu to '%s'.", static_cast<unsigned long long>(snapshot.revision.value),
                 WorkspacePathText(*m_defaultScenePath).c_str());
    }

    std::optional<std::filesystem::path> EditorWorkspaceController::ResolveSceneSaveDestination(
        const std::filesystem::path &absolutePath) const {
        std::error_code canonicalError;
        const std::filesystem::path destination = std::filesystem::weakly_canonical(absolutePath, canonicalError);
        if (canonicalError) {
            LOG_ERROR("editor.scene_document", "Destination save rejected because '%s' could not be normalized: %s",
                      WorkspacePathText(absolutePath).c_str(), canonicalError.message().c_str());
            return std::nullopt;
        }
        if (!destination.is_absolute()) {
            LOG_ERROR("editor.scene_document", "Destination save rejected because '%s' is not absolute.",
                      WorkspacePathText(destination).c_str());
            return std::nullopt;
        }
        if (destination.extension() != ".horo") {
            LOG_ERROR("editor.scene_document", "Destination save requires a .horo scene path.");
            return std::nullopt;
        }
        if (const auto inspected = InspectProjectSceneFingerprint(ProjectRoot(), destination); inspected.HasError()) {
            LOG_ERROR("editor.scene_document", "Destination save rejected: %s", inspected.ErrorValue().message.c_str());
            return std::nullopt;
        }
        return destination;
    }

    /** @copydoc EditorWorkspaceController::SaveSceneToPath */
    void EditorWorkspaceController::SaveSceneToPath(const std::filesystem::path &absolutePath, const bool copyOnly) {
        if (!m_defaultScenePath.has_value() || m_mutations == nullptr || m_durableFiles == nullptr) {
            LOG_ERROR("editor.scene_document", "Destination save rejected because the active scene or "
                                               "durable writer services are unavailable.");
            return;
        }

        const std::optional<std::filesystem::path> destination = ResolveSceneSaveDestination(absolutePath);
        if (!destination.has_value())
            return;
        const std::filesystem::path activePath = m_defaultScenePath->lexically_normal();
        if (copyOnly && *destination == activePath) {
            LOG_ERROR("editor.scene_document", "Save Copy As rejected because the destination is the active scene path '%s'.",
                      WorkspacePathText(activePath).c_str());
            return;
        }
        if (!copyOnly && *destination == activePath) {
            SaveScene(true);
            return;
        }

        if (!copyOnly && HasDirtyCollisionSettings()) {
            LOG_ERROR("editor.collision", "Save or discard collision settings before changing the active Scene identity.");
            return;
        }
        if (!copyOnly && !PrepareNavigationSceneReplacement("Save As"))
            return;

        const SceneDocumentSnapshot snapshot = SceneState().document.Snapshot();
        auto saved = SaveProjectSceneToPath(ProjectRoot(), *destination, snapshot, true, *m_mutations, *m_durableFiles);
        if (saved.HasError()) {
            LOG_ERROR("editor.scene_document", "%s failed for '%s': %s", copyOnly ? "Save Copy As" : "Save As",
                      WorkspacePathText(*destination).c_str(), saved.ErrorValue().message.c_str());
            return;
        }
        if (saved.Value().status != ProjectSceneDestinationSaveStatus::Saved) {
            LOG_WARN("editor.scene_document", "%s paused because destination '%s' changed during the save.",
                     copyOnly ? "Save Copy As" : "Save As", WorkspacePathText(*destination).c_str());
            return;
        }

        if (copyOnly) {
            LOG_INFO("editor.scene_document", "Saved scene copy revision %llu to '%s'.",
                     static_cast<unsigned long long>(snapshot.revision.value), WorkspacePathText(*destination).c_str());
            return;
        }

        CompleteSceneSaveAs(snapshot, saved.Value().fingerprint, *destination);
    }

    /** @copydoc EditorWorkspaceController::CompleteSceneSaveAs */
    void EditorWorkspaceController::CompleteSceneSaveAs(const SceneDocumentSnapshot &snapshot, const SceneFileFingerprint &fingerprint,
                                                        const std::filesystem::path &destination) {
        const std::filesystem::path projectRoot{ProjectRoot()};
        if (const Result<void> defaultSceneUpdated = SetProjectDefaultScenePath(projectRoot, destination, *m_mutations, *m_durableFiles);
            defaultSceneUpdated.HasError()) {
            LOG_ERROR("editor.scene_document", "Scene was written to '%s', but the project's default scene could not be updated: %s",
                      WorkspacePathText(destination).c_str(), defaultSceneUpdated.ErrorValue().message.c_str());
            return;
        }

        if (auto closed = ShutdownCollisionSettings(); closed.HasError())
            return;
        if (!CommitSceneSave(snapshot.revision, snapshot.state, fingerprint, DocumentChangeKind::SaveStateChanged, destination))
            return;
        LOG_INFO("editor.scene_document", "Saved scene revision %llu as '%s'; active document identity was updated.",
                 static_cast<unsigned long long>(snapshot.revision.value), WorkspacePathText(destination).c_str());
    }
}  // namespace Horo::Editor
