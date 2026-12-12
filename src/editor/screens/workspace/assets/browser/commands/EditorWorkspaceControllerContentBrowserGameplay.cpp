#include "../../../docking/WorkspacePathText.h"

#include "editor/screens/workspace/ai/decisions/panels/DecisionTaskPaletteTypes.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Editor/ProjectIntegrityValidatorService.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Foundation/Paths.h"
#include "Horo/Gameplay/BehaviorDescriptor.h"
#include "Horo/Gameplay/GameplayErrors.h"
#include "editor/gameplay/ProjectGameplayRegistry.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/gameplay/EditorPlaySessionController.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/ai/WorkspaceAiPresentation.h"
#include "editor/screens/workspace/assets/browser/EditorWorkspaceControllerContentBrowserInternal.h"
#include "editor/screens/workspace/gameplay/GameplayBehaviorRequestValidation.h"

#include <filesystem>
#include <format>
#include <memory>
#include <string>

namespace Horo::Editor {
    /** @brief Owns rollback inputs while the workspace replaces one native module generation. */
    struct EditorWorkspaceController::NativeGameplayReloadTransaction {
        enum class Phase : std::uint8_t {
            Begun,
            Retired,
            Activated,
            RolledBack,
            Committed,
            Degraded,
        };

        NativeGameplayRollbackArtifact rollbackArtifact;
        ProjectLuaGenerationSnapshot luaGeneration;
        EditorPlayReloadSnapshot playSnapshot;
        Gameplay::GameModuleReloadSnapshot moduleSnapshot;
        Phase phase{Phase::Begun};
    };

    namespace {
        /** @brief Preserves the earliest error from loading the exact generation. */
        [[nodiscard]] Error NativeGenerationError(const ProjectGameplayRegistry &generation, const std::string_view fallback) {
            if (!generation.Diagnostics().empty())
                return generation.Diagnostics().front().error;
            return MakeError(Gameplay::GameplayErrors::GameplayReloadRestoreFailed, std::string{fallback});
        }

        /** @brief Records a failed native reload phase without translating its original cause. */
        void LogNativeReloadFailure(const std::string_view phase, const Error &error) {
            LOG_ERROR("editor.gameplay", "Native gameplay reload %.*s: %s", static_cast<int>(phase.size()), phase.data(),
                      error.message.c_str());
        }
    }  // namespace

    void EditorWorkspaceController::CreateGameplayBehavior(const CreateGameplayBehaviorRequest &request) {
        m_viewModel->contentBrowserOperationError.clear();
        if (const Result<void> validation = ValidateCreateGameplayBehaviorRequest(request); validation.HasError()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_name";
            return;
        }
        const bool nativeBehavior = request.kind == GameplayBehaviorKind::Native;
        LOG_INFO("editor.asset_actions", "Create %s behavior requested: directory='%s' base='%s'", nativeBehavior ? "native" : "lua",
                 request.destination.c_str(), request.baseName.c_str());
        if (m_mutations == nullptr || m_durableFiles == nullptr) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.unavailable";
            return;
        }

        const std::filesystem::path projectRoot = NormalizeAbsolute(ProjectRoot());
        const std::filesystem::path assetsRoot = ProjectLayout::AssetRoot(projectRoot);
        const std::filesystem::path scriptsRoot = ProjectLayout::ScriptsRoot(projectRoot);
        const std::filesystem::path requestedDirectory = NormalizeAbsolute(WorkspaceNativePath(request.destination));
        std::filesystem::path directory;
        if (nativeBehavior)
            directory = projectRoot / "source" / "gameplay";
        else
            directory = HasPathPrefix(scriptsRoot, requestedDirectory) ? requestedDirectory : scriptsRoot;
        if ((!nativeBehavior && !HasPathPrefix(assetsRoot, directory)) || (nativeBehavior && !HasPathPrefix(projectRoot, directory))) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.invalid_target";
            return;
        }

        CreateGameplayBehaviorFiles(request, nativeBehavior, projectRoot, directory);
    }

    void EditorWorkspaceController::CreateGameplayBehaviorFiles(const CreateGameplayBehaviorRequest &request, const bool nativeBehavior,
                                                                const std::filesystem::path &projectRoot,
                                                                const std::filesystem::path &directory) {
        if (auto lease = m_mutations->TryAcquire(ProjectMutationRequest{
                .projectRoot = projectRoot,
                .owner = ProjectMutationOwner::Asset,
                .operationId = nativeBehavior ? "create-native-behavior" : "create-lua-behavior",
            });
            lease.HasError()) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.busy";
            return;
        } else {
            WriteGameplayBehaviorSource(request, nativeBehavior, projectRoot, directory);
        }
    }

    void EditorWorkspaceController::WriteGameplayBehaviorSource(const CreateGameplayBehaviorRequest &request, const bool nativeBehavior,
                                                                const std::filesystem::path &projectRoot,
                                                                const std::filesystem::path &directory) {
        std::error_code filesystemError;
        std::filesystem::create_directories(directory, filesystemError);
        if (filesystemError) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.create_behavior_failed";
            return;
        }

        const std::filesystem::path source = directory / WorkspaceNativePath(request.baseName + (nativeBehavior ? ".cpp" : ".horo_script"));
        if (std::filesystem::exists(source, filesystemError) || filesystemError) {
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.name_exists";
            return;
        }

        const std::string behaviorName = WorkspacePathText(source.stem());
        const std::string typeId =
            std::format("game.{}.{}.{}", BehaviorNamespace(projectRoot), nativeBehavior ? "cpp" : "lua", BehaviorSlug(behaviorName));
        const std::string contents =
            nativeBehavior ? NativeBehaviorContents(behaviorName, typeId) : LuaBehaviorContents(behaviorName, typeId);
        if (const Result<void> written = WriteBehaviorFiles(*m_durableFiles, source, contents, nativeBehavior, typeId);
            written.HasError()) {
            LOG_ERROR("editor.asset_actions", "Create %s behavior files failed for '%s': %s", nativeBehavior ? "native" : "lua",
                      WorkspacePathText(source).c_str(), written.ErrorValue().message.c_str());
            m_viewModel->contentBrowserOperationError = "workspace.content_browser.operation.create_behavior_failed";
            return;
        }
        if (nativeBehavior) {
            ProjectIntegrityValidatorService validator{*m_durableFiles};
            static_cast<void>(validator.Repair(projectRoot));
        }

        static_cast<void>(m_durableFiles->SyncDirectory(directory));
        if (nativeBehavior)
            NavigateContentBrowser(directory, true);
        RefreshContentBrowserAfterMutation();
        if (nativeBehavior)
            m_nativeBuildDebounceSeconds = 0.25F;
        else
            RefreshGameplayRegistry();
        LOG_INFO("editor.asset_actions", "Create %s behavior completed: source='%s'", nativeBehavior ? "native" : "lua",
                 WorkspacePathText(source).c_str());
    }

    void EditorWorkspaceController::RefreshGameplayRegistry() {
        if (m_nativeGameplayReloadQuarantined)
            return;
        if (m_playSession->IsActive() && m_gameplayRegistry && m_gameplayRegistry->HasNativeModule()) {
            m_nativeGameplayReloadPending = true;
            return;
        }
        std::unique_ptr<ProjectGameplayRegistry> candidate = ProjectGameplayRegistry::Discover(ProjectRoot(), m_gameplayRetirements);
        if (m_playSession->IsActive()) {
            m_pendingGameplayRegistry = std::move(candidate);
            return;
        }
        if (m_gameplayRegistry && candidate->HasBlockingDiagnostics()) {
            for (const auto &diagnostic : candidate->Diagnostics())
                LOG_ERROR("editor.gameplay", "Gameplay discovery retained the last working generation for %s: %s",
                          WorkspacePathText(diagnostic.source).c_str(), diagnostic.error.message.c_str());
            return;
        }
        m_gameplayRegistry = std::move(candidate);
        BindPlaySaveSources();
        RefreshAvailableBehaviorProjection();
    }

    /** @copydoc EditorWorkspaceController::SetPackageDecisionNodeSource */
    void EditorWorkspaceController::SetPackageDecisionNodeSource(std::shared_ptr<const ProjectPackageDecisionNodeSource> source) {
        if (source == m_packageDecisionNodes)
            return;
        m_packageDecisionNodes = std::move(source);
        if (m_gameplayRegistry)
            RefreshAvailableBehaviorProjection();
    }

    void EditorWorkspaceController::RefreshAvailableBehaviorProjection() {
        if (const auto catalog = m_gameplayRegistry->ReplacePackageDecisionNodeSource(m_packageDecisionNodes); catalog.HasError()) {
            // A new package publication cannot retain a catalog for a withdrawn prior activation.
            static_cast<void>(m_gameplayRegistry->ReplacePackageDecisionNodeSource({}));
            LOG_WARN("editor.gameplay", "Package Decision catalog rejected: %s", catalog.ErrorValue().code.Value().c_str());
        }
        m_viewModel->replicationInspector = m_gameplayRegistry->ReplicationProjection();
        ++m_viewModel->availableBehaviorsRevision;
        InvalidateInspectorBehaviorBindings();
        RefreshDecisionTaskChoices();
        m_viewModel->availableBehaviors.clear();
        for (const Gameplay::BehaviorRegistration &registration : m_gameplayRegistry->Registry().Registrations())
            m_viewModel->availableBehaviors.push_back(registration.descriptor);
        for (const ProjectGameplayDiagnostic &diagnostic : m_gameplayRegistry->Diagnostics())
            LOG_ERROR("editor.gameplay", "Gameplay source '%s' is invalid: %s", WorkspacePathText(diagnostic.source).c_str(),
                      diagnostic.error.message.c_str());
    }

    void EditorWorkspaceController::ApplyPendingGameplayRegistry() {
        if (!m_pendingGameplayRegistry || m_playSession->UsesCookedDecisionExecution() ||
            m_playSession->State() == EditorPlaySessionState::Starting || m_playSession->State() == EditorPlaySessionState::Stopping)
            return;
        if (m_playSession->IsActive() && !m_playSession->PrepareSaveRetirement())
            return;
        if (m_pendingGameplayRegistry->HasBlockingDiagnostics()) {
            for (const ProjectGameplayDiagnostic &diagnostic : m_pendingGameplayRegistry->Diagnostics())
                LOG_ERROR("editor.gameplay", "Gameplay registry candidate was rejected for '%s': %s",
                          WorkspacePathText(diagnostic.source).c_str(), diagnostic.error.message.c_str());
            m_pendingGameplayRegistry.reset();
            return;
        }
        if (const Result<void> reloaded =
                m_playSession->ReloadBehaviors(m_pendingGameplayRegistry->Registry(), m_gameplayRegistry->Registry());
            reloaded.HasError()) {
            LOG_ERROR("editor.gameplay", "Gameplay reload rolled back to the previous module: %s", reloaded.ErrorValue().message.c_str());
            m_pendingGameplayRegistry.reset();
            RefreshPlayStateProjection();
            return;
        }
        m_gameplayRegistry = std::move(m_pendingGameplayRegistry);
        BindPlaySaveSources();
        RefreshAvailableBehaviorProjection();
        LOG_INFO("editor.gameplay", "Gameplay module reloaded at a fixed-tick safe point.");
    }

    /** @copydoc EditorWorkspaceController::CanApplyNativeGameplayReload */
    bool EditorWorkspaceController::CanApplyNativeGameplayReload() {
        if (m_nativeGameplayReloadQuarantined || !m_nativeGameplayReloadPending || m_playSession->UsesCookedDecisionExecution() ||
            m_playSession->State() == EditorPlaySessionState::Starting || m_playSession->State() == EditorPlaySessionState::Stopping)
            return false;
        return m_playSession->PrepareSaveRetirement();
    }

    void EditorWorkspaceController::ApplyNativeGameplayReload() {
        if (!CanApplyNativeGameplayReload())
            return;
        m_nativeGameplayReloadPending = false;
        m_pendingGameplayRegistry.reset();
        if (!m_gameplayRegistry || !m_gameplayRegistry->HasNativeModule() || !m_playSession->IsActive())
            return;

        const std::filesystem::path projectRoot{ProjectRoot()};
        auto begun = BeginNativeGameplayReload(projectRoot);
        if (begun.HasError()) {
            (void)RebindSaveAfterUnchangedNativeFailure();
            LogNativeReloadFailure("could not begin safely", begun.ErrorValue());
            return;
        }
        NativeGameplayReloadTransaction transaction = std::move(begun).Value();
        if (Result<void> retired = RetireNativeGameplayGeneration(transaction); retired.HasError()) {
            Error error = retired.ErrorValue();
            if (RebindSaveAfterUnchangedNativeFailure()) {
                LogNativeReloadFailure("preparation failed; the original generation remains active", error);
                return;
            }
            DegradeNativeGameplayReload(transaction, error);
            LogNativeReloadFailure("could not retire safely", error);
            return;
        }
        m_viewModel->replicationInspector.reset();
        m_gameplayRegistry.reset();
        auto candidate = TryActivateNativeGameplayGeneration(projectRoot, transaction);
        if (candidate.HasValue()) {
            CommitNativeGameplayReload(std::move(candidate).Value(), transaction);
            return;
        }
        RollbackNativeGameplayReload(projectRoot, std::move(transaction), candidate.ErrorValue());
    }

    /** @copydoc EditorWorkspaceController::RebindSaveAfterUnchangedNativeFailure */
    bool EditorWorkspaceController::RebindSaveAfterUnchangedNativeFailure() {
        if (const auto state = m_playSession->State(); state != EditorPlaySessionState::Playing && state != EditorPlaySessionState::Paused)
            return false;
        if (!m_gameplayRegistry || !m_playSession->SceneView())
            return false;
        BindPlaySaveSources();
        const auto binding = m_playSession->SaveBinding().lock();
        if (binding && binding->saveError)
            LogNativeReloadFailure("kept the live generation but could not rebind Play save sources", *binding->saveError);
        return true;
    }

    Result<EditorWorkspaceController::NativeGameplayReloadTransaction> EditorWorkspaceController::BeginNativeGameplayReload(
        const std::filesystem::path &projectRoot) const {
        auto preserved =
            m_gameplayRegistry->PreserveNativeArtifactForRollback(projectRoot / ".horo" / "local" / "gameplay_module_rollback");
        if (preserved.HasError())
            return Result<NativeGameplayReloadTransaction>::Failure(preserved.ErrorValue());
        auto luaGeneration = m_gameplayRegistry->CaptureLuaGeneration();
        if (luaGeneration.HasError())
            return Result<NativeGameplayReloadTransaction>::Failure(luaGeneration.ErrorValue());
        NativeGameplayReloadTransaction transaction;
        transaction.rollbackArtifact = std::move(preserved).Value();
        transaction.luaGeneration = std::move(luaGeneration).Value();
        return Result<NativeGameplayReloadTransaction>::Success(std::move(transaction));
    }

    Result<void> EditorWorkspaceController::RetireNativeGameplayGeneration(NativeGameplayReloadTransaction &transaction) {
        auto playSnapshot = m_playSession->QuiesceForReload();
        if (playSnapshot.HasError())
            return Result<void>::Failure(playSnapshot.ErrorValue());
        transaction.playSnapshot = std::move(playSnapshot).Value();
        auto moduleSnapshot = m_gameplayRegistry->PrepareNativeReload();
        if (moduleSnapshot.HasError())
            return Result<void>::Failure(moduleSnapshot.ErrorValue());
        transaction.moduleSnapshot = std::move(moduleSnapshot).Value();
        transaction.phase = NativeGameplayReloadTransaction::Phase::Retired;
        return Result<void>::Success();
    }

    Result<std::unique_ptr<ProjectGameplayRegistry>> EditorWorkspaceController::TryActivateNativeGameplayGeneration(
        const std::filesystem::path &projectRoot, NativeGameplayReloadTransaction &transaction) {
        if (transaction.phase != NativeGameplayReloadTransaction::Phase::Retired)
            return Result<std::unique_ptr<ProjectGameplayRegistry>>::Failure(
                MakeError(Gameplay::GameplayErrors::GameplayReloadRestoreFailed, "Native reload generation was not retired."));
        std::unique_ptr<ProjectGameplayRegistry> candidate =
            ProjectGameplayRegistry::DiscoverNativeGeneration(projectRoot, transaction.luaGeneration, m_gameplayRetirements);
        if (!candidate->HasNativeModule() || candidate->HasBlockingDiagnostics())
            return Result<std::unique_ptr<ProjectGameplayRegistry>>::Failure(
                NativeGenerationError(*candidate, "The replacement native gameplay generation could not be loaded."));
        if (Result<void> restored = candidate->RestoreNativeReload(transaction.moduleSnapshot); restored.HasError())
            return Result<std::unique_ptr<ProjectGameplayRegistry>>::Failure(restored.ErrorValue());
        if (Result<void> restored = m_playSession->RestoreAfterReload(candidate->Registry(), transaction.playSnapshot); restored.HasError())
            return Result<std::unique_ptr<ProjectGameplayRegistry>>::Failure(restored.ErrorValue());
        transaction.phase = NativeGameplayReloadTransaction::Phase::Activated;
        return Result<std::unique_ptr<ProjectGameplayRegistry>>::Success(std::move(candidate));
    }

    void EditorWorkspaceController::CommitNativeGameplayReload(std::unique_ptr<ProjectGameplayRegistry> generation,
                                                               NativeGameplayReloadTransaction &transaction) {
        m_gameplayRegistry = std::move(generation);
        transaction.phase = NativeGameplayReloadTransaction::Phase::Committed;
        BindPlaySaveSources();
        const auto binding = m_playSession->SaveBinding().lock();
        if (binding && binding->saveError)
            LogNativeReloadFailure("committed the native generation but could not rebind Play save sources", *binding->saveError);
        RefreshAvailableBehaviorProjection();
        LOG_INFO("editor.gameplay", "Native gameplay generation reloaded transactionally at a fixed-tick safe point.");
    }

    void EditorWorkspaceController::RollbackNativeGameplayReload(const std::filesystem::path &projectRoot,
                                                                 NativeGameplayReloadTransaction transaction, const Error &candidateError) {
        std::unique_ptr<ProjectGameplayRegistry> rollback =
            ProjectGameplayRegistry::DiscoverRollback(projectRoot, transaction.rollbackArtifact, transaction.luaGeneration,
                                                      m_gameplayRetirements);
        Error rollbackError = NativeGenerationError(*rollback, "The previous native gameplay generation could not be loaded.");
        const bool ready = rollback->HasNativeModule() && !rollback->HasBlockingDiagnostics();
        Result<void> activated =
            ready ? rollback->RestoreNativeReload(transaction.moduleSnapshot) : Result<void>::Failure(std::move(rollbackError));
        if (activated.HasValue())
            activated = m_playSession->RestoreAfterReload(rollback->Registry(), transaction.playSnapshot);
        if (activated.HasValue()) {
            m_gameplayRegistry = std::move(rollback);
            BindPlaySaveSources();
            transaction.phase = NativeGameplayReloadTransaction::Phase::RolledBack;
            RefreshAvailableBehaviorProjection();
            LogNativeReloadFailure("rejected the candidate and restored the previous generation", candidateError);
            return;
        }
        rollback.reset();
        rollbackError = activated.ErrorValue();
        DegradeNativeGameplayReload(transaction, rollbackError);
        LogNativeReloadFailure("could not restore the candidate", candidateError);
        LogNativeReloadFailure("could not restore the previous generation; Play Mode was stopped", rollbackError);
    }

    void EditorWorkspaceController::DegradeNativeGameplayReload(NativeGameplayReloadTransaction &transaction, Error error) {
        transaction.phase = NativeGameplayReloadTransaction::Phase::Degraded;
        m_viewModel->replicationInspector.reset();
        m_nativeGameplayReloadQuarantined = true;
        m_nativeGameplayReloadPending = false;
        m_pendingGameplayRegistry.reset();
        m_viewModel->Ai().decisionProviderMetadata.reset();
        m_viewModel->Ai().decisionTaskChoices.clear();
        m_viewModel->Ai().behaviorTreeTaskChoices.clear();
        m_viewModel->Ai().decisionTaskPaletteChoices.clear();
        if (m_playSession->State() == EditorPlaySessionState::Reloading)
            m_playSession->DegradeAfterReload(std::move(error));
    }

}  // namespace Horo::Editor
