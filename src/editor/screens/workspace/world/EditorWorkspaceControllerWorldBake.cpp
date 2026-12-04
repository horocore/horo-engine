#include "../docking/WorkspacePathText.h"
#include "editor/screens/workspace/world/WorldWorkspacePresentation.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/PartitionedWorldWorkspace.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Foundation/OperationStore.h"
#include "Horo/Network/ReplicationMetadataCapture.h"
#include "editor/gameplay/ProjectGameplayRegistry.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/screen/EditorWorkspaceDependencies.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "EditorWorkspaceWorldBakeState.h"

namespace Horo::Editor {
    namespace {
        /** @brief Captures exact registry spelling and navigable page origins from one immutable project publication. */
        std::vector<Application::WorldBakePageSource> CapturePageSources(const PartitionedWorldSnapshot &current,
                                                                         const Assets::AssetRegistrySnapshot &registry,
                                                                         const std::filesystem::path &root,
                                                                         const std::string &documentSource) {
            std::vector<Application::WorldBakePageSource> sources;
            for (const auto &page : current.document.pages) {
                if (const auto *record = registry.Find(page.head.sourceAsset)) {
                    const auto relative = record->sourcePath.String();
                    const auto absolute = (root / relative).lexically_normal();
                    sources.push_back({page.head, {WorkspacePathText(absolute), 1, 1}, relative});
                } else if (!documentSource.empty()) {
                    const auto absolute = (root / documentSource).lexically_normal();
                    sources.push_back({page.head, {WorkspacePathText(absolute), 1, 1}, {}});
                }
            }
            return sources;
        }
    }  // namespace

    /** @copydoc EditorWorkspaceController::InitializeWorldBake */
    void EditorWorkspaceController::InitializeWorldBake(const EditorWorkspaceDependencies &dependencies) {
        m_worldBake = std::make_unique<WorldBakeState>();
        auto &bake = *m_worldBake;
        bake.operations = dependencies.worldBake.operations;
        if (dependencies.jobs && dependencies.worldBake.operations && dependencies.worldBake.output)
            bake.application.emplace(*dependencies.jobs, *dependencies.worldBake.operations, *dependencies.worldBake.output);
        if (dependencies.worldBake.project)
            bake.project = *dependencies.worldBake.project;
        else {
            constexpr std::string_view core = "Horo.Editor.WorldBake.Core.v1";
            const auto digest = ComputeSha256(std::as_bytes(std::span{core.data(), core.size()}));
            bake.project.fence = {dependencies.world.documentSessionOwner, 1, digest};
            bake.project.settings = digest;
            bake.project.triggers = dependencies.triggerBinding;
            if (dependencies.worldBake.dependencies)
                bake.project.dependencySource = *dependencies.worldBake.dependencies;
        }
        m_viewModel->World().bakeAvailable = bake.application.has_value();
    }

    /** @copydoc EditorWorkspaceController::SetWorldBakeProject */
    Result<void> EditorWorkspaceController::SetWorldBakeProject(Application::WorldBakeProjectCapture capture) {
        if (auto admitted = Application::ValidateWorldBakeProjectCapture(capture); admitted.HasError())
            return admitted;
        auto &current = m_worldBake->project;
        if (capture.fence.project == current.fence.project && capture.fence.revision <= current.fence.revision)
            return Result<void>::Failure(MakeError(Application::WorldBakeErrors::Stale));
        current = std::move(capture);
        UpdateWorldBake();
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::ReserveWorldBakeSources */
    Result<std::shared_ptr<const ProjectMutationLease>> EditorWorkspaceController::ReserveWorldBakeSources(
        const Application::WorldBakeRequest &request) {
        if (!request.sourceAuthority.files && !request.project.dependencySource)
            return Result<std::shared_ptr<const ProjectMutationLease>>::Success({});
        if (auto existing = m_worldBake->sourceReservation.lock())
            return Result<std::shared_ptr<const ProjectMutationLease>>::Success(std::move(existing));
        if (!m_mutations)
            return Result<std::shared_ptr<const ProjectMutationLease>>::Failure(MakeError(Application::WorldBakeErrors::Dependency));
        auto lease = m_mutations->TryAcquire({ProjectRoot(), ProjectMutationOwner::Asset, "world.bake.source.capture"});
        if (lease.HasError())
            return Result<std::shared_ptr<const ProjectMutationLease>>::Failure(lease.ErrorValue());
        auto retained = std::make_shared<const ProjectMutationLease>(std::move(lease).Value());
        m_worldBake->sourceReservation = retained;
        return Result<std::shared_ptr<const ProjectMutationLease>>::Success(std::move(retained));
    }

    /** @copydoc EditorWorkspaceController::StartWorldBake */
    Result<OperationId> EditorWorkspaceController::StartWorldBake(const Application::WorldBakeMode mode,
                                                                  const WorldDocumentFence &expected) {
        auto &bake = *m_worldBake;
        if (!bake.application)
            return Result<OperationId>::Failure(MakeError(Application::WorldBakeErrors::Closed));
        const auto &owner = m_partitionedWorld ? *m_partitionedWorld : WorldDocuments();
        const auto current = owner.Snapshot();
        if (current.HasError())
            return Result<OperationId>::Failure(current.ErrorValue());
        if (current.Value()->fence != expected)
            return Result<OperationId>::Failure(MakeError(WorldDocumentErrors::Stale));
        const auto registry = m_mutableAssetRegistry ? m_mutableAssetRegistry->Snapshot() : m_assetRegistry;
        auto project = bake.project;
        project.fence.registryRevision = registry.Revision().value;
        if (!m_gameplayRegistry)
            return Result<OperationId>::Failure(MakeError(Application::WorldBakeErrors::Dependency));
        if (const auto *error = m_gameplayRegistry->ReplicationMetadataError())
            return Result<OperationId>::Failure(*error);
        if (!m_gameplayRegistry->ReplicationMetadata())
            return Result<OperationId>::Failure(MakeError(Application::WorldBakeErrors::Dependency));
        project.replication = m_gameplayRegistry->ReplicationMetadata();
        project.fence.replication = project.replication->Fingerprint();
        Application::WorldBakeRequest request{.document = current.Value(),
                                              .project = std::move(project),
                                              .registry = registry,
                                              .sourceAuthority = {m_worldSourceFiles, m_workspaceSession, 1},
                                              .mode = mode};
        auto reserved = ReserveWorldBakeSources(request);
        if (reserved.HasError())
            return Result<OperationId>::Failure(reserved.ErrorValue());
        request.sourceAuthority.reservation = std::move(reserved).Value();
        if (m_localization)
            request.title = m_localization->Get("editor", mode == Application::WorldBakeMode::Bake ? "workspace.world.bake"
                                                                                                   : "workspace.world.validate");
        request.sources = CapturePageSources(*current.Value(), registry, ProjectRoot(), m_viewModel->World().documentSource);
        const auto accepted = bake.application->Submit(std::move(request));
        UpdateWorldBake();
        return accepted;
    }

    /** @copydoc EditorWorkspaceController::UpdateWorldBake */
    void EditorWorkspaceController::UpdateWorldBake() {
        auto &bake = *m_worldBake;
        if (!bake.application)
            return;
        const auto current = (m_partitionedWorld ? *m_partitionedWorld : WorldDocuments()).Snapshot();
        auto project = bake.project.fence;
        project.replication =
            m_gameplayRegistry && !m_gameplayRegistry->ReplicationMetadataError() && m_gameplayRegistry->ReplicationMetadata()
                ? m_gameplayRegistry->ReplicationMetadata()->Fingerprint()
                : Sha256Digest{};
        project.registryRevision = (m_mutableAssetRegistry ? m_mutableAssetRegistry->Snapshot() : m_assetRegistry).Revision().value;
        const auto lease = current.HasValue() ? current.Value() : PartitionedWorldSnapshotLease{};
        bake.application->Pump(lease, project);
        m_viewModel->World().bakeOperation = bake.application->ActiveOperation();
        const auto output = bake.application->Published();
        m_viewModel->World().bakeCurrent = output && lease && output->document == lease->fence && output->project == project;
    }

    /** @copydoc EditorWorkspaceController::RequestWorldBakeCancellation */
    Result<void> EditorWorkspaceController::RequestWorldBakeCancellation(const std::optional<OperationId> expected) {
        auto *const operations = m_worldBake->operations;
        if (!operations || !expected.has_value() || expected != m_viewModel->World().bakeOperation)
            return Result<void>::Failure(MakeError(Application::WorldBakeErrors::Stale));
        if (!operations->RequestCancel(*expected))
            return Result<void>::Failure(MakeError(Application::WorldBakeErrors::Stale));
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::ProcessWorldBakeCommand */
    bool EditorWorkspaceController::ProcessWorldBakeCommand(const EditorWorkspaceViewCommandData &command) {
        using enum EditorWorkspaceViewCommand;
        if (command.command == CancelWorldBake) {
            if (auto cancelled = RequestWorldBakeCancellation(command.worldBakeOperation); cancelled.HasError())
                m_viewModel->World().documentError = cancelled.ErrorValue();
            return true;
        }
        if (command.command != BakeWorldCells && command.command != ValidateWorldCells)
            return false;
        if (!command.worldDocumentFence) {
            m_viewModel->World().documentError = MakeError(WorldDocumentErrors::Invalid);
            return true;
        }
        const auto mode = command.command == BakeWorldCells ? Application::WorldBakeMode::Bake : Application::WorldBakeMode::Validate;
        const auto accepted = StartWorldBake(mode, *command.worldDocumentFence);
        m_viewModel->World().documentError = accepted.HasError() ? std::optional{accepted.ErrorValue()} : std::nullopt;
        return true;
    }
}  // namespace Horo::Editor
