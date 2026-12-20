#include "../../docking/WorkspacePathText.h"
#include "ContentBrowserModel.h"
#include "EditorWorkspaceContentBrowserPreview.h"
#include "Horo/AI/DecisionPlanCodec.h"
#include "Horo/AI/EnvironmentQuerySourceCodec.h"
#include "Horo/Assets/AssetCook.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Assets/AssetReimport.h"
#include "Horo/Editor/ProjectIntegrityValidatorService.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Foundation/PathUtils.h"
#include "Horo/Gameplay/GameplayErrors.h"
#include "editor/menu/EditorMenuPlatform.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/ai/WorkspaceAiPresentation.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionTaskPaletteTypes.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserWorkspacePresentation.h"
#include "editor/screens/workspace/assets/browser/EditorWorkspaceControllerContentBrowserInternal.h"
#include "editor/screens/workspace/gameplay/GameplayBehaviorRequestValidation.h"
#include "editor/screens/workspace/prefab/assets/PrefabApplyTransaction.h"
#include "editor/screens/workspace/prefab/assets/PrefabAssetPreview.h"
#include "editor/screens/workspace/prefab/workspace/EditorWorkspacePrefabHierarchyState.h"
#include "editor/screens/workspace/scene/EditorWorkspaceSceneDocumentState.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Horo::Editor {
    namespace {
        /** @brief Independent registries can reuse revision numbers. Unpublished snapshots carry no source authority. */
        bool IsDisplayedPublication(const Assets::AssetRegistrySnapshot &incoming, const Assets::AssetRegistrySnapshot &current,
                                    const Assets::AssetRegistryRevision displayed) noexcept {
            if (incoming.Revision() != displayed)
                return false;
            return incoming.SharesPublication(current) || (incoming.Revision().value == 0 && current.Revision().value == 0);
        }

        /** @brief Finds the registered preview provider for one projected asset. */
        [[nodiscard]] const Assets::AssetImporterContribution *ResolvePreviewContribution(
            const ContentBrowserEntry &entry, const Assets::AssetImporterCatalogSnapshot &catalog) {
            if (!entry.importerContributionId.empty()) {
                if (const auto *contribution = catalog.FindById(entry.importerContributionId); contribution != nullptr)
                    return contribution;
            }
            const auto assetType = Assets::AssetTypeId::Parse(entry.assetType);
            return assetType.HasValue() ? catalog.FindPreviewContribution(assetType.Value()) : nullptr;
        }

        /** @brief Copies the exact provider lease into a bounded thumbnail request. */
        [[nodiscard]] std::optional<Assets::AssetPreviewRequest> BuildPreviewRequest(const ContentBrowserEntry &entry,
                                                                                     const Assets::AssetImporterCatalogSnapshot &catalog) {
            if (entry.kind != ContentBrowserEntryKind::Asset || entry.assetType.empty())
                return std::nullopt;
            const Assets::AssetImporterContribution *contribution = ResolvePreviewContribution(entry, catalog);
            if (contribution == nullptr || contribution->previewProvider == nullptr)
                return std::nullopt;
            auto assetType = Assets::AssetTypeId::Parse(entry.assetType);
            if (assetType.HasError())
                return std::nullopt;
            return Assets::AssetPreviewRequest{
                .contributionId = contribution->contributionId,
                .moduleId = contribution->moduleId,
                .moduleVersion = contribution->moduleVersion,
                .providerVersion = contribution->version,
                .absoluteAssetPath = WorkspaceNativePath(entry.absolutePath),
                .assetType = std::move(assetType).Value(),
                .width = 128,
                .height = 128,
                .provider = contribution->previewProvider,
            };
        }
    }  // namespace

    /** @copydoc EditorWorkspaceController::CaptureProjectImporters */
    std::shared_ptr<const Assets::AssetImporterCatalogSnapshot> EditorWorkspaceController::CaptureProjectImporters() const {
        if (m_acquireImporters) {
            auto acquired = m_acquireImporters(ProjectRoot());
            return acquired.HasValue() ? std::move(acquired).Value() : nullptr;
        }
        // Standalone workspace fixtures borrow the host catalog for this operation.
        return {std::shared_ptr<const Assets::AssetImporterCatalogSnapshot>{}, m_importerCatalog};
    }

    void EditorWorkspaceController::RebuildContentBrowserProjection(const std::filesystem::path &projectRoot,
                                                                    const std::filesystem::path &requestedDirectory) {
        RefreshPhysicsMaterials();
        RefreshRecentAiAssets();
        const auto importers = CaptureProjectImporters();
        m_viewModel->ContentBrowser().directory =
            BuildContentBrowserDirectory(projectRoot, requestedDirectory, m_assetRegistry, importers.get());
        auto &schemas = m_viewModel->Ai().decisionSchemaChoices;
        schemas.clear();
        for (const auto &record : m_assetRegistry.Records()) {
            if (record.type.Value() != AI::BlackboardSchemaAssetType)
                continue;
            if (schemas.size() == AI::DecisionAssetValidationHardLimits::Schemas) {
                schemas.clear();
                break;
            }
            schemas.push_back({record.id, std::string{record.sourcePath.String()}});
        }
        std::ranges::sort(schemas, {}, &DecisionSchemaChoice::path);
        auto &subtrees = m_viewModel->Ai().behaviorTreeSubtreeChoices;
        subtrees.clear();
        for (const auto &record : m_assetRegistry.Records()) {
            if (record.type.Value() != AI::DecisionAssetType(AI::DecisionPlanKind::BehaviorTree))
                continue;
            if (subtrees.size() == Assets::AssetCookLimits{}.maximumAssets) {
                subtrees.clear();
                break;
            }
            subtrees.push_back({record.id, std::string{record.sourcePath.String()}});
        }
        std::ranges::sort(subtrees, {}, &DecisionSchemaChoice::path);
        auto &queries = m_viewModel->Ai().behaviorTreeQueryChoices;
        queries.clear();
        for (const auto &record : m_assetRegistry.Records()) {
            if (record.type.Value() != AI::EnvironmentQuerySourceAssetType)
                continue;
            if (queries.size() == Assets::AssetCookLimits{}.maximumAssets) {
                queries.clear();
                break;
            }
            queries.push_back({record.id, std::string{record.sourcePath.String()}});
        }
        std::ranges::sort(queries, {}, &DecisionSchemaChoice::path);
        ScheduleContentBrowserPreviews();
    }

    void EditorWorkspaceController::ScheduleContentBrowserPreviews() {
        m_contentBrowserPreviewSchemaRevision = m_navigationPrefabSchemas ? m_navigationPrefabSchemas->Revision() : Sha256Digest{};
        for (const PendingContentBrowserPreview &pending : m_pendingContentBrowserPreviews)
            if (pending.handle.has_value())
                static_cast<void>(pending.handle->RequestCancel());
        m_pendingContentBrowserPreviews.clear();
        for (auto &entry : m_viewModel->ContentBrowser().directory.entries) {
            entry.previewImage = {};
            entry.previewState = ContentBrowserPreviewState::Unrequested;
            entry.previewError.reset();
        }
        ++m_contentBrowserPreviewGeneration;
        m_contentBrowserNextPreviewEntry = 0;
        AdmitContentBrowserPreviews();
    }

    /** @copydoc EditorWorkspaceController::AdmitContentBrowserPreviews */
    void EditorWorkspaceController::AdmitContentBrowserPreviews() {
        constexpr std::size_t MaximumPending = 32;
        if (m_assetPreviews == nullptr || m_pendingContentBrowserPreviews.size() >= MaximumPending)
            return;
        auto &entries = m_viewModel->ContentBrowser().directory.entries;
        if (m_contentBrowserNextPreviewEntry >= entries.size())
            return;
        const auto importers = CaptureProjectImporters();
        while (m_pendingContentBrowserPreviews.size() < MaximumPending && m_contentBrowserNextPreviewEntry < entries.size()) {
            auto &entry = entries[m_contentBrowserNextPreviewEntry++];
            std::optional<Assets::AssetPreviewRequest> request;
            if (entry.IsPrefab()) {
                // Project source capture takes an exclusive cooperative lease; serialize prefab work within this owner.
                if (std::ranges::any_of(m_pendingContentBrowserPreviews, [](const auto &pending) {
                    return pending.request.assetType.Value() == "core.prefab";
                })) {
                    --m_contentBrowserNextPreviewEntry;
                    break;
                }
                auto asset = Assets::AssetId::Parse(entry.assetId);
                if (asset.HasError())
                    continue;
                const auto limits = PrefabLimits();
                if (limits.HasError()) {
                    entry.previewError = limits.ErrorValue();
                    entry.previewState = ContentBrowserPreviewState::Unavailable;
                    continue;
                }
                request = Assets::AssetPreviewRequest{
                    .contributionId = "core.prefab.thumbnail",
                    .moduleId = "horo.editor",
                    .moduleVersion = std::to_string(m_assetRegistry.Revision().value),
                    // A fresh directory publication invalidates nested-source cache entries even when identity metadata is unchanged.
                    .providerVersion = std::to_string(m_contentBrowserPreviewGeneration),
                    .absoluteAssetPath = WorkspaceNativePath(entry.absolutePath),
                    .assetType = *entry.registeredType,
                    .provider =
                        CreatePrefabAssetPreviewProvider(m_assetRegistry, asset.Value(), m_prefabHierarchy->sourceCapture, &limits.Value(),
                                                         [values =
                                                              PrefabAssetPreviewValues{.schemas = m_navigationPrefabSchemas,
                                                                                       .publication = m_contentBrowserPreviewGeneration}](
                                                             const CancellationToken &) {
                    return Result<PrefabAssetPreviewValues>::Success(values);
                }),
                    .requiresRevision = true,
                };
            } else if (importers)
                request = BuildPreviewRequest(entry, *importers);
            if (!request)
                continue;
            auto submitted = m_assetPreviews->Submit(*request);
            if (submitted.HasError() && submitted.ErrorValue().code.Value() != "asset.preview.queue_full") {
                entry.previewState = ContentBrowserPreviewState::Unavailable;
                entry.previewError = submitted.ErrorValue();
                continue;
            }
            entry.previewState = ContentBrowserPreviewState::Queued;
            m_pendingContentBrowserPreviews.push_back(PendingContentBrowserPreview{
                .absolutePath = entry.absolutePath,
                .generation = m_contentBrowserPreviewGeneration,
                .request = std::move(*request),
                .handle = submitted.HasValue() ? std::optional{std::move(submitted).Value()} : std::nullopt,
            });
        }
    }

    void EditorWorkspaceController::PollContentBrowserPreviews() {
        if (const auto currentSchema = m_navigationPrefabSchemas ? m_navigationPrefabSchemas->Revision() : Sha256Digest{};
            m_contentBrowserPreviewSchemaRevision != currentSchema) {
            ScheduleContentBrowserPreviews();
            return;
        }
        std::erase_if(m_pendingContentBrowserPreviews, [this](PendingContentBrowserPreview &pending) {
            return PollContentBrowserPreview(pending);
        });
        AdmitContentBrowserPreviews();
    }

    bool EditorWorkspaceController::PollContentBrowserPreview(PendingContentBrowserPreview &pending) {
        if (!pending.handle.has_value()) {
            auto submitted = m_assetPreviews->Submit(pending.request);
            if (submitted.HasError()) {
                if (submitted.ErrorValue().code.Value() == "asset.preview.queue_full")
                    return false;
                auto &entries = m_viewModel->ContentBrowser().directory.entries;
                if (const auto entry = std::ranges::find(entries, pending.absolutePath, &ContentBrowserEntry::absolutePath);
                    entry != entries.end() && pending.generation == m_contentBrowserPreviewGeneration) {
                    entry->previewState = ContentBrowserPreviewState::Unavailable;
                    entry->previewError = submitted.ErrorValue();
                }
                return true;
            }
            pending.handle = std::move(submitted).Value();
        }
        if (const Assets::AssetPreviewState state = pending.handle->State();
            state == Assets::AssetPreviewState::Queued || state == Assets::AssetPreviewState::Running)
            return false;
        auto &entries = m_viewModel->ContentBrowser().directory.entries;
        const auto entry = std::ranges::find(entries, pending.absolutePath, &ContentBrowserEntry::absolutePath);
        if (pending.generation != m_contentBrowserPreviewGeneration || entry == entries.end())
            return true;
        if (auto completed = pending.handle->TakeResult(); completed.HasValue()) {
            entry->previewImage = std::move(completed).Value().image;
            entry->previewState = ContentBrowserPreviewState::Ready;
            entry->previewError.reset();
        } else {
            entry->previewError = completed.ErrorValue();
            if (completed.ErrorValue().code.Value() == "project.migration.locked") {
                pending.handle.reset();
                return false;
            }
            entry->previewState = ContentBrowserPreviewState::Unavailable;
        }
        return true;
    }

    void EditorWorkspaceController::RefreshAssets(const Assets::AssetRegistrySnapshot &assetRegistry) {
        if (IsDisplayedPublication(assetRegistry, m_assetRegistry, m_viewModel->assetRegistryRevision))
            return;
        CancelAssetPlacementPreview();
        m_prefabHierarchy->sources.reset();
        m_assetRegistry = assetRegistry;
        m_viewModel->assetRegistryRevision = assetRegistry.Revision();
        m_contentBrowserRefreshPending = false;
        m_contentBrowserLoadingPresented = false;
        RebuildContentBrowserProjection(ProjectRoot(), WorkspaceNativePath(m_viewModel->ContentBrowser().directory.absoluteCurrentPath));
        ReconcileContentBrowserNavigation();
        RefreshPrefabHierarchy(SceneState().document.Snapshot());
        for (const auto &entry : m_prefabDocuments) {
            if (const auto inspected = PrefabApplyTransaction::InspectSource(*entry); inspected.HasError())
                m_viewModel->prefabDocumentError = inspected.ErrorValue();
            entry->ReleaseStage();
        }
        m_prefabStageAttemptRevision = 0;
        RefreshPrefabDocuments();
    }

    /** @copydoc EditorWorkspaceController::RevealRecordedAsset */
    std::optional<std::string> EditorWorkspaceController::RevealRecordedAsset(const Assets::AssetId id) {
        const auto *record = m_assetRegistry.Find(id);
        if (!record || record->type.Value() != "core.audio")
            return std::nullopt;
        const auto path = ProjectRoot() / WorkspaceNativePath(record->sourcePath.String());
        NavigateContentBrowser(path.parent_path(), true);
        const auto &entries = m_viewModel->ContentBrowser().directory.entries;
        const auto identity = id.ToString();
        if (const auto found = std::ranges::find(entries, identity, &ContentBrowserEntry::assetId);
            found != entries.end() && found->registered)
            return found->absolutePath;
        return std::nullopt;
    }

    void EditorWorkspaceController::UpdateContentBrowser() {
        PollContentBrowserPreviews();
        if (!m_contentBrowserRefreshPending)
            return;
        if (!m_contentBrowserLoadingPresented) {
            m_contentBrowserLoadingPresented = true;
            return;
        }

        m_contentBrowserRefreshPending = false;
        m_contentBrowserLoadingPresented = false;
        RefreshContentBrowserAfterMutation();
    }

    void EditorWorkspaceController::RefreshContentBrowserAfterMutation() {
        m_contentBrowserRefreshPending = false;
        m_contentBrowserLoadingPresented = false;
        if (m_mutableAssetRegistry != nullptr) {
            if (auto rebuilt = RebuildProjectAssetRegistry(ProjectRoot());
                rebuilt.HasError() || rebuilt.Value().status == Assets::AssetRegistryBuildStatus::Failed) {
                m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.registry_failed";
                const auto directory = WorkspaceNativePath(m_viewModel->ContentBrowser().directory.absoluteCurrentPath);
                RebuildContentBrowserProjection(ProjectRoot(), directory);
                ReconcileContentBrowserNavigation();
                return;
            }
            m_assetRegistry = m_mutableAssetRegistry->Snapshot();
            m_viewModel->assetRegistryRevision = m_assetRegistry.Revision();
        }
        RebuildContentBrowserProjection(ProjectRoot(), WorkspaceNativePath(m_viewModel->ContentBrowser().directory.absoluteCurrentPath));
        ReconcileContentBrowserNavigation();
    }

    void EditorWorkspaceController::RequestContentBrowserRefresh() {
        if (m_contentBrowserRefreshPending)
            return;
        m_contentBrowserRefreshPending = true;
        m_contentBrowserLoadingPresented = false;
        m_viewModel->ContentBrowser().directory.loadState = ContentBrowserLoadState::Loading;
        m_viewModel->contentBrowserOperationError.clear();
    }

    void EditorWorkspaceController::ReconcileContentBrowserNavigation() {
        auto &browser = m_viewModel->ContentBrowser();
        const std::filesystem::path root = NormalizeAbsolute(ProjectRoot());
        const std::filesystem::path current = NormalizeAbsolute(WorkspaceNativePath(browser.directory.absoluteCurrentPath));
        const auto isValidHistoryEntry = [&root, &current](const std::filesystem::path &entry) {
            const std::filesystem::path normalized = NormalizeAbsolute(entry);
            return !normalized.empty() && normalized != current && IsProjectContentBrowserDirectoryTargetAllowed(root, normalized);
        };
        std::erase_if(m_contentBrowserBackHistory, [&isValidHistoryEntry](const std::filesystem::path &entry) {
            return !isValidHistoryEntry(entry);
        });
        std::erase_if(m_contentBrowserForwardHistory, [&isValidHistoryEntry](const std::filesystem::path &entry) {
            return !isValidHistoryEntry(entry);
        });
        browser.canNavigateBack = !m_contentBrowserBackHistory.empty();
        browser.canNavigateForward = !m_contentBrowserForwardHistory.empty();
    }

    void EditorWorkspaceController::NavigateContentBrowser(const std::filesystem::path &absoluteDirectory, const bool recordHistory) {
        const std::filesystem::path root = NormalizeAbsolute(ProjectRoot());
        const std::filesystem::path destination = NormalizeAbsolute(absoluteDirectory);
        if (!IsProjectContentBrowserDirectoryTargetAllowed(root, destination)) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_target";
            return;
        }

        auto &browser = m_viewModel->ContentBrowser();
        const std::filesystem::path current = NormalizeAbsolute(WorkspaceNativePath(browser.directory.absoluteCurrentPath));
        if (destination == current)
            return;

        m_contentBrowserRefreshPending = false;
        m_contentBrowserLoadingPresented = false;
        if (recordHistory && !current.empty()) {
            m_contentBrowserBackHistory.push_back(current);
            m_contentBrowserForwardHistory.clear();
        }
        RebuildContentBrowserProjection(ProjectRoot(), destination);
        m_viewModel->contentBrowserOperationError.clear();
        browser.canNavigateBack = !m_contentBrowserBackHistory.empty();
        browser.canNavigateForward = !m_contentBrowserForwardHistory.empty();
    }

    void EditorWorkspaceController::NavigateContentBrowserBack() {
        if (m_contentBrowserBackHistory.empty())
            return;
        auto &browser = m_viewModel->ContentBrowser();
        const std::filesystem::path current = NormalizeAbsolute(WorkspaceNativePath(browser.directory.absoluteCurrentPath));
        while (!m_contentBrowserBackHistory.empty()) {
            const std::filesystem::path destination = m_contentBrowserBackHistory.back();
            m_contentBrowserBackHistory.pop_back();
            if (!IsProjectContentBrowserDirectoryTargetAllowed(ProjectRoot(), destination)) {
                continue;
            }
            if (!current.empty())
                m_contentBrowserForwardHistory.push_back(current);
            NavigateContentBrowser(destination, false);
            break;
        }
        browser.canNavigateBack = !m_contentBrowserBackHistory.empty();
        browser.canNavigateForward = !m_contentBrowserForwardHistory.empty();
    }

    void EditorWorkspaceController::NavigateContentBrowserForward() {
        if (m_contentBrowserForwardHistory.empty())
            return;
        auto &browser = m_viewModel->ContentBrowser();
        const std::filesystem::path current = NormalizeAbsolute(WorkspaceNativePath(browser.directory.absoluteCurrentPath));
        while (!m_contentBrowserForwardHistory.empty()) {
            const std::filesystem::path destination = m_contentBrowserForwardHistory.back();
            m_contentBrowserForwardHistory.pop_back();
            if (!IsProjectContentBrowserDirectoryTargetAllowed(ProjectRoot(), destination)) {
                continue;
            }
            if (!current.empty())
                m_contentBrowserBackHistory.push_back(current);
            NavigateContentBrowser(destination, false);
            break;
        }
        browser.canNavigateBack = !m_contentBrowserBackHistory.empty();
        browser.canNavigateForward = !m_contentBrowserForwardHistory.empty();
    }

    void EditorWorkspaceController::NavigateContentBrowserUp() {
        const auto &directory = m_viewModel->ContentBrowser().directory;
        const std::filesystem::path root = NormalizeAbsolute(WorkspaceNativePath(directory.absoluteRootPath));
        const std::filesystem::path current = NormalizeAbsolute(WorkspaceNativePath(directory.absoluteCurrentPath));
        if (!root.empty() && current != root)
            NavigateContentBrowser(current.parent_path(), true);
    }

    void EditorWorkspaceController::DuplicateContentBrowserAsset(const std::filesystem::path &absolutePath) {
        m_viewModel->contentBrowserOperationError.clear();
        static_cast<void>(CopyContentBrowserAssetTo(NormalizeAbsolute(absolutePath), NormalizeAbsolute(absolutePath).parent_path()));
    }

    void EditorWorkspaceController::SetContentBrowserClipboard(const std::filesystem::path &absolutePath,
                                                               const ContentBrowserClipboardMode mode) {
        m_viewModel->contentBrowserOperationError.clear();
        const std::filesystem::path source = NormalizeAbsolute(absolutePath);
        std::error_code error;
        auto &browser = m_viewModel->ContentBrowser();
        if (const auto status = std::filesystem::symlink_status(source, error);
            !IsDirectContentBrowserEntry(browser.directory, source) || error || !std::filesystem::is_regular_file(status)) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_target";
            return;
        }
        browser.clipboard = {
            .mode = mode,
            .absoluteSourcePath = WorkspacePathText(source),
        };
    }

    void EditorWorkspaceController::PasteContentBrowserAsset(const std::filesystem::path &absoluteDirectory) {
        using enum ContentBrowserClipboardMode;
        m_viewModel->contentBrowserOperationError.clear();
        const ContentBrowserClipboardState clipboard = m_viewModel->ContentBrowser().clipboard;
        if (clipboard.mode == None || clipboard.absoluteSourcePath.empty()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.clipboard_empty";
            return;
        }

        const std::filesystem::path source = NormalizeAbsolute(WorkspaceNativePath(clipboard.absoluteSourcePath));
        const std::filesystem::path destination = NormalizeAbsolute(absoluteDirectory);
        bool succeeded{};
        if (clipboard.mode == Copy)
            succeeded = CopyContentBrowserAssetTo(source, destination);
        else
            succeeded = MoveContentBrowserAssetTo(source, destination);
        if (succeeded && clipboard.mode == Move)
            ClearContentBrowserClipboard();
    }

    void EditorWorkspaceController::TransferContentBrowserAsset(const ContentBrowserAssetTransferRequest &request) {
        m_viewModel->contentBrowserOperationError.clear();
        if (!std::filesystem::path{request.absoluteSourcePath}.is_absolute() ||
            !std::filesystem::path{request.absoluteDestinationDirectory}.is_absolute()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_target";
            return;
        }
        const std::filesystem::path source = NormalizeAbsolute(WorkspaceNativePath(request.absoluteSourcePath));
        const std::filesystem::path destination = NormalizeAbsolute(WorkspaceNativePath(request.absoluteDestinationDirectory));
        if (request.mode == ContentBrowserTransferMode::Copy)
            static_cast<void>(CopyContentBrowserAssetTo(source, destination));
        else
            static_cast<void>(MoveContentBrowserAssetTo(source, destination));
    }

    void EditorWorkspaceController::CreateContentBrowserFolder(const std::filesystem::path &absoluteDirectory,
                                                               const std::string_view name) {
        LOG_INFO("editor.asset_actions", "Create folder requested: directory='%s' name='%s'", WorkspacePathText(absoluteDirectory).c_str(),
                 std::string{name}.c_str());
        m_viewModel->contentBrowserOperationError.clear();
        if (m_mutations == nullptr || m_durableFiles == nullptr) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.unavailable";
            return;
        }
        const std::filesystem::path directory = NormalizeAbsolute(absoluteDirectory);
        if (!IsPortableEntryName(name)) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_name";
            return;
        }
        const std::filesystem::path requestedName = WorkspaceNativePath(name);
        const auto root = WorkspaceNativePath(m_viewModel->ContentBrowser().directory.absoluteRootPath);
        if (!IsContentBrowserDirectoryTargetAllowed(root, directory) || requestedName != requestedName.filename()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_name";
            return;
        }
        if (DirectoryContainsPortableName(directory, name)) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.name_exists";
            return;
        }

        if (auto lease = m_mutations->TryAcquire(ProjectMutationRequest{
                .projectRoot = ProjectRoot(),
                .owner = ProjectMutationOwner::Asset,
                .operationId = "content-browser-create-folder",
            });
            lease.HasError()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.busy";
            return;
        } else {
            if (std::error_code error; !std::filesystem::create_directory(directory / requestedName, error) || error) {
                LOG_ERROR("editor.asset_actions", "Create folder failed: path='%s' error='%s'",
                          WorkspacePathText(directory / requestedName).c_str(), error.message().c_str());
                m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.create_folder_failed";
                return;
            }
            static_cast<void>(m_durableFiles->SyncDirectory(directory));
            LOG_INFO("editor.asset_actions", "Create folder completed: path='%s'", WorkspacePathText(directory / requestedName).c_str());
            RefreshContentBrowserAfterMutation();
        }
    }

}  // namespace Horo::Editor
