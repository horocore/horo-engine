#include "EditorWorkspaceScreen.h"

#include "EditorPlaySceneHost.h"
#include "EditorPlayState.h"
#include "EditorPlayXrHost.h"
#include "EditorWorkspaceController.h"
#include "Horo/Application/GameplayBuildService.h"
#include "Horo/Application/GameplayTestService.h"
#include "Horo/Application/NetworkDebugger.h"
#include "Horo/Assets/AssetImporter.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Editor/CollisionProjectSettingsSession.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorMicrophoneControls.h"
#include "Horo/Editor/EditorModalHost.h"
#include "Horo/Editor/EditorServiceRegistry.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/EditorSnackbarHost.h"
#include "Horo/Editor/EditorStatusBarModel.h"
#include "Horo/Editor/GuiLiveReload.h"
#include "Horo/Editor/GuiScreenHost.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Editor/ProjectOpenService.h"
#include "Horo/Editor/ScreenRegistry.h"
#include "Horo/Editor/UiInspectorResources.h"
#include "Horo/Editor/WorkspacePanelRegistry.h"
#include "Horo/Editor/XRSimulatorModel.h"
#include "Horo/Extensions/EditorActivityHost.h"
#include "Horo/Foundation/BuildOutputStore.h"
#include "Horo/Foundation/DataBus.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Foundation/Logging/StructuredLogStore.h"
#include "Horo/Foundation/OperationSnapshot.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/PlatformServices/PlatformDiagnostics.h"
#include "Horo/Runtime/FrameScheduler.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "docking/WorkspacePathText.h"
#include "editor/core/workspace/WorkspaceDockLayoutState.h"
#include "editor/document/EditorViewportSceneSnapshot.h"
#include "editor/renderer/EditorGuiRenderer.h"
#include "editor/renderer/EditorViewportRenderer.h"
#include "editor/screens/NavigationErrors.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserWorkspacePresentation.h"
#include "editor/screens/workspace/panels/global_dock/GlobalDockBuiltInPanes.h"
#include "editor/screens/workspace/panels/input_mapping/InputGyroscopeEditor.h"
#include "editor/screens/workspace/panels/inspector/InspectorPanel.h"
#include "editor/screens/workspace/prefab/workspace/PrefabWorkspaceDocumentRequest.h"
#include "editor/screens/workspace/source/SourceWorkspacePresentation.h"
#include "editor/screens/workspace/ui_canvas/UiCanvasWorkspaceAction.h"
#include "editor/source_editor/SourceReviewOverlay.h"
#include "screen/EditorWorkspaceInputRouting.h"

#include <algorithm>
#include <imgui.h>
#include <optional>
#include <utility>

namespace Horo::Editor::WorkspaceScreenDetail {
    namespace {
        /** @brief Retrieves the built-in Inspector's request only when its command won the current draw. */
        std::optional<NavigationInspectorRequest> TakeNavigationInspectorRequest(const WorkspacePanelRegistry &registry) {
            for (const auto &panel : registry.GetAllPanels())
                if (auto *inspector = dynamic_cast<InspectorPanel *>(panel.get()))
                    return inspector->TakeNavigationInspectorRequest();
            return std::nullopt;
        }
    }  // namespace

    /** @copydoc WorkspaceInputState::ConsumeGameplay */
    std::span<const Gameplay::GameplayInputAction> WorkspaceInputState::ConsumeGameplay(Input::SimulationTick tick) noexcept {
        const auto command = gameplayFrames.Consume(tick);
        auto &movement = gameplayActions_.front();
        movement.x = command.moveX;
        movement.y = command.moveY;
        movement.down = command.moveDown;
        movement.pressed = command.movePressed;
        movement.released = command.moveReleased;
        const auto actions = std::span{gameplayActions_};
        return command.interactPressed ? std::span<const Gameplay::GameplayInputAction>{actions} : actions.first(1);
    }

    /** @copydoc EditorWorkspaceScreen::EditorWorkspaceScreen */
    EditorWorkspaceScreen::EditorWorkspaceScreen(const EditorServiceRegistry &services, PackageWorkspaceAccess packages)
        : GuiScreen(kTextScope), packages_(std::move(packages)), host_(services.Get<GuiScreenHost>()), services_(services),
          modalHost_(services.Get<EditorModalHost>()), context_(services.GetConst<EditorGuiContext>()),
          contributions_{services.Get<WorkspacePanelRegistry>(), services.Get<EditorStatusItemRegistry>()},
          input_(services.Get<Input::InputRouter>()), xr_{.host = services.TryGet<IEditorPlayXrHost>(),
                                                          .simulator = services.TryGet<EditorSimulatorSelection>(),
                                                          .playerSelection = services.TryGetConst<EditorXrInputPlayerSelection>(),
                                                          .previewSelected = services.TryGetConst<EditorXrPreviewSelected>() != nullptr},
          view_(context_, contributions_.panels, services.Get<std::uintptr_t>(), input_.router, input_.context,
                services.TryGet<Extensions::EditorActivityHost>(), services.TryGet<IEditorGuiRenderer>()),
          viewportSceneState_(services.Get<EditorViewportSceneState>()), runtimeScene_(services.Get<Runtime::RuntimeSceneService>()),
          settings_(services.Get<EditorSettingsService>()), projectOpenService_(services.Get<ProjectOpenService>()),
          panelServices_{
              .xrSimulator = services.TryGet<XRSimulatorModel>(),
              .guiRenderer = services.TryGet<IEditorGuiRenderer>(),
              .viewportRenderer = services.TryGet<IEditorViewportRenderer>(),
              .logQuery = services.TryGetConst<Log::IStructuredLogQuery>(),
              .buildOutputQuery = services.TryGetConst<IBuildOutputQuery>(),
              .gameplayBuilds = services.TryGetConst<Application::GameplayBuildService>(),
              .gameplayTests = services.TryGet<Application::GameplayTestService>(),
              .operationQuery = services.TryGetConst<IOperationQuery>(),
              .operationControl = services.TryGet<IOperationControl>(),
              .networkDebuggerQuery = services.TryGetConst<Application::INetworkDebuggerQuery>(),
              .networkDebuggerControl = services.TryGet<Application::INetworkDebuggerControl>(),
              .platformDiagnostics = services.TryGet<PlatformServices::IPlatformDiagnostics>(),
          },
          projectServices_{
              .assetRegistry = services.TryGet<Assets::AssetRegistry>(),
              .collisionInventory = services.TryGet<CollisionInventoryEvidence>(),
              .collisionActivation = services.TryGet<CollisionActivationEvidence>(),
              .previewCollisionReceipt = services.TryGetConst<EditorPreviewCollisionReceiptSource>(),
              .importerCatalog = services.TryGetConst<Assets::AssetImporterCatalogSnapshot>(),
              .mutations = services.TryGet<ProjectMutationCoordinator>(),
              .durableFiles = services.TryGet<DurableFileSystem>(),
          } {}

    /** @copydoc EditorWorkspaceScreen::Id */
    ScreenId EditorWorkspaceScreen::Id() const {
        return static_cast<ScreenId>(GuiRouteKind::EditorWorkspace);
    }

    /** @copydoc EditorWorkspaceScreen::OnEnter */
    Result<void> EditorWorkspaceScreen::OnEnter(const GuiRoute &route) {
        if (!std::holds_alternative<EditorWorkspaceRouteParameters>(route.parameters)) {
            return Result<void>::Failure(MakeError(NavigationErrors::InvalidRouteParameters));
        }
        const auto &params = std::get<EditorWorkspaceRouteParameters>(route.parameters);
        auto reserved = projectOpenService_.ReserveSession(params.session);
        if (reserved.HasError()) {
            return Result<void>::Failure(reserved.ErrorValue());
        }
        ProjectSessionActivationLease activation = std::move(reserved).Value();
        const std::filesystem::path &projectRoot = activation.Candidate().projectRoot;

        if (auto initialized = InitializeController(projectRoot); initialized.HasError())
            return initialized;
        sourceCommands_.BeginSession();
        workspaceControllerLifetime_ = std::make_shared<int>(0);
        snackbarHost_ = std::make_unique<EditorSnackbarHost>(controller_->DataBus());
        host_.SetCurrentProjectRoot(controller_->ProjectRoot());
        LoadProjectInputProfile(controller_->ProjectRoot());
        if (auto attached = AttachXrInput(); attached.HasError()) {
            RestoreWorkspaceInputProfile();
            input_.profilePaths.reset();
            return attached;
        }
        RestoreExtensionWorkspace();
        viewportSceneState_.Replace(controller_->ViewportScene());
        publishedRevisions_.scene = controller_->ViewportScene().documentRevision;
        publishedRevisions_.selection = controller_->CurrentSelectionRevision();
        publishedRevisions_.viewport = controller_->CurrentViewportRevision();
        publishedRevisions_.viewportScene = controller_->CurrentViewportSceneRevision();
        LOG_INFO("editor.workspace", "EditorWorkspaceScreen entered for '%s'", controller_->ViewModel().projectRoot.c_str());

        const auto &surfaces = activation.Candidate().surfaces;
        AttachWorkspacePanels(surfaces.settings ? std::string_view{surfaces.settings->Input().projectId} : std::string_view{});
        const std::string projectIdentity = surfaces.settings ? surfaces.settings->Input().projectId : std::string{};
        UpdateStatusItems();
        const auto platformSources = activation.Candidate().platformServices;
        if (auto committed = activation.Commit(); committed.HasError()) {
            contributions_.panels.DetachAll();
            agentProjectFiles_.reset();
            agentProjectReadIdentity_.clear();
            DetachXrInput();
            RestoreWorkspaceInputProfile();
            input_.profilePaths.reset();
            viewportSceneState_.Clear();
            controller_.reset();
            return committed;
        }
        platformSources_ = platformSources;
        settings_.SetInputProfilePaths(input_.profilePaths);
        AttachWorkspaceCommands(projectIdentity);
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceScreen::NavigationSettings */
    Result<NavigationProjectSettingsSession *> EditorWorkspaceScreen::NavigationSettings() {
        return controller_ ? controller_->NavigationSettings() : Result<NavigationProjectSettingsSession *>::Success(nullptr);
    }

    /** @copydoc GuiScreen::PrefabSettings */
    Result<std::shared_ptr<PrefabProjectSettingsSession>> EditorWorkspaceScreen::PrefabSettings() {
        return controller_ ? controller_->PrefabSettings() : Result<std::shared_ptr<PrefabProjectSettingsSession>>::Success(nullptr);
    }

    /** @copydoc EditorWorkspaceScreen::RevealSavedRecording */
    void EditorWorkspaceScreen::RevealSavedRecording() {
        if (!context_.microphoneRecorder)
            return;
        const auto id = context_.microphoneRecorder->TakeSavedRecording();
        if (!id)
            return;
        for (const auto &panel : contributions_.panels.GetAllPanels()) {
            auto *dock = dynamic_cast<GlobalDockPanel *>(panel.get());
            if (!dock)
                continue;
            if (const auto path = controller_->RevealRecordedAsset(*id); path && RevealGlobalDockAsset(*dock, *path)) {
                EditorWorkspaceViewCommandData command;
                controller_->StagePanelActivation(dock->GetId(), dock->GetDefaultDockArea(), command);
                controller_->ProcessCommand(command);
            }
            return;
        }
    }

    /** @copydoc EditorWorkspaceScreen::OnUpdate */
    void EditorWorkspaceScreen::OnUpdate(float dt) {
        PumpWorkspaceCommands();
        if (panelServices_.gameplayTests)
            panelServices_.gameplayTests->Poll();
        if (controller_) {
            while (const auto destination = view_.UpdateExtensionActivities())
                controller_->ProcessCommand({.command = EditorWorkspaceViewCommand::ChangeActivePanel,
                                             .targetIndex = static_cast<int>(*destination),
                                             .stringPayload = std::string{}});
            controller_->ReconcileAudioPreview();
            controller_->UpdatePlayPresentation(dt);
            if (packages_.pump || packages_.activationTrustRequired || packages_.decisionCatalog) {
                const auto &model = controller_->ViewModel();
                const auto &root = controller_->ProjectRoot();
                const auto boundary = model.playState == EditorPlayState::Idle || model.playState == EditorPlayState::Failed
                                          ? Packages::PackageActivationBoundary::Quiescent
                                          : Packages::PackageActivationBoundary::Running;
                if (packages_.pump)
                    static_cast<void>(packages_.pump(root, boundary));
                if (packages_.decisionCatalog && packages_.acquireDecisionNodes) {
                    const auto catalog = packages_.decisionCatalog(root);
                    if (catalog != packageDecisionCatalog_) {
                        std::shared_ptr<const ProjectPackageDecisionNodeSource> nodes;
                        if (catalog) {
                            nodes = std::make_shared<const ProjectPackageDecisionNodeSource>(
                                [acquire = packages_.acquireDecisionNodes, root, stamp = *catalog] {
                                return acquire(root, stamp);
                            });
                        }
                        controller_->SetPackageDecisionNodeSource(std::move(nodes));
                        packageDecisionCatalog_ = catalog;
                    }
                }
                controller_->SetDecisionPackageActivationTrustRequired(controller_->HasActiveDecisionGraphDocument() &&
                                                                       packages_.activationTrustRequired &&
                                                                       packages_.activationTrustRequired(root));
            }
            controller_->UpdateNavigationSettingsProjection();
            controller_->UpdateUiCanvasResources();
            const auto preferences = settings_.Snapshot();
            controller_->UpdateAutosave(dt, preferences.settings.autoSaveIntervalMinutes);
            controller_->UpdateSourceAutosave(dt, preferences.settings.codeEditor.autoSaveDelaySeconds);
            controller_->UpdateSourceLanguage();
            controller_->UpdateExternalSceneWatch(dt);
            controller_->UpdateGameplaySources(dt);
            if (projectServices_.assetRegistry != nullptr) {
                controller_->RefreshAssets(projectServices_.assetRegistry->Snapshot());
            }
            RevealSavedRecording();
            controller_->UpdateBlackboardUsageReview();
            controller_->UpdateWorldBake();
            controller_->UpdateTerrainCook();
            controller_->UpdateContentBrowser();
            controller_->SetCameraShakeScale(viewportSceneState_.CameraShakeScale());
            if (auto preview = controller_->SynchronizeRuntimeScenePreview(viewportSceneState_.CameraCrossFadeCapacity());
                preview.HasError()) {
                viewportSceneState_.SetCameraPreviewError(std::move(preview).ErrorValue());
            }
            if (xr_.attached && xr_.previewSelected)
                controller_->ReconcileEditorXrPreview();
            controller_->UpdateEnvironmentQueryPreview();
            controller_->UpdateFps(ImGui::GetIO().Framerate);
            ReconcileEditorDiagnostics();
        }
    }

    /** @copydoc EditorWorkspaceScreen::OnInputSnapshot */
    void EditorWorkspaceScreen::OnInputSnapshot() {
        ObserveXrPlayState();
        if (!controller_ || (controller_->ViewModel().playState != EditorPlayState::Playing &&
                             controller_->ViewModel().playState != EditorPlayState::Paused)) {
            input_.gameplayFrames.Reset();
            return;
        }
        const auto player = xr_.attached && xr_.playerSelection ? std::optional{xr_.playerSelection->player} : std::nullopt;
        input_.gameplayFrames.Capture(input_.router, input_.context, player);
    }

    /** @copydoc EditorWorkspaceScreen::OnFixedUpdate */
    void EditorWorkspaceScreen::OnFixedUpdate(const std::uint64_t simulationTick, const double fixedDeltaSeconds) {
        if (!controller_ || (controller_->ViewModel().playState != EditorPlayState::Playing &&
                             controller_->ViewModel().playState != EditorPlayState::Paused)) {
            return;
        }
        controller_->UpdatePlayFixed(input_.ConsumeGameplay(simulationTick), fixedDeltaSeconds);
        PublishViewportSceneIfChanged();
    }

    Result<void> EditorWorkspaceScreen::BindRuntimeDispatch(const Runtime::RuntimeDispatchSource &source) {
        if (!controller_)
            return Result<void>::Failure(MakeError(NavigationErrors::HostNotStarted));
        return controller_->BindPlayRuntimeDispatch(source);
    }

    Result<void> EditorWorkspaceScreen::OnRuntimeFixedUpdate(const Runtime::FixedStepContext &context) {
        if (!controller_ || (controller_->ViewModel().playState != EditorPlayState::Playing &&
                             controller_->ViewModel().playState != EditorPlayState::Paused))
            return Result<void>::Success();
        controller_->UpdatePlayFixed(input_.ConsumeGameplay(context.simulationTick), context);
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceScreen::OnRuntimeSceneCutoff */
    void EditorWorkspaceScreen::OnRuntimeSceneCutoff(const Runtime::FrameContext &context) {
        if (controller_)
            controller_->UpdatePlaySceneCutoff(context);
    }

    Result<void> EditorWorkspaceScreen::PrepareRuntimeFixedCommit(const Runtime::FixedStepContext &context) {
        if (controller_)
            controller_->PreparePlayFixedCommit(context);
        return Result<void>::Success();
    }

    void EditorWorkspaceScreen::CommitRuntimeFixedUpdate(const Runtime::FixedStepContext &context) noexcept {
        if (controller_)
            controller_->CommitPlayFixedUpdate(context);
    }

    void EditorWorkspaceScreen::AbortRuntimeFixedUpdate(const Runtime::FixedStepContext &context) noexcept {
        if (controller_)
            controller_->AbortPlayFixedUpdate(context);
    }

    /** @copydoc EditorWorkspaceScreen::Draw */
    void EditorWorkspaceScreen::Draw(const GuiContentRegion &contentRegion) {
        if (!controller_) {
            return;
        }

        using enum EditorWorkspaceViewCommand;
        EditorWorkspaceViewCommandData command;
        controller_->RefreshWorldDocumentProjection();
        ReconcileEditorDiagnostics();
        GuiLive::Invoke<&EditorWorkspaceView::Draw>(context_.theme.liveReload, view_, controller_->ViewModel(), command, contentRegion);
        const auto canvasAction = view_.TakeUiCanvasWorkspaceAction();
        controller_->SetPlayDecisionInspectorVisibility(command.visiblePlayDecisionInspector);

        if (command.command == None && !command.menuInvocation.has_value()) {
            sourceCommands_.RouteInput(input_.router, input_.context, *controller_, command);
        }

        if (command.menuInvocation.has_value()) {
            host_.DispatchMenuInvocation(*command.menuInvocation);
        }

        const auto navigationRequest =
            command.command == UpdateNavigationComponents ? TakeNavigationInspectorRequest(contributions_.panels) : std::nullopt;
        DispatchWorkspaceCommand(command, command.command == UiCanvas ? &canvasAction : nullptr,
                                 navigationRequest ? &*navigationRequest : nullptr);
        PublishViewportSceneIfChanged();
        DrawWorkspaceSnackbar();

        UpdateStatusItems();
    }

    /** @brief Route captured source creation commands through their exclusive transient workflows. */
    bool EditorWorkspaceScreen::TryOpenCreationModal(const EditorWorkspaceViewCommandData &command) {
        using enum EditorWorkspaceViewCommand;
        if (command.command == OpenGyroscopeBinding && command.gyroscopeBinding) {
            const auto opened = modalHost_.OpenRoot(MakeGyroscopeBindingModal(context_, input_.router, *command.gyroscopeBinding));
            if (opened.HasError())
                LOG_WARN("editor.input", "Gyroscope editor could not open: %s", opened.ErrorValue().message.c_str());
            return true;
        }
        if (command.command == CreatePrefabFromSelection && command.objectPayload) {
            OpenPrefabCreationModal(*command.objectPayload);
            return true;
        }
        if (command.command == CreateTerrainLayerSet || command.command == CreateTerrainFoliageType) {
            OpenTerrainAssetCreationModal(command);
            return true;
        }
        if (command.command == CreateLuaBehavior || command.command == CreateNativeBehavior) {
            const auto kind = command.command == CreateNativeBehavior ? GameplayBehaviorKind::Native : GameplayBehaviorKind::Lua;
            const auto directory = command.stringPayload.value_or(controller_->ViewModel().ContentBrowser().directory.absoluteCurrentPath);
            OpenGameplayBehaviorModal(kind, directory);
            return true;
        }
        return false;
    }

    /** @brief Resolve document-specific decisions before the controller receives an ordinary source command. */
    bool EditorWorkspaceScreen::TryOpenDocumentModal(const EditorWorkspaceViewCommandData &command) {
        using enum EditorWorkspaceViewCommand;
        if (command.command == OpenCreateWorldLayer && command.worldDocumentFence) {
            OpenWorldLayerCreation(*command.worldDocumentFence);
            return true;
        }
        if (command.command == OpenPlayTopologyProfiles) {
            OpenPlayTopologyProfilesModal();
            return true;
        }
        if (command.command == PrefabDocument && command.prefabDocument) {
            const auto &request = *command.prefabDocument;
            if (request.action == PrefabDocumentAction::CompareExternal) {
                OpenPrefabExternalComparison(request.fence);
                return true;
            }
            if (request.action == PrefabDocumentAction::SaveAs && !request.saveDestination) {
                SavePrefabAs(request.fence);
                return true;
            }
        }
        if (command.command == ReviewPrefabApplyRecovery) {
            OpenPrefabApplyRecovery(command.prefabApplyRecovery);
            return true;
        }
        if (command.command == CompareExternalScene) {
            OpenSceneComparison();
            return true;
        }
        if (command.command == CloseWorkspaceDocument)
            return sourceCommands_.OpenCloseModal(*controller_, command, modalHost_, context_);
        return false;
    }

    /** @brief Preserve controller command authority and navigate only after the requested workspace transition. */
    void EditorWorkspaceScreen::DispatchWorkspaceCommand(const EditorWorkspaceViewCommandData &command,
                                                         const UiCanvasWorkspaceAction *canvasAction,
                                                         const NavigationInspectorRequest *navigationRequest) {
        using enum EditorWorkspaceViewCommand;
        if (command.command == None)
            return;
        if (command.command == BindXrSimulator || command.command == ReleaseXrSimulator) {
            SetSimulatorEnabled(command.command == BindXrSimulator);
            return;
        }
        if (command.command == ReviewSourceProposal) {
            const auto &documents = controller_->ViewModel().Source().documents;
            if (command.sourceReview &&
                std::ranges::any_of(documents,
                                    [&](const auto &source) {
                return source.SharesStateWith(command.sourceReview->Source());
            }) &&
                view_.StageSourceReview(command.sourceReview))
                controller_->ProcessCommand(
                    {.command = FocusWorkspaceDocument, .documentInstance = command.sourceReview->Source().Identity().instance});
            return;
        }
        if (!TryOpenDocumentModal(command) && !TryOpenCreationModal(command))
            controller_->ProcessCommand(command, canvasAction, navigationRequest);
        ReconcileEditorDiagnostics();
        if (command.command == ReturnToWelcome)
            static_cast<void>(host_.Navigate(GuiRoute{GuiRouteKind::Welcome, WelcomeRouteParameters{}}));
    }

    /** @brief Consume snackbar actions independently of source command and modal routing. */
    void EditorWorkspaceScreen::DrawWorkspaceSnackbar() {
        if (!snackbarHost_)
            return;
        const auto action =
            GuiLive::Invoke<&EditorSnackbarHost::Draw>(context_.theme.liveReload, *snackbarHost_, context_, ImGui::GetIO().DeltaTime);
        if (action && action->actionId == "open_logs")
            controller_->ProcessCommand(EditorWorkspaceViewCommandData{.command = EditorWorkspaceViewCommand::ChangeActivePanel,
                                                                       .stringPayload = "horo.global_dock"});
    }

    /** @copydoc EditorWorkspaceScreen::CollectActivePanelIds */
    void EditorWorkspaceScreen::CollectActivePanelIds(std::vector<std::string_view> &output) const {
        if (!controller_) {
            return;
        }
        const auto &dock = controller_->ViewModel().DockLayout();
        const auto append = [&output](const std::string &panelId) {
            if (!panelId.empty()) {
                output.push_back(panelId);
            }
        };
        append(dock.left.full);
        append(dock.right.full);
        append(dock.left.first);
        append(dock.left.second);
        append(dock.right.first);
        append(dock.right.second);
        append(dock.bottom.full);
        append(dock.bottom.first);
        append(dock.bottom.second);
        append(dock.activeDocumentPanelId);
    }

    /** @copydoc EditorWorkspaceScreen::CollisionSettings */
    Result<std::shared_ptr<CollisionProjectSettingsSession>> EditorWorkspaceScreen::CollisionSettings() {
        return controller_ ? controller_->CollisionSettings() : GuiScreen::CollisionSettings();
    }

    /** @copydoc WorkspaceSourceDocumentCommands::BeginSession */
    void WorkspaceSourceDocumentCommands::BeginSession() {
        closeLifetime_ = std::make_shared<int>(0);
    }

    /** @copydoc WorkspaceSourceDocumentCommands::EndSession */
    void WorkspaceSourceDocumentCommands::EndSession() {
        closeLifetime_.reset();
    }

    /** @copydoc WorkspaceSourceDocumentCommands::RouteInput */
    void WorkspaceSourceDocumentCommands::RouteInput(Input::InputRouter &router, const Input::InputContextToken &inputContext,
                                                     const EditorWorkspaceController &controller,
                                                     EditorWorkspaceViewCommandData &command) const {
        RouteWorkspaceInputAction(router, inputContext, controller.ViewModel(), command, controller.HasActivePCGDocument(),
                                  {ImGui::GetIO().WantTextInput,
                                   ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)});
    }

    /** @copydoc EditorWorkspaceScreen::PublishViewportSceneIfChanged */
    void EditorWorkspaceScreen::PublishViewportSceneIfChanged() {
        if (!controller_) {
            return;
        }
        const DocumentRevision documentRevision = controller_->ViewportScene().documentRevision;
        const SelectionRevision selectionRevision = controller_->CurrentSelectionRevision();
        const ViewportRevision viewportRevision = controller_->CurrentViewportRevision();
        const std::uint64_t viewportSceneRevision = controller_->CurrentViewportSceneRevision();
        if (documentRevision == publishedRevisions_.scene && selectionRevision == publishedRevisions_.selection &&
            viewportRevision == publishedRevisions_.viewport && viewportSceneRevision == publishedRevisions_.viewportScene) {
            return;
        }
        viewportSceneState_.Replace(controller_->ViewportScene());
        publishedRevisions_.scene = documentRevision;
        publishedRevisions_.selection = selectionRevision;
        publishedRevisions_.viewport = viewportRevision;
        publishedRevisions_.viewportScene = viewportSceneRevision;
    }

    /** @copydoc EditorWorkspaceScreen::UpdateStatusItems */
    void EditorWorkspaceScreen::UpdateStatusItems() {
        if (!controller_) {
            return;
        }
        const EditorWorkspaceViewModel &viewModel = controller_->ViewModel();
        static_cast<void>(
            contributions_.statusItems
                .Update("horo.status.document",
                        EditorStatusItemContent{.iconResourceId = "horo.status.document",
                                                .label = context_.localization.Get("editor", viewModel.isDirty ? "status.document.unsaved"
                                                                                                               : "status.document.saved"),
                                                .tone = viewModel.isDirty ? EditorStatusItemTone::Warning : EditorStatusItemTone::Success,
                                                .available = true}));
        static_cast<void>(
            contributions_.statusItems
                .Update("horo.status.selection",
                        EditorStatusItemContent{.value = context_.localization.Get("editor", viewModel.primarySelection.has_value()
                                                                                                 ? "status.selection.one"
                                                                                                 : "status.selection.none"),
                                                .available = true}));
    }

}  // namespace Horo::Editor::WorkspaceScreenDetail

namespace Horo::Editor {
    void RegisterEditorWorkspaceScreen(ScreenRegistry &registry, PackageWorkspaceAccess packages) {
        registry.Register(GuiRouteKind::EditorWorkspace,
                          [packages = std::move(packages)](const EditorServiceRegistry &services, const GuiRoute &) {
            return std::make_unique<WorkspaceScreenDetail::EditorWorkspaceScreen>(services, packages);
        });
    }
}  // namespace Horo::Editor
