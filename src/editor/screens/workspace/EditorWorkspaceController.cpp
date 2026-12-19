#include "editor/screens/workspace/EditorWorkspaceController.h"

#include "Horo/Application/ProjectCompatibility.h"
#include "Horo/Editor/BlackboardSchemaDocument.h"
#include "Horo/Editor/EditorWorkspaceEvents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/NavigationProjectSettingsSession.h"
#include "Horo/Editor/PartitionedWorldWorkspace.h"
#include "Horo/Editor/ProjectIntegrityValidatorService.h"
#include "Horo/Editor/SourceFileOpenService.h"
#include "Horo/Editor/UiCanvasDocument.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "Horo/Editor/WorkspacePanelRegistry.h"
#include "Horo/Editor/WorldStreamingPreviewRuntime.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Foundation/PathUtils.h"
#include "Horo/Gameplay/GameModuleRetirement.h"
#include "Horo/Gameplay/GameplayErrors.h"
#include "ai/blackboard/EditorWorkspaceBlackboardState.h"
#include "ai/decisions/EditorWorkspaceDecisionAuthoringState.h"
#include "ai/queries/EnvironmentQueryWorkspaceState.h"
#include "assets/browser/EditorWorkspaceContentBrowserPreview.h"
#include "docking/BuildDiagnosticNavigation.h"
#include "docking/WorkspacePathText.h"
#include "editor/core/document/SceneDocumentComparison.h"
#include "editor/core/document/SceneDocumentPersistence.h"
#include "editor/core/document/SceneFileWatchService.h"
#include "editor/core/project_model/EditorModelErrors.h"
#include "editor/core/workspace/WorkspaceDockLayoutState.h"
#include "editor/document/RuntimeSceneConversion.h"
#include "editor/gameplay/EditorPlaySessionController.h"
#include "editor/gameplay/ProjectGameplayRegistry.h"
#include "editor/menu/EditorMenuPlatform.h"
#include "editor/project_model/EditorViewportRevision.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/ai/WorkspaceAiPresentation.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserWorkspacePresentation.h"
#include "editor/screens/workspace/gameplay/GameplayBehaviorRequestValidation.h"
#include "editor/screens/workspace/prefab/PrefabApplyRecoveryState.h"
#include "editor/screens/workspace/prefab/assets/PrefabApplyTransaction.h"
#include "editor/screens/workspace/project_settings/WorkspaceAudioPreviewPresentation.h"
#include "editor/screens/workspace/sequence/SequenceSceneRecording.h"
#include "editor/screens/workspace/terrain/TerrainWorkspacePresentation.h"
#include "extensions/InspectorProviderApproval.h"
#include "gameplay/EditorWorkspaceGameplayToolingState.h"
#include "pcg/PCGWorkspaceState.h"
#include "prefab/workspace/EditorWorkspacePrefabHierarchyState.h"
#include "scene/EditorWorkspaceSceneDocumentState.h"
#include "screen/EditorWorkspaceDependencies.h"
#include "source/EditorWorkspaceSourceState.h"
#include "terrain/workspace/EditorWorkspaceTerrainAuthoringState.h"
#include "viewport/EditorWorkspaceCameraPreviewState.h"
#include "viewport/EditorWorkspaceViewportPublication.h"
#include "world/EditorWorkspaceWorldBakeState.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cinttypes>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <nlohmann/json.hpp>
#include <random>
#include <span>
#include <utility>
#include <vector>

namespace Horo::Editor {
    namespace {
        const ErrorDomainId SceneComparisonCaptureDomain{"horo.editor.scene_comparison_capture"};
        const ErrorCodeDescriptor SceneComparisonUnavailable{
            .domain = SceneComparisonCaptureDomain,
            .code = ErrorCode{"scene_comparison_capture.unavailable"},
            .defaultSeverity = ErrorSeverity::Error,
            .summary = "The active scene is unavailable for comparison.",
        };

        [[nodiscard]] std::string ReplaceMessageToken(std::string message, const std::string_view token, const std::string_view value) {
            std::size_t offset = 0;
            while ((offset = message.find(token, offset)) != std::string::npos) {
                message.replace(offset, token.size(), value);
                offset += value.size();
            }
            return message;
        }

        /** @brief Attaches the workspace bridge only when the host supplied an engine event authority. */
        [[nodiscard]] std::unique_ptr<EditorEngineEventBridge> CreateEngineEventBridge(EngineDataBus *engineEvents,
                                                                                       EditorDataBus &dataBus) {
            if (engineEvents == nullptr)
                return {};
            auto bridge = std::make_unique<EditorEngineEventBridge>(*engineEvents, dataBus);
            bridge->Attach();
            return bridge;
        }

        /** @brief Selects an injected navigator or a lazy native fallback without invoking either during composition. */
        DiagnosticSourceNavigator ComposeDiagnosticNavigator(const DiagnosticSourceNavigator &injected) {
            if (injected)
                return injected;
            return [](const DiagnosticSourceRequest &source) {
                return OpenInExternalEditor(source.absolutePath) || RevealInNativeFileManager(source.absolutePath);
            };
        }

        [[nodiscard]] std::filesystem::path ResolveProjectRoot(const std::filesystem::path &projectRoot) {
            std::error_code error;
            std::filesystem::path resolved = std::filesystem::absolute(projectRoot, error).lexically_normal();
            if (error) {
                error.clear();
                resolved = (std::filesystem::current_path(error) / projectRoot).lexically_normal();
            }
            if (error)
                return resolved;

            const std::filesystem::path canonical = std::filesystem::weakly_canonical(resolved, error);
            return error ? resolved : canonical;
        }
    }  // namespace

    /** @copydoc EditorWorkspaceController::ReadPhysicsDebugger */
    std::shared_ptr<const EditorPhysicsDebugFrame> EditorWorkspaceController::ReadPhysicsDebugger() const {
        return m_playSession->ReadPhysicsDebugger();
    }

    /** @copydoc EditorWorkspaceController::ViewModel */
    const EditorWorkspaceViewModel &EditorWorkspaceController::ViewModel() const noexcept {
        return *m_viewModel;
    }

    /** @copydoc EditorWorkspaceController::SourceDocuments */
    SourceDocumentService &EditorWorkspaceController::SourceDocuments() noexcept {
        return m_sourceOpenService->Documents();
    }

    /** @copydoc EditorWorkspaceController::ValidatedDocumentProjectRoot */
    const std::filesystem::path &EditorWorkspaceController::ValidatedDocumentProjectRoot() const noexcept {
        return m_sourceOpenService->ProjectRoot();
    }

    /** @copydoc EditorWorkspaceController::PlaySaveBinding */
    std::weak_ptr<EditorPlayRuntimeBinding> EditorWorkspaceController::PlaySaveBinding() const noexcept {
        return m_playSession->SaveBinding();
    }

    EditorWorkspaceController::EditorWorkspaceController(const std::filesystem::path &projectRoot,
                                                         Runtime::RuntimeSceneService &runtimeScene,
                                                         const Assets::AssetRegistrySnapshot &assetRegistry)
        : EditorWorkspaceController(projectRoot, runtimeScene, assetRegistry, EditorWorkspaceDependencies{}) {}

    EditorWorkspaceController::EditorWorkspaceController(const std::filesystem::path &projectRoot,
                                                         Runtime::RuntimeSceneService &runtimeScene,
                                                         const Assets::AssetRegistrySnapshot &assetRegistry,
                                                         const EditorWorkspaceDependencies &dependencies)
        : m_partitionedWorld(dependencies.world.partitionedWorld), m_runtimeScene(runtimeScene),
          m_triggerBinding(dependencies.triggerBinding), m_playSceneFactory(dependencies.gameplay.sceneFactory),
          m_decisionAuthoring(std::make_unique<DecisionAuthoringState>()), m_assetRegistry(assetRegistry),
          m_terrainAuthoring(std::make_unique<TerrainAuthoringState>(dependencies.terrainCook, dependencies.terrainAssets)),
          m_projectRoot(projectRoot), m_sourceOpenService(std::make_unique<SourceFileOpenService>(projectRoot, m_documentRegistry)),
          m_sourceState(std::make_unique<SourceState>()),
          m_pcg(std::make_unique<PCGWorkspaceState>(ValidatedDocumentProjectRoot(), dependencies.world.documentSessionOwner,
                                                    dependencies.procedural, dependencies.jobs, dependencies.mutations,
                                                    dependencies.durableFiles)),
          m_prefabStageFactory(dependencies.prefab.stageFactory), m_workspaceSession(dependencies.world.documentSessionOwner),
          m_streamingPreviewPolicy(dependencies.world.streamingPreviewPolicy), m_streamingPreview(dependencies.world.streamingPreview),
          m_worldSourceFiles(dependencies.world.sourceFiles), m_mutableAssetRegistry(dependencies.assets.mutableAssetRegistry),
          m_querySchema(dependencies.querySchema),
          m_environmentQuery(
              std::make_unique<EnvironmentQueryWorkspaceState>(dependencies.latticeQueryFactory, dependencies.queryContextAccess,
                                                               dependencies.queryPreviewPhysics, dependencies.queryPreviewNavigation)),
          m_inspectionPhysics(dependencies.inspectionPhysics), m_uiInspectorResources(dependencies.uiInspectorResources),
          m_sourceRecoveryJobs(dependencies.jobs), m_collisionInventory(dependencies.collision.inventory),
          m_collisionActivation(dependencies.collision.activation), m_previewCollisionReceipt(dependencies.collision.previewReceipt),
          m_collisionSceneOwner(dependencies.world.documentSessionOwner), m_mutations(dependencies.mutations),
          m_durableFiles(dependencies.durableFiles), m_assetRegistrySource(dependencies.assets.source),
          m_importerCatalog(dependencies.assets.importerCatalog), m_acquireImporters(std::move(dependencies.assets.acquireImporters)),
          m_assetPreviews(dependencies.jobs != nullptr ? std::make_unique<Assets::AssetPreviewService>(*dependencies.jobs) : nullptr),
          m_sourceOpenNavigator(dependencies.sourceNavigation.sourceOpenNavigator),
          m_diagnosticSourceNavigator(ComposeDiagnosticNavigator(dependencies.sourceNavigation.diagnosticSourceNavigator)),
          m_diagnosticOutput(dependencies.sourceNavigation.diagnosticOutput),
          m_gameplayTooling(std::make_unique<EditorWorkspaceGameplayToolingState>(EditorWorkspaceGameplayToolingState{
              .builds = dependencies.gameplay.builds,
              .buildEnvironment = dependencies.gameplay.environment,
              .tests = dependencies.gameplay.tests,
              .testEnvironment = dependencies.gameplay.testEnvironment,
          })),
          m_localization(dependencies.localization),
          m_sceneFileWatch(dependencies.jobs != nullptr ? std::make_unique<SceneFileWatchService>(*dependencies.jobs) : nullptr),
          m_viewModel(std::make_unique<EditorWorkspaceViewModel>()),
          m_workspacePanelHost(std::make_unique<WorkspacePanelHost>(m_viewModel->PanelPresentation(), m_documentRegistry)),
          m_worldDocuments(std::make_unique<PartitionedWorldWorkspace>(dependencies.world.documentSessionOwner)),
          m_sceneDocumentState(std::make_unique<SceneDocumentState>()), m_selection(SceneState().document, m_dataBus),
          m_viewportPublication(std::make_unique<EditorWorkspaceViewportPublication>(SceneState().document, m_dataBus)),
          m_viewport(m_viewportPublication->model), m_prefabHierarchy(std::make_unique<PrefabHierarchyState>(dependencies.prefab.sources)),
          m_gameplayRetirements(dependencies.gameplay.retirements ? dependencies.gameplay.retirements
                                                                  : std::make_shared<Gameplay::GameModuleRetirementQueue>()),
          m_playSession(
              std::make_unique<EditorPlaySessionController>(dependencies.networkDebugger, dependencies.gameplay.assistConfiguration)),
          m_blackboardAuthoring(std::make_unique<EditorWorkspaceBlackboardState>()), m_audioPreview(dependencies.audioPreview),
          m_audioPreviewWorkspace(dependencies.world.documentSessionOwner) {
        m_viewModel->pcgCatalog = dependencies.procedural.catalog;
        m_viewModel->AudioPreview().available = m_audioPreview != nullptr;
        const auto &terrain = *m_terrainAuthoring;
        m_viewModel->Terrain().terrainCookAvailable = terrain.cookFactory && static_cast<bool>(*terrain.cookFactory);
        m_viewModel->Terrain().terrainAssetCreationAvailable =
            terrain.assetFactory && static_cast<bool>(*terrain.assetFactory) && m_mutableAssetRegistry && m_mutations;
        m_viewModel->Ai().blackboardCreationAvailable = m_mutableAssetRegistry && m_mutations && m_durableFiles;
        m_viewModel->ContentBrowser().canCreateSequence = m_mutableAssetRegistry && m_mutations && m_durableFiles;
        m_viewModel->Ai().environmentQueryCreationAvailable =
            m_environmentQuery->latticeFactory && m_querySchema && m_mutableAssetRegistry && m_mutations && m_durableFiles;
        InitializeWorldBake(dependencies);
        m_playSaveRetirement = dependencies.gameplay.saveRetirement;
        m_playSession->ConfigureSaveRetirement(m_playSaveRetirement);
        if (auto modules = m_playSession->ConfigureModuleScripts(dependencies.gameplay.moduleScripts); modules.HasError())
            LOG_ERROR("editor.extensions", "Play module-script composition is unavailable: %s", modules.ErrorValue().message.c_str());
        m_inspectorDocumentOwner = dependencies.world.documentSessionOwner;
        m_inspectorHost = dependencies.inspectorHost;
        m_physicsDocumentOwner = dependencies.world.documentSessionOwner;
        m_engineEventBridge = CreateEngineEventBridge(dependencies.engineEvents, m_dataBus);
        const std::filesystem::path absoluteProjectRoot = ResolveProjectRoot(projectRoot);
        InitializeProjectState(absoluteProjectRoot);
        ConfigureScriptLanguage(dependencies.gameplay.moduleScripts);
        InitializeWorkspaceLayout();
        InitializeInitialScene(absoluteProjectRoot);
        RefreshSceneProjections();
        RefreshWorldSourceProjection();
    }

    void EditorWorkspaceController::InitializeProjectState(const std::filesystem::path &absoluteProjectRoot) {
        m_projectRoot = absoluteProjectRoot;
        m_viewModel->projectRoot = WorkspacePathText(absoluteProjectRoot);
        if (m_durableFiles != nullptr && !absoluteProjectRoot.empty()) {
            const auto recovery = PrefabApplyTransaction::InspectPendingRecovery(absoluteProjectRoot);
            m_prefabApplyRecoveryPendingOnDisk = recovery.HasError() || recovery.Value().has_value();
            if (recovery.HasError()) {
                m_viewModel->prefabApplyRecoveryNotice = PrefabApplyRecoveryNotice::Invalid;
                LOG_ERROR("editor.prefab", "Paired Prefab recovery could not be inspected: %s", recovery.ErrorValue().message.c_str());
            } else if (m_prefabApplyRecoveryPendingOnDisk) {
                m_viewModel->prefabApplyRecovery = std::make_shared<const PrefabApplyRecoveryCandidate>(*recovery.Value());
                LOG_WARN("editor.prefab", "A previous paired Prefab publication requires source and Scene reconciliation.");
            }
        }
        if (const auto metadata = Application::LoadProjectMetadata(absoluteProjectRoot); metadata.HasValue())
            m_viewModel->projectName = metadata.Value().name;
        RefreshPhysicsProfiles();
        m_viewModel->assetRegistryRevision = m_assetRegistry.Revision();
        RebuildContentBrowserProjection(ProjectRoot(), {});
        if (m_durableFiles != nullptr) {
            ProjectIntegrityValidatorService validator{*m_durableFiles};
            if (const Result<void> repaired = validator.Repair(absoluteProjectRoot); repaired.HasError())
                LOG_ERROR("editor.project_validator", "Project integrity repair failed for '%s': %s", m_viewModel->projectRoot.c_str(),
                          repaired.ErrorValue().message.c_str());
        }
        m_gameplayRegistry = ProjectGameplayRegistry::Discover(absoluteProjectRoot, m_gameplayRetirements);
        RefreshAvailableBehaviorProjection();
    }

    void EditorWorkspaceController::InitializeWorkspaceLayout() {
        m_viewModel->DockLayout().panelDockAreas = {{"horo.hierarchy", WorkspaceDockArea::Left},
                                                    {"horo.viewport", WorkspaceDockArea::Document},
                                                    {"horo.game", WorkspaceDockArea::Document},
                                                    {"horo.world_composition", WorkspaceDockArea::Document},
                                                    {"horo.global_dock", WorkspaceDockArea::Bottom},
                                                    {"horo.navigation", WorkspaceDockArea::Bottom},
                                                    {"horo.inspector", WorkspaceDockArea::Right}};
        m_viewModel->DockLayout().panelDockAreas.emplace("horo.foliage_palette", WorkspaceDockArea::Right);
        m_viewModel->DockLayout().panelDockAreas.emplace("horo.input_mapping", WorkspaceDockArea::Right);
        static_cast<void>(
            m_viewModel->DockLayout().activityBarLayout.Insert("horo.hierarchy", ActivityBarSlot{ActivityBarRail::Left, 0, 0}));
        static_cast<void>(
            m_viewModel->DockLayout().activityBarLayout.Insert("horo.viewport", ActivityBarSlot{ActivityBarRail::DocumentTop, 0, 0}));
        static_cast<void>(
            m_viewModel->DockLayout().activityBarLayout.Insert("horo.game", ActivityBarSlot{ActivityBarRail::DocumentTop, 0, 1}));
        static_cast<void>(m_viewModel->DockLayout().activityBarLayout.Insert("horo.world_composition",
                                                                             ActivityBarSlot{ActivityBarRail::DocumentTop, 0, 2}));
        static_cast<void>(
            m_viewModel->DockLayout().activityBarLayout.Insert("horo.global_dock", ActivityBarSlot{ActivityBarRail::Left, 2, 0}));
        static_cast<void>(
            m_viewModel->DockLayout().activityBarLayout.Insert("horo.navigation", ActivityBarSlot{ActivityBarRail::Left, 3, 0}));
        static_cast<void>(
            m_viewModel->DockLayout().activityBarLayout.Insert("horo.inspector", ActivityBarSlot{ActivityBarRail::Right, 0, 0}));
        static_cast<void>(
            m_viewModel->DockLayout().activityBarLayout.Insert("horo.foliage_palette", ActivityBarSlot{ActivityBarRail::Right, 1, 0}));
        static_cast<void>(
            m_viewModel->DockLayout().activityBarLayout.Insert("horo.input_mapping", ActivityBarSlot{ActivityBarRail::Right, 2, 0}));
    }

    void EditorWorkspaceController::InitializeInitialScene(const std::filesystem::path &absoluteProjectRoot) {
        if (!LoadInitialScene(absoluteProjectRoot) && !m_initializationError.has_value())
            CreateBootstrapScene();
        if (m_defaultScenePath.has_value())
            InspectInitialSceneRecovery(absoluteProjectRoot);
    }

    bool EditorWorkspaceController::LoadInitialScene(const std::filesystem::path &absoluteProjectRoot) {
        const Result<std::optional<LoadedProjectScene>> loaded = LoadProjectDefaultScene(absoluteProjectRoot);
        if (loaded.HasError()) {
            m_initializationError = loaded.ErrorValue();
            LOG_ERROR("editor.scene_document", "Default scene load failed: %s", loaded.ErrorValue().message.c_str());
            return false;
        }
        if (!loaded.Value().has_value())
            return false;
        LoadedProjectScene projectScene = *loaded.Value();
        if (const Result<void> installed =
                SceneState().document.LoadSaved(std::move(projectScene.objects), std::move(projectScene.prefabInstances),
                                                std::move(projectScene.childScenes));
            installed.HasError()) {
            m_initializationError = installed.ErrorValue();
            LOG_ERROR("editor.scene_document", "Default scene validation failed: %s", installed.ErrorValue().message.c_str());
            return false;
        }
        StopSequenceRecording(*m_viewModel);
        for (const auto &object : SceneState().document.Objects()) {
            if (object.parent || !object.editorState.background || !object.editorState.visible || !object.components.camera ||
                !object.components.camera->enabled)
                continue;
            const auto &pose = object.localTransform;
            const auto &lens = *object.components.camera;
            const auto forward = pose.rotation.Rotate({0.0F, 0.0F, -1.0F});
            const EditorViewportCamera camera{.projection = lens.projection,
                                              .position = pose.translation,
                                              .target = pose.translation + forward * std::max(1.0F, Math::Length(pose.translation)),
                                              .up = pose.rotation.Rotate({0.0F, 1.0F, 0.0F}),
                                              .verticalFovRadians = lens.verticalFieldOfViewRadians,
                                              .orthographicHeight = lens.orthographicHeight,
                                              .nearPlane = lens.nearPlane,
                                              .farPlane = lens.farPlane};
            m_viewModel->hasViewportBackground = true;
            if (auto result = m_viewport.SetCamera(camera); result.HasError())
                LOG_WARN("editor.viewport", "Initial camera unavailable: %s", result.ErrorValue().message.c_str());
            break;
        }
        m_defaultScenePath = std::move(projectScene.absolutePath);
        m_sceneFingerprint = std::move(projectScene.fingerprint);
        SceneState().history.Clear();
        LOG_INFO("editor.scene_document", "Loaded default scene '%s'.", WorkspacePathText(*m_defaultScenePath).c_str());
        return true;
    }

    void EditorWorkspaceController::CreateBootstrapScene() {
        const Math::Quaternion pitch = Math::Quaternion::FromAxisAngle({1.0F, 0.0F, 0.0F}, -0.42F);
        const Math::Quaternion yaw = Math::Quaternion::FromAxisAngle({0.0F, 1.0F, 0.0F}, 0.55F);
        if (const Result<SceneCommandResult> created = SceneState().commands.Execute(CreateSceneObjectCommand{
                .name = "Box",
                .localTransform = Math::Transform{.rotation = pitch * yaw},
                .primitiveMesh = PrimitiveMeshDescriptor{},
            });
            created.HasError()) {
            LOG_ERROR("editor.scene_document", "Bootstrap scene creation failed: %s", created.ErrorValue().message.c_str());
            return;
        }
        static_cast<void>(SceneState().document.MarkSaved(SceneState().document.Revision(), SceneState().document.State()));
        SceneState().history.Clear();
    }

    void EditorWorkspaceController::InspectInitialSceneRecovery(const std::filesystem::path &absoluteProjectRoot) {
        const Result<std::optional<ProjectSceneRecoveryRecord>> recovery =
            InspectProjectSceneRecovery(absoluteProjectRoot, *m_defaultScenePath);
        if (recovery.HasError()) {
            LOG_ERROR("editor.scene_recovery", "Recovery inspection failed: %s", recovery.ErrorValue().message.c_str());
            return;
        }
        if (recovery.Value().has_value()) {
            m_viewModel->recoveryAvailable = true;
            LOG_WARN("editor.scene_recovery", "Validated recovery is available for '%s'; canonical scene was not modified.",
                     WorkspacePathText(*m_defaultScenePath).c_str());
        }
    }

    /** @copydoc EditorWorkspaceController::UpdateExternalSceneWatch */
    void EditorWorkspaceController::UpdateExternalSceneWatch(const float elapsedSeconds) {
        UpdatePrefabExternalWatch(elapsedSeconds);
        if (m_sceneFileWatch == nullptr || !m_defaultScenePath.has_value() || !m_sceneFingerprint.has_value())
            return;

        for (SceneFileWatchUpdate &update : m_sceneFileWatch->DrainUpdates()) {
            if (update.error.has_value()) {
                if (!m_sceneFileWatchErrorPresented) {
                    LOG_WARN("editor.scene_document", "Background scene inspection failed for '%s': %s",
                             WorkspacePathText(*m_defaultScenePath).c_str(), update.error->message.c_str());
                    m_sceneFileWatchErrorPresented = true;
                }
                continue;
            }
            if (!update.fingerprint.has_value())
                continue;
            m_sceneFileWatchErrorPresented = false;
            const bool conflict = *update.fingerprint != *m_sceneFingerprint;
            if (conflict && !m_viewModel->sceneExternalConflict) {
                LOG_WARN("editor.scene_document", "Canonical scene changed outside this document session: '%s'.",
                         WorkspacePathText(*m_defaultScenePath).c_str());
            }
            m_viewModel->sceneExternalConflict = conflict;
        }

        if (!std::isfinite(elapsedSeconds) || elapsedSeconds <= 0.0F || m_sceneFileWatch->HasPendingInspection())
            return;
        m_sceneFileWatchElapsedSeconds += elapsedSeconds;
        if (m_sceneFileWatchElapsedSeconds < 1.0F)
            return;
        m_sceneFileWatchElapsedSeconds = 0.0F;
        const Result<std::uint64_t> requested = m_sceneFileWatch->Request(ProjectRoot(), *m_defaultScenePath);
        if (requested.HasError() && !m_sceneFileWatchErrorPresented) {
            LOG_WARN("editor.scene_document", "Background scene inspection could not be scheduled: %s",
                     requested.ErrorValue().message.c_str());
            m_sceneFileWatchErrorPresented = true;
        }
    }

    /** @copydoc EditorWorkspaceController::XrSceneSource */
    EditorXrSceneSourcePort EditorWorkspaceController::XrSceneSource() const noexcept {
        return m_viewportPublication->xrSource.Port();
    }

    /** @copydoc EditorWorkspaceController::CurrentViewportRevision */
    ViewportRevision EditorWorkspaceController::CurrentViewportRevision() const noexcept {
        return m_viewport.Current().revision;
    }

    /** @copydoc EditorWorkspaceController::ViewportScene */
    const EditorViewportSceneSnapshot &EditorWorkspaceController::ViewportScene() const noexcept {
        return m_activePrefabDocument ? m_viewportPublication->prefabScene : m_viewportPublication->scene;
    }

    EditorWorkspaceController::~EditorWorkspaceController() {
        RevokeWorkspaceCommands();
        InvalidateAgentSceneSelection();
        StopBlackboardUsageReview();
        StopEnvironmentQueryPreview();
        static_cast<void>(DrainUiCanvasRecovery());
        JoinAiDocumentRecovery();
        static_cast<void>(DrainPrefabRecovery());
        if (!m_sourceState->transactions.DrainAuditHistory(m_sourceRecoveryJobs, ProjectRoot(), m_mutations, m_durableFiles))
            LOG_ERROR("editor.source.review", "%s", "Source review history did not finish writing.");
        StopPrefabExternalWatch();
        static_cast<void>(ShutdownTerrainDocuments(true));
        ShutdownTerrainCook();
        static_cast<void>(ShutdownPrefabSettings(true));
        DetachWorldSourceOwner();
        if (m_worldBake->application)
            m_worldBake->application->Close();
        // Preview providers may borrow host project authority. Join them before any document/service retirement.
        if (m_assetPreviews)
            m_assetPreviews->Shutdown();
        m_pendingContentBrowserPreviews.clear();
        StopAudioPreview();
        m_prefabCancellation.RequestCancellation();
        RetirePrefabHierarchy();
        static_cast<void>(ShutdownCollisionSettings(true));
        (void)ShutdownGameplayModules();
    }

    /** @copydoc EditorWorkspaceController::ShutdownGameplayModules */
    Result<void> EditorWorkspaceController::ShutdownGameplayModules() {
        m_playSceneReplacement.reset();
        m_viewModel->replicationInspector.reset();
        m_playSession->RetireOnLeave(m_gameplayRegistry);
        m_pendingGameplayRegistry.reset();
        m_gameplayRegistry.reset();
        if (m_playSaveRetirement && m_playSaveRetirement->HasPending())
            return Result<void>::Success();  // Application holds the actual module owners until its post-join drain.
        return m_gameplayRetirements->Close();
    }

    /** @copydoc EditorWorkspaceController::CaptureExternalSceneComparison */
    Result<SceneDocumentComparisonRequest> EditorWorkspaceController::CaptureExternalSceneComparison() const {
        if (!m_defaultScenePath.has_value())
            return Result<SceneDocumentComparisonRequest>::Failure(MakeError(SceneComparisonUnavailable));
        return Result<SceneDocumentComparisonRequest>::Success({
            .absoluteProjectRoot = ProjectRoot(),
            .absoluteScenePath = *m_defaultScenePath,
            .document = SceneState().document.Snapshot(),
        });
    }

    void EditorWorkspaceController::UpdateFps(const float fps) {
        m_viewModel->fps = fps;
    }

    void EditorWorkspaceController::UpdateGameplaySources(const float elapsedSeconds) {
        UpdatePrefabSettingsProjection();
        if (m_prefabStagePending) {
            m_prefabStagePending = false;
            for (const auto &entry : m_prefabDocuments)
                if (entry->Instance() == m_activePrefabDocument)
                    ExtractPrefabStage(*entry);
            if (!m_prefabStagePending)
                RefreshPrefabDocuments();
        }
        RefreshSourceDocumentProjection();
        (void)m_gameplayRetirements->Drain();
        UpdateGameplayBuild(elapsedSeconds);
        if (m_nativeGameplayReloadQuarantined || m_gameplayRegistry == nullptr || m_playSession->UsesCookedDecisionExecution() ||
            !std::isfinite(elapsedSeconds) || elapsedSeconds <= 0.0F)
            return;
        m_gameplaySourceWatchElapsedSeconds += elapsedSeconds;
        if (m_gameplaySourceWatchElapsedSeconds < 0.5F)
            return;
        m_gameplaySourceWatchElapsedSeconds = 0.0F;
        const auto priorDecisionCatalog = m_gameplayRegistry->DecisionUsageMetadata();
        for (const ProjectGameplayDiagnostic &diagnostic : m_gameplayRegistry->ReloadChangedLuaSources())
            LOG_ERROR("editor.gameplay", "Lua reload kept the last working revision for '%s': %s",
                      WorkspacePathText(diagnostic.source).c_str(), diagnostic.error.message.c_str());
        // Metadata-only refreshes and failed Lua loads can change evidence independently of the behavior menu.
        m_viewModel->replicationInspector = m_gameplayRegistry->ReplicationProjection();
        if (priorDecisionCatalog != m_gameplayRegistry->DecisionUsageMetadata())
            RefreshAvailableBehaviorProjection();
        if (!m_gameplayRegistry->ConsumeNativeArtifactChange())
            return;
        if (m_playSession->IsActive()) {
            m_nativeGameplayReloadPending = true;
            return;
        }
        std::unique_ptr<ProjectGameplayRegistry> candidate = ProjectGameplayRegistry::Discover(ProjectRoot(), m_gameplayRetirements);
        if (candidate->HasBlockingDiagnostics()) {
            for (const ProjectGameplayDiagnostic &diagnostic : candidate->Diagnostics())
                LOG_ERROR("editor.gameplay", "Native reload kept the last working module for '%s': %s",
                          WorkspacePathText(diagnostic.source).c_str(), diagnostic.error.message.c_str());
            return;
        }
        m_gameplayRegistry = std::move(candidate);
        RefreshAvailableBehaviorProjection();
    }

    /** @copydoc EditorWorkspaceController::RefreshAssets */

    /** @copydoc EditorWorkspaceController::UpdateContentBrowser */

    std::string EditorWorkspaceController::Localized(const std::string_view key, const std::string_view fallback) const {
        return m_localization != nullptr ? m_localization->Get("editor", key) : std::string{fallback};
    }

    std::vector<SceneObjectId> EditorWorkspaceController::CollectExistingDeleteObjects(const std::vector<SceneObjectId> &objects,
                                                                                       std::string &singleName,
                                                                                       std::size_t &requestedCount) const {
        std::vector<SceneObjectId> requested;
        requested.reserve(objects.size());
        for (const SceneObjectId object : objects) {
            if (object.IsValid() && std::ranges::find(requested, object) == requested.end())
                requested.push_back(object);
        }
        requestedCount = requested.size();

        std::vector<SceneObjectId> existing;
        existing.reserve(requested.size());
        const std::span<const SceneObjectSnapshot> documentObjects = SceneState().document.Objects();
        for (const SceneObjectId object : requested) {
            const auto found = std::ranges::find(documentObjects, object, &SceneObjectSnapshot::id);
            if (found == documentObjects.end())
                continue;
            existing.push_back(object);
            if (existing.size() == 1)
                singleName = found->name;
        }
        return existing;
    }

    void EditorWorkspaceController::HandleDeleteSelectedObjects(const std::vector<SceneObjectId> &objects) {
        std::string singleName;
        std::size_t requestedCount = 0;
        std::vector<SceneObjectId> existing = CollectExistingDeleteObjects(objects, singleName, requestedCount);
        const std::size_t skipped = requestedCount - existing.size();
        if (existing.empty()) {
            m_notifications.Publish("scene", NotificationSeverity::Warning,
                                    Localized("workspace.hierarchy.delete_blocked", "Selected objects cannot be deleted."),
                                    Localized("workspace.hierarchy.delete_failed_title", "Delete failed"), "scene_delete_blocked");
            return;
        }

        Result<SceneCommandResult> result = SceneState().commands.Execute(DeleteSceneObjectsCommand{existing});
        if (result.HasError()) {
            HandleDocumentCommandResult(result, "Delete selected objects");
            m_notifications.Publish("scene", NotificationSeverity::Error,
                                    Localized("workspace.hierarchy.delete_blocked", "Selected objects cannot be deleted."),
                                    Localized("workspace.hierarchy.delete_failed_title", "Delete failed"), "scene_delete_failed");
            return;
        }
        const bool committed = result.Value().committed;
        HandleDocumentCommandResult(result, "Delete selected objects");
        if (!committed)
            return;

        std::string message;
        NotificationSeverity severity = NotificationSeverity::Success;
        if (skipped > 0) {
            message =
                Localized("workspace.hierarchy.delete_partial", "{deletedCount} objects deleted, {skippedCount} could not be deleted.");
            message = ReplaceMessageToken(std::move(message), "{deletedCount}", std::to_string(existing.size()));
            message = ReplaceMessageToken(std::move(message), "{skippedCount}", std::to_string(skipped));
            severity = NotificationSeverity::Warning;
        } else if (existing.size() == 1) {
            message = Localized("workspace.hierarchy.delete_success_single", "\"{name}\" deleted.");
            message = ReplaceMessageToken(std::move(message), "{name}", singleName);
        } else {
            message = Localized("workspace.hierarchy.delete_success_multiple", "{count} objects deleted.");
            message = ReplaceMessageToken(std::move(message), "{count}", std::to_string(existing.size()));
        }
        m_notifications.Publish("scene", severity, std::move(message),
                                Localized("workspace.hierarchy.delete_success_title", "Objects deleted"), "scene_delete_result");
    }

}  // namespace Horo::Editor
