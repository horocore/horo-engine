#include "../../../docking/WorkspacePathText.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Assets/AssetSourcePublication.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Editor/SourceEditingPlan.h"
#include "Horo/Editor/SourceFileOpenService.h"
#include "Horo/Editor/UiCanvasDocument.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "Horo/Foundation/PathUtils.h"
#include "Horo/Foundation/Utf8.h"
#include "editor/language/LanguageResult.h"
#include "editor/menu/EditorMenuPlatform.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/ai/AiAssetPresentation.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserWorkspacePresentation.h"
#include "editor/screens/workspace/assets/browser/EditorWorkspaceControllerContentBrowserInternal.h"
#include "editor/screens/workspace/docking/BuildDiagnosticNavigation.h"
#include "editor/screens/workspace/prefab/assets/PrefabAssetMutation.h"
#include "editor/screens/workspace/scene/EditorWorkspaceSceneDocumentState.h"
#include "editor/screens/workspace/source/SourceWorkspacePresentation.h"
#include "editor/screens/workspace/ui_canvas/UiCanvasWorkspaceDocument.h"
#include "editor/screens/workspace/world/WorldWorkspacePresentation.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <system_error>
#include <utility>

namespace Horo::Editor {

    namespace {
        /** @brief Resolves a diagnostic point against the exact embedded buffer, including unsaved edits. */
        std::shared_ptr<const Language::LanguageSourceFocus> DiagnosticFocus(const SourceDocumentSnapshot &source, std::uint32_t line,
                                                                             std::uint32_t column) {
            const auto view = NavigateSourceLine(source, line, column == 0 ? 1 : column);
            if (!view)
                return {};
            return std::make_shared<const Language::LanguageSourceFocus>(
                Language::LanguageSourceFocus{source, {view->anchor, view->caret}});
        }
    }  // namespace

    /** @copydoc EditorWorkspaceController::OpenEmbeddedUiCanvasSource */
    void EditorWorkspaceController::OpenEmbeddedUiCanvasSource(const SourceOpenResult &result) {
        const DocumentOpenResult &document = *result.document;
        const bool hasSession = std::ranges::any_of(m_uiCanvasDocuments, [&](const UiCanvasDocument &session) {
            return session.Identity().instance == document.identity.instance;
        });
        bool addedSession = false;
        if (!hasSession) {
            Result<UiCanvasDocument> loaded = UiCanvasDocument::Open(document.identity, result.location.absolutePath);
            if (loaded.HasError()) {
                if (document.disposition == DocumentOpenDisposition::Opened)
                    static_cast<void>(m_documentRegistry.Close(document.identity.instance));
                m_viewModel->contentBrowserOperationError = "workspace.source_open.unavailable";
                return;
            }
            m_uiCanvasDocuments.push_back(std::move(loaded).Value());
            addedSession = true;
        }
        const Result<DocumentOpenResult> workspaceDocument = m_workspacePanelHost->OpenDocument(document.identity.key);
        if (workspaceDocument.HasError()) {
            if (document.disposition == DocumentOpenDisposition::Opened)
                static_cast<void>(m_documentRegistry.Close(document.identity.instance));
            if (addedSession)
                m_uiCanvasDocuments.pop_back();
            m_viewModel->contentBrowserOperationError = "workspace.source_open.unavailable";
            return;
        }
        if (addedSession) {
            RefreshUiCanvasProjection();
            const auto view = std::ranges::find(m_viewModel->uiCanvasDocuments, document.identity, &UiCanvasWorkspaceDocument::identity);
            if (view != m_viewModel->uiCanvasDocuments.end())
                InspectUiCanvasRecovery(m_uiCanvasDocuments.back(), *view);
        }
    }

    void EditorWorkspaceController::OpenSourceFile(const SourceOpenRequest &request) {
        m_viewModel->contentBrowserOperationError.clear();
        try {
            const auto text = WorkspacePathText(request.path);
            if (!IsValidUtf8ScalarSequence(text) || text.find('\0') != std::string::npos) {
                m_viewModel->contentBrowserOperationError = request.origin == SourceOpenOrigin::DiagnosticNavigation
                                                                ? "workspace.global_dock.build_output.source.invalid"
                                                                : "workspace.source_open.unsafe";
                return;
            }
        } catch (const std::system_error &) {
            m_viewModel->contentBrowserOperationError = request.origin == SourceOpenOrigin::DiagnosticNavigation
                                                            ? "workspace.global_dock.build_output.source.invalid"
                                                            : "workspace.source_open.unsafe";
            return;
        }
        if (TryOpenTerrainDocument(request))
            return;
        if (request.path.extension() == ".horoworld") {
            const auto relative = request.path.is_absolute() ? request.path.lexically_relative(ProjectRoot()) : request.path;
            const auto spelling = relative.generic_u8string();
            const std::string portable{spelling.begin(), spelling.end()};
            const auto opened = OpenWorldCompositionSourceFromBrowser(portable);
            if (opened.HasError()) {
                m_viewModel->World().documentError = opened.ErrorValue();
                m_viewModel->contentBrowserOperationError = "workspace.world.error";
            }
            return;
        }
        const Result<SourceOpenResult> opened = m_sourceOpenService->Open(request);
        if (opened.HasError()) {
            if (const std::string_view code = opened.ErrorValue().code.Value(); code == SourceOpenErrors::Missing.code.Value())
                m_viewModel->contentBrowserOperationError = "workspace.source_open.missing";
            else if (code == SourceOpenErrors::Unsupported.code.Value())
                m_viewModel->contentBrowserOperationError = "workspace.source_open.unsupported";
            else if (code == SourceOpenErrors::EditorUnavailable.code.Value())
                m_viewModel->contentBrowserOperationError = "workspace.source_open.unavailable";
            else if (request.origin == SourceOpenOrigin::DiagnosticNavigation)
                m_viewModel->contentBrowserOperationError = "workspace.global_dock.build_output.source.invalid";
            else
                m_viewModel->contentBrowserOperationError = "workspace.source_open.unsafe";
            return;
        }

        const SourceOpenResult &result = opened.Value();
        if (OpenEmbeddedAuthoredDocument(result)) {
            RememberRecentAiAsset(result);
            return;
        }
        bool navigated = false;
        if (m_sourceOpenNavigator) {
            navigated = m_sourceOpenNavigator(result);
        } else if (result.route == SourceOpenRoute::EmbeddedWorkspace && result.sourceSnapshot &&
                   request.origin != SourceOpenOrigin::DiagnosticNavigation) {
            navigated = true;
        } else {
            navigated = m_diagnosticSourceNavigator(DiagnosticSourceRequest{
                .absolutePath = result.location.absolutePath,
                .line = result.line,
                .column = result.column,
            });
        }
        if (navigated && result.route == SourceOpenRoute::EmbeddedWorkspace && result.sourceSnapshot) {
            navigated = m_workspacePanelHost->OpenDocument(result.document->identity.key).HasValue();
            if (navigated && result.origin == SourceOpenOrigin::DiagnosticNavigation && result.sourceSnapshot->IsCurrent())
                m_viewModel->Source().focus = DiagnosticFocus(*result.sourceSnapshot, result.line, result.column);
        }
        if (!navigated) {
            // SourceFileOpenService opens an identity before dispatching the validated
            // result. A rejected navigation must not leave an unpresented identity in
            // the workspace registry.
            if (result.document.has_value() && result.document->disposition == DocumentOpenDisposition::Opened)
                static_cast<void>(m_sourceOpenService->CloseDocument(result.document->identity.instance));
            m_viewModel->contentBrowserOperationError = "workspace.source_open.unavailable";
        }
    }

    /** @copydoc EditorWorkspaceController::RememberRecentAiAsset */
    void EditorWorkspaceController::RememberRecentAiAsset(const SourceOpenResult &result) {
        if (!m_viewModel->contentBrowserOperationError.empty() || !result.document ||
            m_viewModel->ActiveDocument() != result.document->identity.instance)
            return;
        const auto *record = m_assetRegistry.FindByPath(result.document->identity.key.source.Value());
        const auto *presentation = record ? FindAiAssetPresentation(record->type.Value()) : nullptr;
        if (!presentation || presentation->route != result.document->identity.key.kind)
            return;

        constexpr std::size_t MaximumRecentAiAssets = 12;
        auto &recent = m_viewModel->ContentBrowser().recentAiAssets;
        std::erase_if(recent, [&](const RecentAiAsset &entry) {
            return entry.asset == record->id;
        });
        if (recent.size() == MaximumRecentAiAssets)
            recent.pop_back();
        recent.insert(recent.begin(), {record->id, record->type, std::string{record->sourcePath.String()}});
    }

    /** @copydoc EditorWorkspaceController::RefreshRecentAiAssets */
    void EditorWorkspaceController::RefreshRecentAiAssets() {
        for (auto &entry : m_viewModel->ContentBrowser().recentAiAssets) {
            const auto *record = m_assetRegistry.Find(entry.asset);
            entry.available = record && record->type == entry.type;
            if (entry.available)
                entry.path = record->sourcePath.String();
        }
    }

    /** @copydoc EditorWorkspaceController::OpenRecentAiAsset */
    void EditorWorkspaceController::OpenRecentAiAsset(const Assets::AssetId asset) {
        if (m_mutableAssetRegistry)
            RefreshAssets(m_mutableAssetRegistry->Snapshot());
        m_viewModel->contentBrowserOperationError = "workspace.source_open.unavailable";
        const auto &recent = m_viewModel->ContentBrowser().recentAiAssets;
        const auto entry = std::ranges::find(recent, asset, &RecentAiAsset::asset);
        const auto *record = m_assetRegistry.Find(asset);
        if (entry == recent.end() || !record || record->type != entry->type)
            return;

        const auto &root = ProjectRoot();
        constexpr std::size_t MaximumIdentityBytes = 1024U * 1024U;
        const auto metadata =
            Assets::CaptureAssetSource(root, Foundation::Paths::Resolve(root, record->metadataPath), MaximumIdentityBytes);
        if (metadata.HasError() || !metadata.Value().identity.exists || metadata.Value().bytes.empty())
            return;
        const auto &bytes = metadata.Value().bytes;
        const auto identity =
            Assets::DecodeAssetIdentitySidecar(record->sourcePath.String(), {reinterpret_cast<const char *>(bytes.data()), bytes.size()});
        if (identity.HasError() || identity.Value().id != asset || identity.Value().type != record->type)
            return;

        OpenSourceFile({.path = Foundation::Paths::Resolve(root, record->sourcePath),
                        .origin = SourceOpenOrigin::Command,
                        .mode = SourceOpenMode::EmbeddedOnly});
    }

    void EditorWorkspaceController::OpenDiagnosticSource(const DiagnosticSourceRequest &source) {
        OpenSourceFile(SourceOpenRequest{
            .path = source.absolutePath,
            .origin = SourceOpenOrigin::DiagnosticNavigation,
            .mode = SourceOpenMode::AllowExternalFallback,
            .line = source.line,
            .column = source.column,
        });
    }

    void EditorWorkspaceController::RenameContentBrowserEntry(const std::filesystem::path &absolutePath, const std::string_view newName) {
        m_viewModel->contentBrowserOperationError.clear();
        if (m_mutations == nullptr || m_durableFiles == nullptr || m_mutableAssetRegistry == nullptr) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.unavailable";
            return;
        }

        const std::optional<ContentBrowserRenamePlan> plan = PrepareContentBrowserRename(absolutePath, newName);
        if (!plan.has_value())
            return;

        if (auto lease = m_mutations->TryAcquire(ProjectMutationRequest{
                .projectRoot = ProjectRoot(),
                .owner = ProjectMutationOwner::Asset,
                .operationId = "content-browser-rename",
            });
            lease.HasError()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.busy";
            return;
        } else {
            const std::optional<ContentBrowserPathMoves> moved =
                MoveContentBrowserCompanions(plan->source, plan->destination, plan->sources,
                                             "workspace.content_browser.operation.rename_failed");
            if (moved.has_value())
                static_cast<void>(PublishRenamedContentBrowserEntries(*moved));
        }
    }

    bool EditorWorkspaceController::ResolveContentBrowserRenameSources(ContentBrowserRenamePlan &plan) {
        const std::filesystem::path projectRoot = NormalizeAbsolute(ProjectRoot());
        const Assets::AssetRecord *record =
            m_assetRegistry.FindByPath(WorkspacePortablePathText(plan.source.lexically_relative(projectRoot)));
        const auto companions = ValidatedAssetCompanions(plan.source, record != nullptr);
        if (!companions.has_value()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.companion_invalid";
            return false;
        }
        plan.sources = *companions;
        if (const bool destinationsAvailable = std::ranges::all_of(plan.sources,
                                                                   [&](const std::filesystem::path &item) {
            const std::filesystem::path target = CompanionDestination(item, plan.source, plan.destination);
            return !DirectoryContainsPortableName(target.parent_path(), WorkspacePathText(target.filename()), item);
        });
            !destinationsAvailable) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.name_exists";
            return false;
        }
        return true;
    }

    std::optional<EditorWorkspaceController::ContentBrowserRenamePlan> EditorWorkspaceController::PrepareContentBrowserRename(
        const std::filesystem::path &absolutePath, const std::string_view newName) {
        if (!absolutePath.is_absolute()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_target";
            return std::nullopt;
        }
        ContentBrowserRenamePlan plan{.source = NormalizeAbsolute(absolutePath)};
        if (!IsPortableEntryName(newName)) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_name";
            return std::nullopt;
        }
        std::filesystem::path requestedName = WorkspaceNativePath(newName);
        if (!IsDirectContentBrowserEntry(m_viewModel->ContentBrowser().directory, plan.source) ||
            requestedName != requestedName.filename()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_name";
            return std::nullopt;
        }

        std::error_code error;
        const bool regularFile = std::filesystem::is_regular_file(plan.source, error);
        if (regularFile && requestedName.extension().empty())
            requestedName += plan.source.extension();
        if (regularFile && requestedName.extension() != plan.source.extension()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_name";
            return std::nullopt;
        }
        plan.destination = plan.source.parent_path() / requestedName;
        if (plan.destination == plan.source)
            return std::nullopt;
        if (DirectoryContainsPortableName(plan.source.parent_path(), WorkspacePathText(requestedName), plan.source)) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.name_exists";
            return std::nullopt;
        }

        const bool directory = std::filesystem::is_directory(plan.source, error);
        if (error) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_target";
            return std::nullopt;
        }
        if (directory) {
            plan.sources.push_back(plan.source);
            return plan;
        }

        if (!ResolveContentBrowserRenameSources(plan))
            return std::nullopt;
        return plan;
    }

    bool EditorWorkspaceController::PublishRenamedContentBrowserEntries(const ContentBrowserPathMoves &moved) {
        const std::filesystem::path projectRoot = NormalizeAbsolute(ProjectRoot());
        const auto rollback = [this, &moved, &projectRoot]() {
            const bool rollbackComplete = RollbackPathMoves(moved);
            static_cast<void>(RebuildProjectAssetRegistry(projectRoot));
            SetContentBrowserRollbackError(rollbackComplete, "workspace.content_browser.operation.registry_failed");
            return false;
        };
        if (auto rebuilt = RebuildProjectAssetRegistry(projectRoot);
            rebuilt.HasError() || rebuilt.Value().status != Assets::AssetRegistryBuildStatus::Complete) {
            return rollback();
        }
        const Assets::AssetRegistrySnapshot rebuiltSnapshot = m_mutableAssetRegistry->Snapshot();
        if (const bool registryPreserved = rebuiltSnapshot.Records().size() == m_assetRegistry.Records().size() &&
                                           std::ranges::all_of(m_assetRegistry.Records(),
                                                               [&rebuiltSnapshot](const Assets::AssetRecord &record) {
            return rebuiltSnapshot.Find(record.id) != nullptr;
        });
            !registryPreserved) {
            return rollback();
        }
        m_assetRegistry = rebuiltSnapshot;
        m_viewModel->assetRegistryRevision = m_assetRegistry.Revision();
        RebuildContentBrowserProjection(projectRoot, WorkspaceNativePath(m_viewModel->ContentBrowser().directory.absoluteCurrentPath));
        return true;
    }

    void EditorWorkspaceController::DeleteContentBrowserEntry(const std::filesystem::path &absolutePath) {
        m_viewModel->contentBrowserOperationError.clear();
        if (m_mutations == nullptr || m_durableFiles == nullptr || m_mutableAssetRegistry == nullptr) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.unavailable";
            return;
        }

        if (!std::filesystem::path{absolutePath}.is_absolute()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_target";
            return;
        }
        const std::filesystem::path source = NormalizeAbsolute(absolutePath);
        if (!IsDirectContentBrowserEntry(m_viewModel->ContentBrowser().directory, source)) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_target";
            return;
        }

        if (auto lease = m_mutations->TryAcquire(ProjectMutationRequest{
                .projectRoot = ProjectRoot(),
                .owner = ProjectMutationOwner::Asset,
                .operationId = "content-browser-delete",
            });
            lease.HasError()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.busy";
            return;
        } else {
            const std::optional<ContentBrowserDeletePlan> plan = PrepareContentBrowserDelete(source);
            if (!plan.has_value())
                return;
            const std::optional<std::filesystem::path> trashDirectory = CreateContentBrowserTrash(*plan);
            if (!trashDirectory.has_value())
                return;
            const std::optional<ContentBrowserPathMoves> moved = MoveContentBrowserEntriesToTrash(*plan, *trashDirectory);
            if (moved.has_value())
                static_cast<void>(PublishContentBrowserDeletion(*plan, *trashDirectory, *moved));
        }
    }

    std::optional<EditorWorkspaceController::ContentBrowserDeletePlan> EditorWorkspaceController::PrepareContentBrowserDelete(
        const std::filesystem::path &source) {
        std::error_code error;
        const bool directory = std::filesystem::is_directory(source, error);
        if (error) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.delete_failed";
            return std::nullopt;
        }
        ContentBrowserDeletePlan plan{.projectRoot = NormalizeAbsolute(ProjectRoot()), .source = source};
        const auto entry = WorkspacePortablePathText(source.lexically_relative(plan.projectRoot));
        // The browser may still display the previous path after another transaction moved a referenced source.
        const auto current = m_mutableAssetRegistry->Snapshot();
        if (PrefabAssetMutation::HasSourceOwner(entry, current, m_prefabDocuments) ||
            PrefabAssetMutation::HasLiveReference(entry, current, m_assetRegistry, SceneState().document.PrefabInstances(),
                                                  m_prefabDocuments)) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.delete_failed";
            return std::nullopt;
        }
        if (directory) {
            plan.sources.push_back(source);
            return plan;
        }

        plan.deletedAssetProjectPath = entry;
        const Assets::AssetRecord *record = m_assetRegistry.FindByPath(plan.deletedAssetProjectPath);
        if (record != nullptr)
            plan.deletedAssetId = record->id;
        const auto companions = ValidatedAssetCompanions(source, record != nullptr);
        if (!companions.has_value()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.companion_invalid";
            return std::nullopt;
        }
        plan.sources = *companions;
        return plan;
    }

    std::optional<std::filesystem::path> EditorWorkspaceController::CreateContentBrowserTrash(const ContentBrowserDeletePlan &plan) {
        std::error_code error;
        const auto stamp =
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        const std::filesystem::path trashRoot = plan.projectRoot / ".horo" / "local" / "trash";
        std::filesystem::create_directories(trashRoot, error);
        if (error) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.delete_failed";
            return std::nullopt;
        }
        const std::optional<std::filesystem::path> trashDirectory = CreateUniqueTrashDirectory(trashRoot, stamp);
        if (!trashDirectory.has_value()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.delete_failed";
            return std::nullopt;
        }

        nlohmann::json manifest{{"schemaVersion", 1},
                                {"originalAbsolutePath", WorkspacePathText(plan.source)},
                                {"deletedAtUnixMicroseconds", stamp},
                                {"entries", nlohmann::json::array()}};
        for (const std::filesystem::path &item : plan.sources) {
            manifest["entries"].push_back(
                {{"originalAbsolutePath", WorkspacePathText(item)}, {"trashFileName", WorkspacePathText(item.filename())}});
        }
        if (const std::optional<std::filesystem::path> manifestPath = SelectTrashManifestPath(*trashDirectory, plan.sources);
            !manifestPath.has_value() || m_durableFiles->WriteDurable(*manifestPath, JsonBytes(manifest)).HasError()) {
            std::filesystem::remove_all(*trashDirectory, error);
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.delete_failed";
            return std::nullopt;
        }
        return trashDirectory;
    }

    std::optional<EditorWorkspaceController::ContentBrowserPathMoves> EditorWorkspaceController::MoveContentBrowserEntriesToTrash(
        const ContentBrowserDeletePlan &plan, const std::filesystem::path &trashDirectory) {
        std::error_code error;
        ContentBrowserPathMoves moved;
        moved.reserve(plan.sources.size());
        for (const std::filesystem::path &item : plan.sources) {
            const std::filesystem::path target = trashDirectory / item.filename();
            if (!PathDoesNotExist(target)) {
                const bool rollbackComplete = RollbackPathMoves(moved);
                if (rollbackComplete)
                    std::filesystem::remove_all(trashDirectory, error);
                SetContentBrowserRollbackError(rollbackComplete, "workspace.content_browser.operation.delete_failed");
                return std::nullopt;
            }
            std::filesystem::rename(item, target, error);
            if (error) {
                const bool rollbackComplete = RollbackPathMoves(moved);
                if (rollbackComplete)
                    std::filesystem::remove_all(trashDirectory, error);
                SetContentBrowserRollbackError(rollbackComplete, "workspace.content_browser.operation.delete_failed");
                return std::nullopt;
            }
            moved.emplace_back(item, target);
        }
        if (m_durableFiles->SyncDirectory(plan.source.parent_path()).HasError() ||
            m_durableFiles->SyncDirectory(trashDirectory).HasError()) {
            const bool rollbackComplete = RollbackPathMoves(moved);
            if (rollbackComplete)
                std::filesystem::remove_all(trashDirectory, error);
            SetContentBrowserRollbackError(rollbackComplete, "workspace.content_browser.operation.delete_failed");
            return std::nullopt;
        }
        return moved;
    }

    bool EditorWorkspaceController::PublishContentBrowserDeletion(const ContentBrowserDeletePlan &plan,
                                                                  const std::filesystem::path &trashDirectory,
                                                                  const ContentBrowserPathMoves &moved) {
        const auto rollback = [this, &moved, &trashDirectory, &plan]() {
            const bool rollbackComplete = RollbackPathMoves(moved);
            if (rollbackComplete) {
                std::error_code error;
                std::filesystem::remove_all(trashDirectory, error);
            }
            static_cast<void>(RebuildProjectAssetRegistry(plan.projectRoot));
            SetContentBrowserRollbackError(rollbackComplete, "workspace.content_browser.operation.registry_failed");
            return false;
        };
        if (auto rebuilt = RebuildProjectAssetRegistry(plan.projectRoot);
            rebuilt.HasError() || rebuilt.Value().status == Assets::AssetRegistryBuildStatus::Failed) {
            return rollback();
        }
        const Assets::AssetRegistrySnapshot rebuiltSnapshot = m_mutableAssetRegistry->Snapshot();
        if (plan.deletedAssetId.has_value() && (rebuiltSnapshot.Find(*plan.deletedAssetId) != nullptr ||
                                                rebuiltSnapshot.FindByPath(plan.deletedAssetProjectPath) != nullptr)) {
            return rollback();
        }
        LOG_INFO("editor.content_browser", "Moved asset entry to recoverable project trash: %s", WorkspacePathText(trashDirectory).c_str());
        m_assetRegistry = rebuiltSnapshot;
        m_viewModel->assetRegistryRevision = m_assetRegistry.Revision();
        RebuildContentBrowserProjection(plan.projectRoot, WorkspaceNativePath(m_viewModel->ContentBrowser().directory.absoluteCurrentPath));
        return true;
    }
}  // namespace Horo::Editor
