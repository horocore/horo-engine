#include "../docking/WorkspacePathText.h"
#include "Horo/Application/ProjectCollisionSettings.h"
#include "Horo/Application/ProjectCompatibility.h"
#include "Horo/Application/ProjectSurfaceSettings.h"
#include "Horo/Assets/AssetRegistrySnapshot.h"
#include "Horo/Editor/PhysicsInspector.h"
#include "Horo/Editor/SceneTransactionContext.h"
#include "editor/core/workspace/ColliderViewportRequest.h"
#include "editor/core/workspace/PhysicsInspectorChoices.h"
#include "editor/core/workspace/PhysicsInspectorRequest.h"
#include "editor/gameplay/EditorPlaySessionController.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryChannelChoice.h"
#include "editor/screens/workspace/scene/EditorWorkspaceSceneDocumentState.h"

#include <algorithm>
#include <array>

namespace Horo::Editor {
    /** @copydoc EditorWorkspaceController::RefreshPhysicsProfiles */
    void EditorWorkspaceController::RefreshPhysicsProfiles() {
        m_viewModel->characterSurfaces.reset();
        m_viewModel->physicsProfiles.clear();
        m_viewModel->physicsQueryChannels.clear();
        const auto metadata = Application::LoadProjectMetadata(ProjectRoot());
        if (metadata.HasError())
            return;
        const auto surfaces = Application::LoadProjectSurfaceSettings(ProjectRoot(), metadata.Value().projectId);
        if (surfaces.HasValue())
            m_viewModel->characterSurfaces = surfaces.Value().settings->Catalog();
        const auto document = Application::LoadProjectCollisionSettings(ProjectRoot(), metadata.Value().projectId);
        if (document.HasError())
            return;
        for (const auto &profile : document.Value().settings->Input().profiles)
            m_viewModel->physicsProfiles.emplace_back(profile.id, profile.name);
        const auto &settings = *document.Value().settings;
        for (const auto &channel : settings.Schema()->QueryChannels()) {
            if (!channel.enabled)
                continue;
            const auto &labels = settings.Input().channels;
            const auto label =
                std::ranges::find(labels, channel.id, &Application::CollisionDisplayMetadata<Physics::PhysicsQueryChannelId>::id);
            m_viewModel->physicsQueryChannels.emplace_back(channel.id, label != labels.end() ? label->name : channel.id.ToString());
        }
    }

    /** @copydoc EditorWorkspaceController::RefreshPhysicsMaterials */
    void EditorWorkspaceController::RefreshPhysicsMaterials() {
        m_viewModel->physicsMaterials.clear();
        for (const auto &record : m_assetRegistry.Records())
            if (record.type.Value() == "core.physics_material")
                m_viewModel->physicsMaterials.emplace_back(record.id,
                                                           WorkspacePathText(WorkspaceNativePath(record.sourcePath.String()).stem()));
    }

    /** @copydoc EditorWorkspaceController::RefreshPhysicsInspectorPort */
    void EditorWorkspaceController::RefreshPhysicsInspectorPort() {
        if (std::this_thread::get_id() != m_physicsOwnerThread)
            return;
        m_viewModel->PhysicsContext() = {};
        if (!m_physicsDocumentOwner.IsValid())
            return;
        const auto epoch = SceneState().document.ReplacementEpoch();
        m_viewModel->PhysicsContext() = {{m_physicsDocumentOwner, epoch},
                                         SceneState().document.Revision().value,
                                         SceneState().document.State().value,
                                         false,
                                         {}};
        if (SceneState().physicsTransactions && m_physicsReplacementEpoch == epoch) {
            m_viewModel->PhysicsContext().canEdit = true;
            return;
        }
        if (SceneState().physicsTransactions)
            SceneState().physicsTransactions->Shutdown();
        SceneState().physicsTransactions.reset();
        m_physicsReplacementEpoch = epoch;
        auto port = SceneDocumentTransactions::Bind(SceneState().document, SceneState().history, {m_physicsDocumentOwner, epoch});
        if (port.HasError()) {
            m_viewModel->physicsEditError = port.ErrorValue().message;
            return;
        }
        SceneState().physicsTransactions.emplace(std::move(port).Value());
        m_viewModel->PhysicsContext().canEdit = true;
        m_viewModel->physicsEditError.clear();
    }

    /** @copydoc EditorWorkspaceController::CapturePhysicsInspectorSnapshot */
    Result<SceneTransactionSnapshot> EditorWorkspaceController::CapturePhysicsInspectorSnapshot(
        const SceneObjectId object, const PhysicsInspectorRequest &request) const {
        using Return = Result<SceneTransactionSnapshot>;
        const auto &selection = m_selection.Current();
        if (selection.objects.size() != 1 || selection.primary != object || selection.objects.front() != object ||
            selection.revision.value != request.selectionRevision)
            return Return::Failure(MakeError(SceneTransactionError(SceneTransactionFailure::Unauthorized)));
        auto snapshot = SceneState().physicsTransactions->Snapshot();
        if (snapshot.HasError())
            return snapshot;
        if (request.context.session != snapshot.Value().session || request.context.revision != snapshot.Value().revision ||
            request.context.state != snapshot.Value().state)
            return Return::Failure(MakeError(SceneTransactionError(SceneTransactionFailure::Stale)));
        return snapshot;
    }

    /** @copydoc EditorWorkspaceController::ApplyPhysicsInspectorCommand */
    void EditorWorkspaceController::ApplyPhysicsInspectorCommand(const EditorWorkspaceViewCommandData &command) {
        const auto reject = [this](const Error &error) {
            m_viewModel->physicsEditError = error.message;
        };
        if (std::this_thread::get_id() != m_physicsOwnerThread)
            return;
        const auto *request = command.physicsPayload.Request();
        if (!command.objectPayload || !request)
            return;
        RefreshPhysicsInspectorPort();
        if (!SceneState().physicsTransactions) {
            reject(MakeError(SceneTransactionError(SceneTransactionFailure::Closed)));
            return;
        }
        const auto snapshot = CapturePhysicsInspectorSnapshot(*command.objectPayload, *request);
        if (snapshot.HasError()) {
            reject(snapshot.ErrorValue());
            return;
        }
        auto replacement = PreparePhysicsInspectorEdit(snapshot.Value(), *command.objectPayload, request->values);
        if (replacement.HasError()) {
            reject(replacement.ErrorValue());
            return;
        }
        SceneCommandResult event;
        event.object = *command.objectPayload;
        event.kind = DocumentChangeKind::ComponentChanged;
        event.affectedObjects.push_back(event.object);  // Reserve event storage before publication.
        const SceneTransactionContext context{snapshot.Value().session, snapshot.Value().revision, snapshot.Value().state, true,
                                              request->context.cancellation};
        const std::array changes{std::move(replacement).Value()};
        const auto committed = SceneState().physicsTransactions->Execute(context, changes);
        if (committed.HasError()) {
            reject(committed.ErrorValue());
            return;
        }
        event.revision = DocumentRevision{committed.Value().revision};
        event.state = DocumentStateId{committed.Value().state};
        event.committed = committed.Value().committed;
        m_viewModel->physicsEditError.clear();
        HandleDocumentCommandResult(Result<SceneCommandResult>::Success(std::move(event)), "Update Physics components");
    }
}  // namespace Horo::Editor

namespace Horo::Editor {
    /** @copydoc EditorWorkspaceController::ApplyColliderViewportCommand */
    void EditorWorkspaceController::ApplyColliderViewportCommand(const EditorWorkspaceViewCommandData &command) {
        if (std::this_thread::get_id() != m_physicsOwnerThread || !command.colliderPayload)
            return;
        RefreshPhysicsInspectorPort();
        const ColliderViewportRequest &request = *command.colliderPayload;
        const auto reject = [this](const Error &error) {
            m_viewModel->physicsEditError = error.message;
        };
        if (!SceneState().physicsTransactions || m_playSession->IsActive()) {
            reject(MakeError(SceneTransactionError(SceneTransactionFailure::Closed)));
            return;
        }
        const auto snapshot = SceneState().physicsTransactions->Snapshot();
        if (snapshot.HasError()) {
            reject(snapshot.ErrorValue());
            return;
        }
        if (request.context.session != snapshot.Value().session || request.context.revision != snapshot.Value().revision ||
            request.context.state != snapshot.Value().state || request.selectionRevision != m_viewModel->colliderSelectionRevision) {
            reject(MakeError(SceneTransactionError(SceneTransactionFailure::Stale)));
            return;
        }
        if (request.context.cancellation.IsCancellationRequested()) {
            reject(MakeError(SceneTransactionError(SceneTransactionFailure::Cancelled)));
            return;
        }
        if (command.command == EditorWorkspaceViewCommand::SelectPhysicsColliders) {
            if (const auto valid = ValidateColliderViewportSelection(request.selection); valid.HasError()) {
                reject(valid.ErrorValue());
                return;
            }
            m_viewModel->selectedColliders = request.selection;
            ++m_viewModel->colliderSelectionRevision;
            m_viewModel->physicsEditError.clear();
            return;
        }
        CommitColliderViewportEdits(request, snapshot.Value());
    }

    /** @copydoc EditorWorkspaceController::CommitColliderViewportEdits */
    void EditorWorkspaceController::CommitColliderViewportEdits(const ColliderViewportRequest &request,
                                                                const SceneTransactionSnapshot &snapshot) {
        const auto reject = [this](const Error &error) {
            m_viewModel->physicsEditError = error.message;
        };
        if (!request.context.canEdit || request.selection != m_viewModel->selectedColliders ||
            request.edits.size() != request.selection.size()) {
            reject(MakeError(SceneTransactionError(SceneTransactionFailure::Unauthorized)));
            return;
        }
        for (const auto &edit : request.edits)
            if (std::ranges::find(request.selection, edit.target) == request.selection.end()) {
                reject(MakeError(SceneTransactionError(SceneTransactionFailure::Unauthorized)));
                return;
            }
        auto changes = PrepareColliderTransformEdits(snapshot, request.edits);
        if (changes.HasError()) {
            reject(changes.ErrorValue());
            return;
        }
        SceneCommandResult event;
        event.kind = DocumentChangeKind::ComponentChanged;
        for (const auto &change : changes.Value())
            event.affectedObjects.push_back(change.object);
        if (!event.affectedObjects.empty())
            event.object = event.affectedObjects.front();
        const auto committed = SceneState().physicsTransactions->Execute(request.context, changes.Value());
        if (committed.HasError()) {
            reject(committed.ErrorValue());
            return;
        }
        event.revision = {committed.Value().revision};
        event.state = {committed.Value().state};
        event.committed = committed.Value().committed;
        m_viewModel->physicsEditError.clear();
        HandleDocumentCommandResult(Result<SceneCommandResult>::Success(std::move(event)), "Edit collider children");
    }

    /** @copydoc EditorWorkspaceController::ValidateColliderViewportSelection */
    Result<void> EditorWorkspaceController::ValidateColliderViewportSelection(const std::span<const ColliderEditTarget> selection) const {
        if (selection.size() > SceneTransactionLimits{}.maximumChanges) {
            return Result<void>::Failure(MakeError(SceneTransactionError(SceneTransactionFailure::Capacity)));
        }
        for (std::size_t index = 0; index < selection.size(); ++index) {
            const auto target = selection[index];
            if (std::ranges::find(selection.begin(), selection.begin() + static_cast<std::ptrdiff_t>(index), target) !=
                selection.begin() + static_cast<std::ptrdiff_t>(index)) {
                return Result<void>::Failure(MakeError(SceneTransactionError(SceneTransactionFailure::Invalid)));
            }
            const auto found = std::ranges::find(m_viewModel->viewportColliders, target, &ColliderPresentation::target);
            if (found == m_viewModel->viewportColliders.end() || !found->visible || !found->editable) {
                return Result<void>::Failure(found != m_viewModel->viewportColliders.end() && found->diagnostic
                                                 ? *found->diagnostic
                                                 : MakeError(SceneTransactionError(SceneTransactionFailure::Unauthorized)));
            }
        }
        return Result<void>::Success();
    }
}  // namespace Horo::Editor
