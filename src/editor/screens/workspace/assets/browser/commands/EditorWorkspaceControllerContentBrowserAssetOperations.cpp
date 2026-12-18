#include "../../../docking/WorkspacePathText.h"
#include "../ContentBrowserModel.h"
#include "Horo/AI/DecisionPlanCodec.h"
#include "Horo/AI/EnvironmentQuerySourceCodec.h"
#include "Horo/Application/ProjectAssetImportCommitter.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Editor/BlackboardSchemaDocument.h"
#include "Horo/Editor/CollisionProjectSettingsSession.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Editor/SequenceDocument.h"
#include "Horo/Editor/SourceFileOpenService.h"
#include "Horo/Foundation/Paths.h"
#include "editor/menu/EditorMenuPlatform.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/ai/AiAssetCreationRequests.h"
#include "editor/screens/workspace/ai/WorkspaceAiPresentation.h"
#include "editor/screens/workspace/ai/queries/EnvironmentQueryCreationRequest.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserWorkspacePresentation.h"
#include "editor/screens/workspace/assets/browser/EditorWorkspaceControllerContentBrowserInternal.h"
#include "editor/screens/workspace/prefab/assets/PrefabAssetMutation.h"
#include "editor/screens/workspace/sequence/SequenceAssetPublication.h"

namespace Horo::Editor {

    bool EditorWorkspaceController::ResolveContentBrowserAssetTransferMetadata(const std::filesystem::path &projectRoot,
                                                                               const std::filesystem::path &source,
                                                                               Assets::AssetId &assetId,
                                                                               std::vector<std::filesystem::path> &companions) {
        const std::string projectPath = WorkspacePortablePathText(source.lexically_relative(projectRoot));
        const Assets::AssetRecord *record = m_assetRegistry.FindByPath(projectPath);
        const auto validatedCompanions = ValidatedAssetCompanions(source, true);
        if (record == nullptr || !validatedCompanions.has_value()) {
            m_viewModel->contentBrowserOperationError = record == nullptr ? "workspace.content_browser.operation.asset_required"
                                                                          : "workspace.content_browser.operation.companion_invalid";
            return false;
        }
        assetId = record->id;
        companions = *validatedCompanions;
        return true;
    }

    std::optional<EditorWorkspaceController::ContentBrowserAssetTransferPlan> EditorWorkspaceController::PrepareContentBrowserAssetTransfer(
        const std::filesystem::path &absoluteSource, const std::filesystem::path &absoluteDestinationDirectory, const bool moving) {
        if (m_mutations == nullptr || m_durableFiles == nullptr || m_mutableAssetRegistry == nullptr) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.unavailable";
            return std::nullopt;
        }
        const std::filesystem::path root = NormalizeAbsolute(WorkspaceNativePath(m_viewModel->ContentBrowser().directory.absoluteRootPath));
        const std::filesystem::path source = NormalizeAbsolute(absoluteSource);
        const std::filesystem::path destinationDirectory = NormalizeAbsolute(absoluteDestinationDirectory);
        std::error_code error;
        if (const auto sourceStatus = std::filesystem::symlink_status(source, error);
            error || std::filesystem::is_symlink(sourceStatus) || !std::filesystem::is_regular_file(sourceStatus) ||
            !HasPathPrefix(root, source) || !IsContentBrowserDirectoryTargetAllowed(root, destinationDirectory)) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_target";
            return std::nullopt;
        }
        if (moving && source.parent_path() == destinationDirectory) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.same_folder";
            return std::nullopt;
        }

        const std::filesystem::path projectRoot = NormalizeAbsolute(ProjectRoot());
        Assets::AssetId assetId;
        std::vector<std::filesystem::path> companions;
        if (!ResolveContentBrowserAssetTransferMetadata(projectRoot, source, assetId, companions))
            return std::nullopt;

        std::filesystem::path destination = destinationDirectory / source.filename();
        if ((!moving && (destinationDirectory == source.parent_path() || !AssetDestinationAvailable(source, destination, companions))) ||
            (moving && !AssetDestinationAvailable(source, destination, companions))) {
            if (moving) {
                m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.name_exists";
                return std::nullopt;
            }
            destination = ResolveDuplicateDestination(source, destinationDirectory, companions);
        }
        if (destination.empty()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.name_exists";
            return std::nullopt;
        }
        std::filesystem::path sourceSidecar = source;
        sourceSidecar += ".horo";
        return ContentBrowserAssetTransferPlan{
            .projectRoot = projectRoot,
            .source = source,
            .sourceSidecar = std::move(sourceSidecar),
            .destination = std::move(destination),
            .companions = std::move(companions),
            .assetId = assetId,
        };
    }

    /** @copydoc EditorWorkspaceController::PrepareAuthoredAssetDestination */
    std::optional<std::filesystem::path> EditorWorkspaceController::PrepareAuthoredAssetDestination(std::string_view directoryPath,
                                                                                                    std::string_view name,
                                                                                                    std::string_view extension,
                                                                                                    std::size_t maximumNameBytes) {
        const auto directory = NormalizeAbsolute(WorkspaceNativePath(directoryPath));
        const auto root = ProjectLayout::AssetRoot(ProjectRoot());
        if (name.size() > maximumNameBytes || !IsPortableEntryName(name) || !IsContentBrowserDirectoryTargetAllowed(root, directory)) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_name";
            return {};
        }
        const auto filename = std::string{name} + std::string{extension};
        if (DirectoryContainsPortableName(directory, filename) || DirectoryContainsPortableName(directory, filename + ".horo")) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.name_exists";
            return {};
        }
        return directory / WorkspaceNativePath(filename);
    }

    /** @copydoc EditorWorkspaceController::CreateSequenceAsset */
    void EditorWorkspaceController::CreateSequenceAsset(std::string_view directory, std::string_view name) {
        using namespace Cinematic;
        auto &error = m_viewModel->contentBrowserOperationError;
        if (!m_mutableAssetRegistry || !m_mutations || !m_durableFiles) {
            error = "workspace.content_browser.operation.unavailable";
            return;
        }
        const auto destination =
            PrepareAuthoredAssetDestination(directory, name, SequenceDocumentExtension, SequenceSchemaHardLimits::NameBytes);
        if (!destination)
            return;
        constexpr std::string_view failed = "workspace.sequence.create_failed";
        error = failed;
        const auto asset = GenerateRandomAssetId(m_mutableAssetRegistry->Snapshot());
        const auto batch = PrepareSequencePublication(ProjectRoot(), *destination, asset,
                                                      {.name = std::string(name), .durationFrames = 240, .frameRate = {24, 1}});
        if (batch.HasError())
            return;
        Application::ProjectAssetImportCommitter writer{*m_mutations, *m_durableFiles, m_mutableAssetRegistry};
        const auto written = writer.CommitAuthored(batch.Value());
        if (FinishAuthoredAssetPublication(writer.LastReceipt(), written, failed)) {
            error.clear();
            OpenSourceFile({.path = *destination, .origin = SourceOpenOrigin::Command, .mode = SourceOpenMode::EmbeddedOnly});
        }
    }

    /** @copydoc EditorWorkspaceController::CreateContentBrowserEnvironmentQuery */
    void EditorWorkspaceController::CreateContentBrowserEnvironmentQuery(const EnvironmentQueryCreationRequest &request) {
        auto &error = m_viewModel->contentBrowserOperationError;
        error.clear();
        if (!m_viewModel->Ai().environmentQueryCreationAvailable) {
            error = "workspace.environment_query.descriptors_unavailable";
            return;
        }
        const auto destination = PrepareAuthoredAssetDestination(request.directory, request.name, AI::EnvironmentQuerySourceExtension,
                                                                 AI::EnvironmentQuerySchemaLimits::DisplayNameBytes);
        if (destination)
            PublishInitialEnvironmentQuery(*destination, request, GenerateRandomAssetId(m_mutableAssetRegistry->Snapshot()));
    }

    /** @copydoc EditorWorkspaceController::CreateContentBrowserBlackboard */
    void EditorWorkspaceController::CreateContentBrowserBlackboard(const BlackboardCreationRequest &request) {
        auto &error = m_viewModel->contentBrowserOperationError;
        error.clear();
        if (!m_viewModel->Ai().blackboardCreationAvailable) {
            error = "workspace.content_browser.operation.unavailable";
            return;
        }
        const auto destination = PrepareAuthoredAssetDestination(request.directory, request.name, AI::BlackboardSchemaSourceExtension,
                                                                 AI::BlackboardSchemaAuthoringRow::MaximumLabelBytes);
        if (destination)
            PublishInitialBlackboard(*destination, request, GenerateRandomAssetId(m_mutableAssetRegistry->Snapshot()));
    }

    /** @copydoc EditorWorkspaceController::CreateContentBrowserStateMachine */
    void EditorWorkspaceController::CreateContentBrowserStateMachine(const StateMachineCreationRequest &request) {
        auto &error = m_viewModel->contentBrowserOperationError;
        error.clear();
        if (!m_viewModel->Ai().blackboardCreationAvailable) {
            error = "workspace.content_browser.operation.unavailable";
            return;
        }
        const auto destination = PrepareAuthoredAssetDestination(request.directory, request.name, ".horo_sm",
                                                                 AI::BlackboardSchemaAuthoringRow::MaximumLabelBytes);
        if (destination)
            PublishInitialStateMachine(*destination, request, GenerateRandomAssetId(m_mutableAssetRegistry->Snapshot()));
    }

    /** @copydoc EditorWorkspaceController::CreateContentBrowserTaskDecision */
    void EditorWorkspaceController::CreateContentBrowserTaskDecision(const TaskDecisionCreationRequest &request) {
        auto &error = m_viewModel->contentBrowserOperationError;
        error.clear();
        if (!m_viewModel->Ai().blackboardCreationAvailable) {
            error = "workspace.content_browser.operation.unavailable";
            return;
        }
        if (request.family != AI::DecisionPlanKind::BehaviorTree && request.family != AI::DecisionPlanKind::Utility) {
            error = "workspace.decision_graph.create_failed";
            return;
        }
        const auto destination =
            PrepareAuthoredAssetDestination(request.directory, request.name,
                                            request.family == AI::DecisionPlanKind::Utility ? ".horo_utility" : ".horo_bt",
                                            AI::BlackboardSchemaAuthoringRow::MaximumLabelBytes);
        if (destination)
            PublishInitialTaskDecision(*destination, request, GenerateRandomAssetId(m_mutableAssetRegistry->Snapshot()));
    }

    /** @copydoc EditorWorkspaceController::FinishAuthoredAssetPublication */
    bool EditorWorkspaceController::FinishAuthoredAssetPublication(const Application::ProjectAssetImportReceipt &receipt,
                                                                   const Result<void> &outcome, std::string_view failureKey) {
        if (receipt.registryPublished) {
            m_assetRegistry = m_mutableAssetRegistry->Snapshot();
            m_viewModel->assetRegistryRevision = m_assetRegistry.Revision();
            if (m_collisionInventory)
                *m_collisionInventory = {};
            if (m_collisionSettings)
                static_cast<void>(m_collisionSettings->ObserveInventory({}));
            const auto directory = WorkspaceNativePath(m_viewModel->ContentBrowser().directory.absoluteCurrentPath);
            RebuildContentBrowserProjection(ProjectRoot(), directory);
        }
        if (outcome.HasValue())
            return true;
        m_viewModel->contentBrowserOperationError = receipt.status == Application::ProjectAssetImportStatus::ReconciliationRequired
                                                        ? "workspace.content_browser.operation.rollback_failed"
                                                        : failureKey;
        return false;
    }

    bool EditorWorkspaceController::CopyContentBrowserAssetTo(const std::filesystem::path &absoluteSource,
                                                              const std::filesystem::path &absoluteDestinationDirectory) {
        const auto plan = PrepareContentBrowserAssetTransfer(absoluteSource, absoluteDestinationDirectory, false);
        if (!plan.has_value())
            return false;

        const Assets::AssetId newId = GenerateRandomAssetId(m_assetRegistry);
        const auto *source = m_assetRegistry.Find(plan->assetId);
        if (source && source->type.Value() == AI::EnvironmentQuerySourceAssetType)
            return CopyEnvironmentQuerySource(*plan, newId);
        if (source && source->type.Value() == SequenceSourceType) {
            constexpr std::string_view failed = "workspace.content_browser.operation.copy_failed";
            m_viewModel->contentBrowserOperationError = failed;
            if (plan->companions.size() != 2 || std::ranges::find(plan->companions, plan->sourceSidecar) == plan->companions.end())
                return false;
            const auto original = ReadSequenceCopySource(*m_durableFiles, plan->source, plan->assetId);
            if (original.HasError())
                return false;
            const auto batch = PrepareSequencePublication(plan->projectRoot, plan->destination, newId, original.Value().Data());
            if (batch.HasError())
                return false;
            Application::ProjectAssetImportCommitter writer{*m_mutations, *m_durableFiles, m_mutableAssetRegistry};
            const auto written = writer.CommitAuthored(batch.Value());
            if (!FinishAuthoredAssetPublication(writer.LastReceipt(), written, failed))
                return false;
            m_viewModel->contentBrowserOperationError.clear();
            return true;
        }
        auto sidecar = ReadSidecarJson(plan->sourceSidecar);
        if (!sidecar.has_value() || !newId.IsValid()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.copy_failed";
            return false;
        }
        (*sidecar)["assetId"] = newId.ToString();

        if (auto lease = m_mutations->TryAcquire(ProjectMutationRequest{
                .projectRoot = ProjectRoot(),
                .owner = ProjectMutationOwner::Asset,
                .operationId = "content-browser-copy",
            });
            lease.HasError()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.busy";
            return false;
        } else {
            const std::vector<std::byte> sidecarBytes = JsonBytes(*sidecar);
            const std::optional<std::vector<std::filesystem::path>> created =
                CopyContentBrowserCompanions(plan->source, plan->sourceSidecar, plan->destination, plan->companions, sidecarBytes);
            return created.has_value() && PublishCopiedContentBrowserAsset(plan->projectRoot, plan->destination, newId, *created);
        }
    }

    std::optional<std::vector<std::filesystem::path>> EditorWorkspaceController::CopyContentBrowserCompanions(
        const std::filesystem::path &source, const std::filesystem::path &sourceSidecar, const std::filesystem::path &destination,
        const std::vector<std::filesystem::path> &companions, const std::span<const std::byte> sidecarBytes) {
        std::vector<std::filesystem::path> created;
        for (const std::filesystem::path &item : companions) {
            const std::filesystem::path target = CompanionDestination(item, source, destination);
            if (!PathDoesNotExist(target)) {
                const bool rollbackComplete = RemoveCreatedPaths(created);
                SetContentBrowserRollbackError(rollbackComplete, "workspace.content_browser.operation.name_exists");
                return std::nullopt;
            }
            if (const Result<void> copied =
                    item == sourceSidecar ? m_durableFiles->WriteDurable(target, sidecarBytes) : m_durableFiles->CopyDurable(item, target);
                copied.HasError()) {
                std::error_code cleanupError;
                std::filesystem::remove(target, cleanupError);
                const bool rollbackComplete = RemoveCreatedPaths(created);
                SetContentBrowserRollbackError(rollbackComplete, "workspace.content_browser.operation.copy_failed");
                return std::nullopt;
            }
            created.emplace_back(target);
        }
        if (m_durableFiles->SyncDirectory(destination.parent_path()).HasError()) {
            const bool rollbackComplete = RemoveCreatedPaths(created);
            SetContentBrowserRollbackError(rollbackComplete, "workspace.content_browser.operation.copy_failed");
            return std::nullopt;
        }
        return created;
    }

    bool EditorWorkspaceController::PublishCopiedContentBrowserAsset(const std::filesystem::path &projectRoot,
                                                                     const std::filesystem::path &destination,
                                                                     const Assets::AssetId copiedId,
                                                                     const std::vector<std::filesystem::path> &created) {
        const auto rollback = [this, &created, &projectRoot](const std::string_view failureKey) {
            return RollbackContentBrowserMutation(projectRoot, RemoveCreatedPaths(created), failureKey);
        };
        if (auto rebuilt = RebuildProjectAssetRegistry(projectRoot);
            rebuilt.HasError() || rebuilt.Value().status != Assets::AssetRegistryBuildStatus::Complete) {
            return rollback("workspace.content_browser.operation.registry_failed");
        }
        const Assets::AssetRegistrySnapshot rebuiltSnapshot = m_mutableAssetRegistry->Snapshot();
        const std::string destinationProjectPath = WorkspacePortablePathText(destination.lexically_relative(projectRoot));
        if (const Assets::AssetRecord *copiedRecord = rebuiltSnapshot.Find(copiedId);
            copiedRecord == nullptr || copiedRecord->sourcePath.String() != destinationProjectPath) {
            return rollback("workspace.content_browser.operation.registry_failed");
        }
        m_assetRegistry = rebuiltSnapshot;
        m_viewModel->assetRegistryRevision = m_assetRegistry.Revision();
        RebuildContentBrowserProjection(projectRoot, WorkspaceNativePath(m_viewModel->ContentBrowser().directory.absoluteCurrentPath));
        return true;
    }

    bool EditorWorkspaceController::RollbackContentBrowserMutation(const std::filesystem::path &projectRoot, const bool rollbackComplete,
                                                                   const std::string_view failureKey) {
        static_cast<void>(RebuildProjectAssetRegistry(projectRoot));
        SetContentBrowserRollbackError(rollbackComplete, failureKey);
        return false;
    }

    bool EditorWorkspaceController::MoveContentBrowserAssetTo(const std::filesystem::path &absoluteSource,
                                                              const std::filesystem::path &absoluteDestinationDirectory) {
        const auto plan = PrepareContentBrowserAssetTransfer(absoluteSource, absoluteDestinationDirectory, true);
        if (!plan.has_value())
            return false;

        if (auto lease = m_mutations->TryAcquire(ProjectMutationRequest{
                .projectRoot = ProjectRoot(),
                .owner = ProjectMutationOwner::Asset,
                .operationId = "content-browser-move",
            });
            lease.HasError()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.busy";
            return false;
        } else {
            const std::optional<ContentBrowserPathMoves> moved =
                MoveContentBrowserCompanions(plan->source, plan->destination, plan->companions,
                                             "workspace.content_browser.operation.move_failed");
            if (!moved.has_value())
                return false;
            return PublishMovedContentBrowserAsset(plan->projectRoot, plan->destination, plan->assetId, *moved);
        }
    }

    std::optional<EditorWorkspaceController::ContentBrowserPathMoves> EditorWorkspaceController::MoveContentBrowserCompanions(
        const std::filesystem::path &source, const std::filesystem::path &destination, const std::vector<std::filesystem::path> &companions,
        const std::string_view failureKey) {
        const auto entry = WorkspacePortablePathText(source.lexically_relative(NormalizeAbsolute(ProjectRoot())));
        if (PrefabAssetMutation::HasSourceOwner(entry, m_mutableAssetRegistry->Snapshot(), m_prefabDocuments)) {
            m_viewModel->contentBrowserOperationError = failureKey;
            return std::nullopt;
        }
        ContentBrowserPathMoves moved;
        moved.reserve(companions.size());
        for (const std::filesystem::path &item : companions) {
            const std::filesystem::path target = CompanionDestination(item, source, destination);
            if (!PathDoesNotExist(target)) {
                const bool rollbackComplete = RollbackPathMoves(moved);
                SetContentBrowserRollbackError(rollbackComplete, "workspace.content_browser.operation.name_exists");
                return std::nullopt;
            }
            if (const Result<void> renamed = m_durableFiles->AtomicReplace(item, target); renamed.HasError()) {
                const bool rollbackComplete = RollbackPathMoves(moved);
                SetContentBrowserRollbackError(rollbackComplete, failureKey);
                return std::nullopt;
            }
            moved.emplace_back(item, target);
        }
        const bool sourceSynced = m_durableFiles->SyncDirectory(source.parent_path()).HasValue();
        if (const bool destinationSynced =
                source.parent_path() == destination.parent_path() || m_durableFiles->SyncDirectory(destination.parent_path()).HasValue();
            !sourceSynced || !destinationSynced) {
            const bool rollbackComplete = RollbackPathMoves(moved);
            SetContentBrowserRollbackError(rollbackComplete, failureKey);
            return std::nullopt;
        }
        return moved;
    }

    bool EditorWorkspaceController::PublishMovedContentBrowserAsset(const std::filesystem::path &projectRoot,
                                                                    const std::filesystem::path &destination,
                                                                    const Assets::AssetId originalId,
                                                                    const ContentBrowserPathMoves &moved) {
        const auto rollback = [this, &moved, &projectRoot](const std::string_view failureKey) {
            return RollbackContentBrowserMutation(projectRoot, RollbackPathMoves(moved), failureKey);
        };
        if (auto rebuilt = RebuildProjectAssetRegistry(projectRoot);
            rebuilt.HasError() || rebuilt.Value().status != Assets::AssetRegistryBuildStatus::Complete) {
            return rollback("workspace.content_browser.operation.registry_failed");
        }
        const Assets::AssetRegistrySnapshot rebuiltSnapshot = m_mutableAssetRegistry->Snapshot();
        const std::string newProjectPath = WorkspacePortablePathText(destination.lexically_relative(projectRoot));
        if (const Assets::AssetRecord *movedRecord = rebuiltSnapshot.Find(originalId);
            movedRecord == nullptr || movedRecord->sourcePath.String() != newProjectPath) {
            return rollback("workspace.content_browser.operation.registry_failed");
        }
        m_assetRegistry = rebuiltSnapshot;
        m_viewModel->assetRegistryRevision = m_assetRegistry.Revision();
        RebuildContentBrowserProjection(projectRoot, WorkspaceNativePath(m_viewModel->ContentBrowser().directory.absoluteCurrentPath));
        return true;
    }

    void EditorWorkspaceController::ClearContentBrowserClipboard() noexcept {
        m_viewModel->ContentBrowser().clipboard = {};
    }

    void EditorWorkspaceController::SetContentBrowserRollbackError(const bool rollbackComplete, const std::string_view failureKey) {
        m_viewModel->contentBrowserOperationError = rollbackComplete ? failureKey : "workspace.content_browser.operation.rollback_failed";
    }

    void EditorWorkspaceController::ReimportContentBrowserAsset(const std::filesystem::path &absolutePath) {
        m_viewModel->contentBrowserOperationError.clear();
        const auto importers = CaptureProjectImporters();
        if (m_mutations == nullptr || m_durableFiles == nullptr || m_mutableAssetRegistry == nullptr || !importers) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.unavailable";
            return;
        }
        const std::filesystem::path target = NormalizeAbsolute(absolutePath);
        if (!IsDirectContentBrowserEntry(m_viewModel->ContentBrowser().directory, target)) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_target";
            return;
        }

        if (auto lease = m_mutations->TryAcquire(ProjectMutationRequest{
                .projectRoot = ProjectRoot(),
                .owner = ProjectMutationOwner::Asset,
                .operationId = "content-browser-reimport",
            });
            lease.HasError()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.busy";
            return;
        } else {
            if (auto reimported = Assets::ReimportProjectAsset(
                    Assets::AssetReimportRequest{
                        .absoluteProjectRoot = NormalizeAbsolute(ProjectRoot()),
                        .absoluteAssetPath = target,
                        .importerCatalog = importers.get(),
                        .registry = m_mutableAssetRegistry,
                        .files = m_durableFiles,
                    },
                    CancellationToken{});
                reimported.HasError()) {
                LOG_ERROR("editor.content_browser", "Reimport failed for %s: %s", WorkspacePathText(target).c_str(),
                          reimported.ErrorValue().message.c_str());
                if (reimported.ErrorValue().code.Value() == "asset.import.no_importer")
                    m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.reimport_importer_missing";
                else if (reimported.ErrorValue().code.Value() == "asset.registry.source_missing")
                    m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.reimport_unavailable";
                else
                    m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.reimport_failed";
                return;
            }
            m_assetRegistry = m_mutableAssetRegistry->Snapshot();
            m_viewModel->assetRegistryRevision = m_assetRegistry.Revision();
            const auto directory = WorkspaceNativePath(m_viewModel->ContentBrowser().directory.absoluteCurrentPath);
            RebuildContentBrowserProjection(ProjectRoot(), directory);
        }
    }

    void EditorWorkspaceController::RevealContentBrowserEntry(const std::filesystem::path &absolutePath) {
        m_viewModel->contentBrowserOperationError.clear();
        const std::filesystem::path target = NormalizeAbsolute(absolutePath);
        const std::filesystem::path root = NormalizeAbsolute(WorkspaceNativePath(m_viewModel->ContentBrowser().directory.absoluteRootPath));
        std::error_code error;
        if (const auto status = std::filesystem::symlink_status(target, error);
            error || std::filesystem::is_symlink(status) ||
            (!std::filesystem::is_regular_file(status) && !std::filesystem::is_directory(status)) || !HasPathPrefix(root, target)) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_target";
            return;
        }
        if (!RevealInNativeFileManager(target)) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.reveal_unavailable";
        }
    }

}  // namespace Horo::Editor
