#include "../docking/WorkspacePathText.h"
#include "EditorPlayState.h"
#include "EditorPlayXrHost.h"
#include "Horo/Application/GameplayBuildService.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/NotificationService.h"
#include "Horo/Foundation/BuildOutputStore.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Runtime/FrameScheduler.h"
#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"
#include "Horo/Runtime/Scene/RuntimeSceneView.h"
#include "editor/core/prefab/hierarchy/PrefabHierarchyTarget.h"
#include "editor/core/workspace/WorkspaceDockLayoutState.h"
#include "editor/document/EditorViewportSceneExtractor.h"
#include "editor/document/RuntimeSceneConversion.h"
#include "editor/gameplay/EditorPlayInspection.h"
#include "editor/gameplay/EditorPlaySessionController.h"
#include "editor/gameplay/ProjectGameplayRegistry.h"
#include "editor/project_model/EditorViewportModel.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/ai/decisions/EditorWorkspaceDecisionAuthoringState.h"
#include "editor/screens/workspace/docking/BuildDiagnosticNavigation.h"
#include "editor/screens/workspace/gameplay/EditorWorkspaceGameplayToolingState.h"
#include "editor/screens/workspace/gameplay/PlayWorkspaceInspection.h"
#include "editor/screens/workspace/panels/viewport/visualizers/light/ViewportLightPresentation.h"
#include "editor/screens/workspace/scene/EditorWorkspaceSceneDocumentState.h"
#include "editor/screens/workspace/sequence/SequenceSceneRecording.h"
#include "editor/screens/workspace/viewport/EditorWorkspaceViewportPublication.h"

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>

namespace Horo::Editor {
    namespace {
        /** @brief Maps session lifecycle to the workspace view before the XR handoff override. */
        [[nodiscard]] EditorPlayState ProjectPlaySessionState(const EditorPlaySessionState state, const EditorPlayState current) noexcept {
            switch (state) {
                case EditorPlaySessionState::Idle:
                    return EditorPlayState::Idle;
                case EditorPlaySessionState::Starting:
                case EditorPlaySessionState::Reloading:
                    return EditorPlayState::Starting;
                case EditorPlaySessionState::Playing:
                    return EditorPlayState::Playing;
                case EditorPlaySessionState::Paused:
                    return EditorPlayState::Paused;
                case EditorPlaySessionState::Stopping:
                    return EditorPlayState::Stopping;
                case EditorPlaySessionState::Failed:
                    return EditorPlayState::Failed;
            }
            return current;
        }

        [[nodiscard]] Math::Transform ResolveRuntimeEntityTransform(const Runtime::RuntimeSceneView &runtimeView,
                                                                    const Runtime::RuntimeEntityView &entity) {
            if (!entity.authoredObject.has_value())
                return *entity.localTransform;
            const Result<SceneObjectWorldTransforms> world =
                ResolveSceneObjectWorldTransforms(runtimeView, SceneObjectId{entity.authoredObject->value});
            if (world.HasError())
                return *entity.localTransform;
            if (const Result<Math::Transform> decomposed = Math::TryDecomposeAffineTRS(world.Value().localToWorld); decomposed.HasValue()) {
                return decomposed.Value();
            }
            return *entity.localTransform;
        }
    }  // namespace

    /** @copydoc EditorWorkspaceController::SelectXrPlayHost */
    void EditorWorkspaceController::SelectXrPlayHost(IEditorPlayXrHost *host) noexcept {
        if (m_selectedXrPlayHost != host) {
            m_waitingForXrPreviewRetirement = false;
            m_xrPreviewHandoffError.reset();
        }
        m_selectedXrPlayHost = host;
        m_viewModel->playViewSource = host ? EditorPlayViewSource::SelectedXr : EditorPlayViewSource::AuthoredCamera;
    }

    Application::GameplayBuildRequest EditorWorkspaceController::MakeGameplayBuildRequest() const {
        return Application::GameplayBuildRequest{
            .projectRoot = ProjectRoot(),
            .environment = m_gameplayTooling->buildEnvironment,
        };
    }

    bool EditorWorkspaceController::HasNativeGameplaySources() const {
        const std::filesystem::path sourceRoot = ProjectRoot() / "source" / "gameplay";
        std::error_code error;
        if (!std::filesystem::is_directory(sourceRoot, error))
            return false;
        std::filesystem::recursive_directory_iterator iterator{sourceRoot, error};
        const std::filesystem::recursive_directory_iterator end;
        while (iterator != end && !error) {
            const std::filesystem::directory_entry entry = *iterator;
            iterator.increment(error);
            if (!entry.is_regular_file(error))
                continue;
            const std::string extension = WorkspacePathText(entry.path().extension());
            if (extension == ".c" || extension == ".cc" || extension == ".cpp" || extension == ".cxx" || extension == ".ixx" ||
                extension == ".cppm")
                return true;
        }
        return false;
    }

    void EditorWorkspaceController::StartGameplayBuild(const bool playWhenReady) {
        auto &tooling = *m_gameplayTooling;
        LOG_INFO("editor.gameplay", "StartGameplayBuild requested (playWhenReady=%s, project='%s').", playWhenReady ? "true" : "false",
                 m_viewModel->projectRoot.c_str());
        if (tooling.builds == nullptr || tooling.buildEnvironment.gameplaySdkPackage.empty()) {
            LOG_ERROR("editor.gameplay", "Gameplay build failed to start: build service or SDK package is unavailable.");
            if (playWhenReady) {
                m_viewModel->playState = EditorPlayState::Failed;
                m_viewModel->playError = "Native gameplay build service is unavailable.";
            }
            return;
        }
        const Result<Application::GameplayBuildSessionId> started = tooling.builds->Start(MakeGameplayBuildRequest());
        if (started.HasError()) {
            LOG_ERROR("editor.gameplay", "Gameplay build service failed to start build: %s", started.ErrorValue().message.c_str());
            if (playWhenReady) {
                m_viewModel->playState = EditorPlayState::Failed;
                m_viewModel->playError = started.ErrorValue().message;
            }
            return;
        }
        tooling.workspaceBuildSession = started.Value();
        LOG_INFO("editor.gameplay", "Gameplay build session #%" PRIu64 " started.", *tooling.workspaceBuildSession);
        tooling.playAfterBuild = tooling.playAfterBuild || playWhenReady;
        if (playWhenReady) {
            InvalidateAgentViewport();
            m_prePlayDocumentPanelId = m_viewModel->DockLayout().activeDocumentPanelId;
            m_viewModel->DockLayout().activeDocumentPanelId = "horo.game";
            SyncPanelHost(WorkspaceDockArea::Document, "horo.game");
            m_viewModel->playState = EditorPlayState::Starting;
            m_viewModel->playError.clear();
        }
    }

    void EditorWorkspaceController::UpdateGameplayBuild(const float elapsedSeconds) {
        auto &tooling = *m_gameplayTooling;
        if (m_nativeBuildDebounceSeconds >= 0.0F && std::isfinite(elapsedSeconds) && elapsedSeconds > 0.0F) {
            m_nativeBuildDebounceSeconds -= elapsedSeconds;
            if (m_nativeBuildDebounceSeconds <= 0.0F) {
                m_nativeBuildDebounceSeconds = -1.0F;
                StartGameplayBuild(false);
            }
        }
        if (!tooling.workspaceBuildSession.has_value() || tooling.builds == nullptr)
            return;
        const std::optional<Application::GameplayBuildSnapshot> snapshot = tooling.builds->Query(*tooling.workspaceBuildSession);
        if (!snapshot.has_value())
            return;
        switch (snapshot->state) {
            case Application::GameplayBuildState::Succeeded: {
                LOG_INFO("editor.gameplay", "Gameplay build session #%" PRIu64 " succeeded.", *tooling.workspaceBuildSession);
                const bool startPlay = tooling.playAfterBuild;
                tooling.workspaceBuildSession.reset();
                tooling.playAfterBuild = false;
                RefreshGameplayRegistry();
                PrepareSourceLanguage();
                if (startPlay)
                    BeginPlaySession();
                break;
            }
            case Application::GameplayBuildState::Failed:
            case Application::GameplayBuildState::Cancelled:
            case Application::GameplayBuildState::TimedOut: {
                const std::string errorMsg = snapshot->error.has_value() ? snapshot->error->message : "Gameplay build failed.";
                const char *outcome = "timed out";
                if (snapshot->state == Application::GameplayBuildState::Failed)
                    outcome = "failed";
                else if (snapshot->state == Application::GameplayBuildState::Cancelled)
                    outcome = "was cancelled";
                LOG_ERROR("editor.gameplay", "Gameplay build session #%" PRIu64 " %s: %s", *tooling.workspaceBuildSession, outcome,
                          errorMsg.c_str());
                tooling.workspaceBuildSession.reset();
                if (tooling.playAfterBuild) {
                    tooling.playAfterBuild = false;
                    m_viewModel->playState = EditorPlayState::Failed;
                    m_viewModel->playError = errorMsg;
                }
                break;
            }
            default:
                break;
        }
    }

    void EditorWorkspaceController::StartPlaySession() {
        if (m_waitingForXrPreviewRetirement)
            return;
        m_xrPreviewHandoffError.reset();
        InvalidateAgentSceneSelection();
        LOG_INFO("editor.play_session", "StartPlaySession initiated for project '%s'.", m_viewModel->projectRoot.c_str());
        if (m_nativeGameplayReloadQuarantined) {
            m_viewModel->playState = EditorPlayState::Failed;
            m_viewModel->playError = MakeError(Gameplay::GameplayErrors::GameplayReloadRestartRequired).message;
            LOG_ERROR("editor.play_session", "%s", m_viewModel->playError.c_str());
            return;
        }
        if (HasNativeGameplaySources() &&
            (m_gameplayTooling->builds == nullptr || !m_gameplayTooling->builds->IsUpToDate(MakeGameplayBuildRequest()))) {
            LOG_INFO("editor.play_session", "Native gameplay build required before play. Starting gameplay build...");
            StartGameplayBuild(true);
            return;
        }
        RefreshGameplayRegistry();
        BeginPlaySession();
    }

    /** @copydoc EditorWorkspaceController::WaitForXrPreviewRetirement */
    bool EditorWorkspaceController::WaitForXrPreviewRetirement() {
        if (!m_selectedXrPlayHost)
            return true;
        auto retired = m_selectedXrPlayHost->RetireEditorPreview();
        if (retired.HasValue() && retired.Value()) {
            m_waitingForXrPreviewRetirement = false;
            return true;
        }
        m_waitingForXrPreviewRetirement = retired.HasValue();
        if (retired.HasError()) {
            m_xrPreviewHandoffError = std::move(retired).ErrorValue();
            LOG_ERROR("editor.xr", "XR Edit retirement failed: %s", m_xrPreviewHandoffError->message.c_str());
        }
        RefreshPlayStateProjection();
        return false;
    }

    void EditorWorkspaceController::BeginPlaySession() {
        if (!WaitForXrPreviewRetirement())
            return;
        InvalidateAgentSceneSelection();
        StopSequenceRecording(*m_viewModel);
        StopCameraCutPreview();
        LOG_INFO("editor.play_session", "Beginning play session for '%s'...", m_viewModel->projectRoot.c_str());
        if (m_gameplayRegistry == nullptr)
            m_gameplayRegistry = ProjectGameplayRegistry::Discover(ProjectRoot(), m_gameplayRetirements);
        if (m_gameplayRegistry->HasBlockingDiagnostics()) {
            const std::string diagMsg = m_gameplayRegistry->Diagnostics().front().error.message;
            LOG_ERROR("editor.play_session", "Play session blocked by gameplay diagnostic: %s", diagMsg.c_str());
            m_viewModel->playState = EditorPlayState::Failed;
            m_viewModel->playError = diagMsg;
            m_prePlayDocumentPanelId = m_viewModel->DockLayout().activeDocumentPanelId;
            m_viewModel->DockLayout().activeDocumentPanelId = "horo.game";
            SyncPanelHost(WorkspaceDockArea::Document, "horo.game");
            m_notifications.Publish("gameplay", NotificationSeverity::Error, diagMsg, "Play session blocked", "play_blocked", 0.0F,
                                    {{"Open logs", "open_logs"}});
            return;
        }

        m_prePlayDocumentPanelId = m_viewModel->DockLayout().activeDocumentPanelId;
        LoadDocumentAssetMeshes();  // Cold SAME cache preparation before the XR Scene participant captures exact leases.
        BindPlaySaveSources();
        const auto desktopView = m_mountedWorldPlaySelected ? EditorPlayViewSource::MountedWorld : EditorPlayViewSource::AuthoredCamera;
        const Result<void> started =
            m_playSession->Start(SceneState().document.Snapshot(), m_gameplayRegistry->Registry(), m_gameplayRegistry->Components(),
                                 m_playSceneFactory, m_triggerBinding,
                                 m_selectedXrPlayHost ? m_selectedXrPlayHost->ViewSource() : desktopView, m_selectedXrPlayHost,
                                 m_defaultScenePath ? m_defaultScenePath->lexically_relative(ProjectRoot()) : std::filesystem::path{},
                                 &m_viewportPublication->primitiveMeshes, {.decision = [this] {
            return m_gameplayRegistry->AcquireDecisionAuthoringGeneration();
        }, .perception = [this] {
            return m_gameplayRegistry->AcquirePlayPerceptionGeneration();
        }, .queryTests = [this] {
            return m_gameplayRegistry->AcquirePlayQueryTests();
        }});
        m_viewModel->DockLayout().activeDocumentPanelId = "horo.game";
        SyncPanelHost(WorkspaceDockArea::Document, "horo.game");
        if (started.HasError())
            LOG_ERROR("editor.play_mode", "Play Mode failed to start: %s", started.ErrorValue().message.c_str());
        RefreshPlayStateProjection();
        ReconcileAgentSceneReview();
        ExtractPlayViewportScene();
    }

    /** @copydoc EditorWorkspaceController::BindPlaySaveSources */
    void EditorWorkspaceController::BindPlaySaveSources() {
        auto bindings = m_gameplayRegistry->AcquireSaveBindings();
        if (bindings.HasError()) {
            m_playSession->ConfigureSaveError(bindings.ErrorValue());
            return;
        }
        m_playSession->ConfigureSaveBindings(std::move(bindings).Value());
    }

    void EditorWorkspaceController::StopPlaySession() {
        m_xrPreviewHandoffError.reset();
        if (m_waitingForXrPreviewRetirement) {
            m_waitingForXrPreviewRetirement = false;
            RefreshPlayStateProjection();
            return;
        }
        m_debugCapture.RetireScene();
        m_debugCaptureEntity.reset();
        m_playSession->Stop();
        RefreshCollisionActivation();
        m_nativeGameplayReloadPending = false;
        FinishStoppedGameplayRegistry();
        RefreshPlayStateProjection();
        m_viewModel->DockLayout().activeDocumentPanelId = m_prePlayDocumentPanelId.empty() ? "horo.viewport" : m_prePlayDocumentPanelId;
        SyncPanelHost(WorkspaceDockArea::Document, m_viewModel->DockLayout().activeDocumentPanelId);
        m_activeRuntimeRevision = {};
    }

    /** @copydoc EditorWorkspaceController::FinishStoppedGameplayRegistry */
    void EditorWorkspaceController::FinishStoppedGameplayRegistry() {
        if (m_playSession->State() != EditorPlaySessionState::Idle)
            return;
        if (m_pendingGameplayRegistry && !m_pendingGameplayRegistry->HasBlockingDiagnostics()) {
            m_gameplayRegistry = std::move(m_pendingGameplayRegistry);
            RefreshAvailableBehaviorProjection();
        } else {
            m_pendingGameplayRegistry.reset();
        }
    }

    void EditorWorkspaceController::RefreshPlayStateProjection() {
        const auto state = m_playSession->State();
        const bool leftPlaying = m_viewModel->playState == EditorPlayState::Playing && state != EditorPlaySessionState::Playing;
        if (m_debugCaptureEntity && state != EditorPlaySessionState::Playing) {
            m_debugCapture.RetireScene();
            m_debugCaptureEntity.reset();
        }
        RefreshCollisionActivation();
        m_viewModel->playState = ProjectPlaySessionState(state, m_viewModel->playState);
        if (m_waitingForXrPreviewRetirement)
            m_viewModel->playState = EditorPlayState::Starting;
        else if (m_xrPreviewHandoffError)
            m_viewModel->playState = EditorPlayState::Failed;
        if (leftPlaying)
            InvalidateAgentSceneSelection();
        else if (m_viewModel->playState != EditorPlayState::Idle)
            InvalidateAgentViewport();
        m_viewModel->playError.clear();
        if (m_xrPreviewHandoffError)
            m_viewModel->playError = m_xrPreviewHandoffError->message;
        else if (const auto &error = m_playSession->LastError())
            m_viewModel->playError = error->message;
        RefreshPlayDecisionProblem();
        const auto scene = m_playSession->SceneView();
        auto &inspection = m_viewModel->PlayInspection();
        const bool showingPlay = m_viewModel->playState == EditorPlayState::Playing || m_viewModel->playState == EditorPlayState::Paused;
        if (!showingPlay || !scene || !scene->IsCurrent()) {
            inspection.aiPolicy.reset();
            inspection.aiPolicyScene = {};
        } else if (inspection.aiPolicyScene != scene->RuntimeId()) {
            inspection.aiPolicy = m_playSession->ReadActiveAiPolicy();
            inspection.aiPolicyScene = scene->RuntimeId();
        }
        const auto selected = m_selection.Current().primary;
        const auto owner = scene && selected ? scene->Find(Runtime::SceneObjectId{selected->value}) : std::nullopt;
        m_playSession->RefreshAgentInspection(owner);
        RefreshLiveEnvironmentQueryPreview(owner);
        const auto history = m_playSession->AgentInspectionHistory();
        inspection.agents.assign(history.begin(), history.end());
        inspection.decisionDebug = m_playSession->ReadDecisionDebugState();
        inspection.decisionReload = m_playSession->ReadDecisionReloadRequest();
        inspection.decisionReloadOutcome =
            inspection.decisionReload ? m_playSession->ReadDecisionReloadOutcome(*inspection.decisionReload) : std::nullopt;
    }

    /** @copydoc EditorWorkspaceController::SetPlayDecisionInspectorVisibility */
    void EditorWorkspaceController::SetPlayDecisionInspectorVisibility(const std::optional<AI::AgentHandle> agent) {
        m_playSession->SetDecisionDebugView(agent);
        m_viewModel->PlayInspection().decisionDebug = m_playSession->ReadDecisionDebugState();
    }

    /** @copydoc EditorWorkspaceController::ProcessPlayInspectionCommand */
    bool EditorWorkspaceController::ProcessPlayInspectionCommand(const EditorWorkspaceViewCommandData &cmd) {
        switch (cmd.command) {
            case EditorWorkspaceViewCommand::ControlPlayDecision:
                if (cmd.playDecisionDebugCommand && m_playSession->ApplyDecisionDebugCommand(*cmd.playDecisionDebugCommand))
                    m_viewModel->PlayInspection().decisionDebug = m_playSession->ReadDecisionDebugState();
                return true;
            case EditorWorkspaceViewCommand::ReloadPlayDecision: {
                auto &inspection = m_viewModel->PlayInspection();
                if (!cmd.playDecisionReload || inspection.decisionReload != *cmd.playDecisionReload)
                    return true;
                const auto scene = m_playSession->SceneView();
                const auto selected = m_selection.Current().primary;
                if (!scene || !selected || scene->Find(Runtime::SceneObjectId{selected->value}) != cmd.playDecisionReload->owner)
                    return true;
                static_cast<void>(m_playSession->QueueDecisionReload(*cmd.playDecisionReload));
                inspection.decisionReload = m_playSession->ReadDecisionReloadRequest();
                inspection.decisionReloadOutcome =
                    inspection.decisionReload ? m_playSession->ReadDecisionReloadOutcome(*inspection.decisionReload) : std::nullopt;
                return true;
            }
            case EditorWorkspaceViewCommand::NavigatePlayDecisionProblem:
                if (cmd.playDecisionNavigation)
                    NavigatePlayDecisionProblem(*cmd.playDecisionNavigation);
                return true;
            case EditorWorkspaceViewCommand::NavigatePlayDecisionDiagnostic:
                NavigatePlayDecisionDiagnostic(cmd.playDecisionDiagnosticSequence);
                return true;
            case EditorWorkspaceViewCommand::NavigatePlayDecisionGraphProblem:
                if (cmd.playDecisionGraphNavigation)
                    NavigatePlayDecisionGraphProblem(*cmd.playDecisionGraphNavigation);
                return true;
            default:
                return false;
        }
    }

    /** @copydoc EditorWorkspaceController::ProcessPlayCommand */
    bool EditorWorkspaceController::ProcessPlayCommand(const EditorWorkspaceViewCommandData &cmd) {
        using Command = EditorWorkspaceViewCommand;
        auto result = Result<void>::Success();
        switch (cmd.command) {
            case Command::StartPlay:
                StartPlaySession();
                return true;
            case Command::StopPlay:
                StopPlaySession();
                return true;
            case Command::PausePlay:
                result = m_playSession->Pause();
                break;
            case Command::ResumePlay:
                result = m_playSession->Resume();
                break;
            case Command::StepPlay:
                result = m_playSession->Step();
                break;
            default:
                return false;
        }
        if (result.HasError())
            LOG_WARN("editor.play_mode", "%s", result.ErrorValue().message.c_str());
        RefreshPlayStateProjection();
        return true;
    }

    /** @copydoc EditorWorkspaceController::ResolvePlayDecisionProblemObject */
    std::optional<SceneObjectId> EditorWorkspaceController::ResolvePlayDecisionProblemObject(const AI::AgentId agent,
                                                                                             const Runtime::EntityRef owner) const {
        const auto state = m_playSession->State();
        if ((state != EditorPlaySessionState::Playing && state != EditorPlaySessionState::Paused) || !owner.IsValid() ||
            m_viewModel->playViewSource == EditorPlayViewSource::MountedWorld ||
            m_playSession->AuthoringRevision() != SceneState().document.Revision())
            return std::nullopt;
        const auto scene = m_playSession->SceneView();
        if (!scene || !scene->IsCurrent() || scene->RuntimeId() != owner.runtime)
            return std::nullopt;
        const auto entity = scene->Get(owner);
        if (entity.HasError() || !entity.Value().authoredObject || !entity.Value().components || !entity.Value().components->aiAgent ||
            entity.Value().components->aiAgent->agent != agent)
            return std::nullopt;
        const SceneObjectId object{entity.Value().authoredObject->value};
        if (!SceneState().document.Contains(object))
            return std::nullopt;
        return object;
    }

    /** @copydoc EditorWorkspaceController::RefreshPlayDecisionProblem */
    void EditorWorkspaceController::RefreshPlayDecisionProblem() {
        auto &inspection = m_viewModel->PlayInspection();
        auto &problem = inspection.decisionProblem;
        auto &targets = m_decisionAuthoring->playDiagnosticTargets;
        const auto scene = m_playSession->SceneView();
        const bool playing = m_viewModel->playState == EditorPlayState::Playing || m_viewModel->playState == EditorPlayState::Paused;
        if (!playing || !scene || !scene->IsCurrent()) {
            problem.reset();
            targets.clear();
            inspection.decisionGraphFocus.reset();
            inspection.decisionGraphUnavailable = false;
            inspection.decisionObjectAvailable = false;
            return;
        }
        if (problem && problem->scene != scene->RuntimeId()) {
            problem.reset();
            targets.clear();
        }
        if (auto captured = m_playSession->ReadDecisionProblem(); captured && captured->scene == scene->RuntimeId() && captured->tick > 0 &&
                                                                  captured->agent.IsValid() &&
                                                                  (!problem || captured->tick > problem->tick)) {
            problem = std::move(captured);
            inspection.decisionGraphFocus.reset();
            inspection.decisionGraphUnavailable = false;
            if (m_diagnosticOutput) {
                const auto &error = problem->error;
                const auto sequence = m_diagnosticOutput->AppendWithSequence(
                    {.severity = DiagnosticSeverityForError(error.severity).value_or(DiagnosticSeverity::Note),
                     .stage = std::string{PlayDecisionDiagnosticStage},
                     .code = DiagnosticCode{error.code.Value()},
                     .message = error.message});
                if (const auto oldest = PrunePlayDecisionDiagnosticTargets(); oldest && sequence >= *oldest) {
                    if (problem->graph.IsValid() && problem->node.IsValid())
                        targets.push_back({sequence, PlayDecisionGraphNavigationRequest{problem->scene, problem->tick, problem->agent,
                                                                                        problem->graph, problem->node}});
                    else if (!problem->graph.IsValid() && !problem->node.IsValid() && problem->entity && problem->entity->IsValid() &&
                             problem->entity->runtime == problem->scene)
                        targets.push_back({sequence, PlayDecisionNavigationRequest{problem->tick, problem->agent, *problem->entity}});
                }
            }
        }
        inspection.decisionObjectAvailable =
            problem && problem->entity && ResolvePlayDecisionProblemObject(problem->agent, *problem->entity).has_value();
    }

    /** @copydoc EditorWorkspaceController::PrunePlayDecisionDiagnosticTargets */
    std::optional<std::uint64_t> EditorWorkspaceController::PrunePlayDecisionDiagnosticTargets() {
        auto &targets = m_decisionAuthoring->playDiagnosticTargets;
        const auto oldest = m_diagnosticOutput ? m_diagnosticOutput->OldestRetainedSequence() : std::nullopt;
        if (!oldest) {
            targets.clear();
            return std::nullopt;
        }
        const auto first = std::ranges::lower_bound(targets, *oldest, {}, &DecisionAuthoringState::PlayDiagnosticTarget::sequence);
        targets.erase(targets.begin(), first);
        return oldest;
    }

    /** @copydoc EditorWorkspaceController::NavigatePlayDecisionDiagnostic */
    void EditorWorkspaceController::NavigatePlayDecisionDiagnostic(const std::uint64_t sequence) {
        constexpr auto message = "workspace.global_dock.build_output.source.invalid";
        const auto unavailable = [this, message] {
            m_viewModel->contentBrowserOperationError = message;
            if (m_localization)
                NotificationService{DataBus()}.Publish(PlayDecisionDiagnosticStage, NotificationSeverity::Warning,
                                                       m_localization->Get("editor", message), {}, message);
        };
        static_cast<void>(PrunePlayDecisionDiagnosticTargets());
        const auto &targets = m_decisionAuthoring->playDiagnosticTargets;
        const auto selected = std::ranges::lower_bound(targets, sequence, {}, &DecisionAuthoringState::PlayDiagnosticTarget::sequence);
        if (selected == targets.end() || selected->sequence != sequence) {
            unavailable();
            return;
        }
        const auto request = selected->request;
        if (const auto *graph = std::get_if<PlayDecisionGraphNavigationRequest>(&request)) {
            if (FocusPlayDecisionGraphSource(*graph))
                return;
        } else if (FocusPlayDecisionProblemObject(std::get<PlayDecisionNavigationRequest>(request))) {
            if (m_viewModel->contentBrowserOperationError == message)
                m_viewModel->contentBrowserOperationError.clear();
            return;
        }
        unavailable();
    }

    /** @copydoc EditorWorkspaceController::NavigatePlayDecisionProblem */
    void EditorWorkspaceController::NavigatePlayDecisionProblem(const PlayDecisionNavigationRequest &request) {
        const auto &problem = m_viewModel->PlayInspection().decisionProblem;
        if (!problem || !problem->entity || request.entity.runtime != problem->scene || request.tick != problem->tick ||
            request.agent != problem->agent || request.entity != *problem->entity)
            return;
        if (!FocusPlayDecisionProblemObject(request))
            m_viewModel->PlayInspection().decisionObjectAvailable = false;
    }

    /** @copydoc EditorWorkspaceController::FocusPlayDecisionProblemObject */
    bool EditorWorkspaceController::FocusPlayDecisionProblemObject(const PlayDecisionNavigationRequest &request) {
        const auto object = ResolvePlayDecisionProblemObject(request.agent, request.entity);
        if (!object || m_selection.SetObjects({*object}, object).HasError())
            return false;
        m_viewModel->hierarchyRevealObject = object;
        m_viewModel->hierarchyRevealRevision = SceneState().document.Revision();
        RefreshSelectionProjection();
        return true;
    }

    void EditorWorkspaceController::UpdatePlayPresentation(const float elapsedSeconds) {
        RefreshWorldSourceProjection();
        if (!std::isfinite(elapsedSeconds) || elapsedSeconds < 0.0F)
            return;
        if (m_waitingForXrPreviewRetirement)
            BeginPlaySession();
        m_playSession->PresentationUpdate(Gameplay::FrameDeltaTime{static_cast<double>(elapsedSeconds)});
        UpdateDebugCapture();
        FinishStoppedGameplayRegistry();
        ResumePlaySceneReplacement();
        RefreshPlayStateProjection();
        ReconcileAgentSceneReview();
        ExtractPlayViewportScene();
    }

    /** @copydoc EditorWorkspaceController::ReconcileEditorXrPreview */
    void EditorWorkspaceController::ReconcileEditorXrPreview() {
        if (!m_selectedXrPlayHost)
            return;
        auto scene = ReadAuthoredRuntimeScene();
        if (m_viewModel->playState != EditorPlayState::Idle || m_playSession->State() != EditorPlaySessionState::Idle ||
            m_gameplayTooling->playAfterBuild || m_viewModel->HasWorldDocument() || !scene || !scene->IsCurrent() ||
            scene->DefinitionRevision() != m_activeRuntimeRevision ||
            scene->DefinitionRevision().value != SceneState().document.State().value)
            scene.reset();
        const auto &activeReview = SceneState().agentReview;
        const auto &staged = m_viewportPublication->xrReviewGhosts;
        std::optional<EditorXrSceneReviewGhosts> ghosts;
        if (scene && staged && activeReview && activeReview->id == staged->review &&
            activeReview->context.revision == SceneState().document.Revision().value && scene->RuntimeId() == staged->scene &&
            scene->DefinitionRevision() == staged->definitionRevision && !staged->lifetime.Token().IsCancellationRequested()) {
            ghosts.emplace(staged->scene, staged->definitionRevision, staged->review, staged->lifetime.Token(), staged->draws);
        }
        if (const auto status = m_selectedXrPlayHost->ReconcileEditorPreview(scene ? &*scene : nullptr, ghosts ? &*ghosts : nullptr);
            status.HasError())
            LOG_WARN("editor.xr", "XR Edit preview unavailable: %s", status.ErrorValue().message.c_str());
    }

    /** @copydoc EditorWorkspaceController::UpdatePlaySceneCutoff */
    void EditorWorkspaceController::UpdatePlaySceneCutoff(const Runtime::FrameContext &context) {
        m_playSession->OnRuntimeSceneCutoff(context);
    }

    void EditorWorkspaceController::UpdatePlayFixed(const std::span<const Gameplay::GameplayInputAction> input,
                                                    const double fixedDeltaSeconds) {
        if (!std::isfinite(fixedDeltaSeconds) || fixedDeltaSeconds <= 0.0)
            return;
        ApplyNativeGameplayReload();
        ApplyPendingGameplayRegistry();
        if (const Result<void> updated = m_playSession->FixedUpdate(input, Gameplay::FixedDeltaTime{fixedDeltaSeconds}); updated.HasError())
            LOG_ERROR("editor.play_mode", "Play Mode fixed update failed: %s", updated.ErrorValue().message.c_str());
        RefreshPlayStateProjection();
        ExtractPlayViewportScene();
    }

    Result<void> EditorWorkspaceController::BindPlayRuntimeDispatch(const Runtime::RuntimeDispatchSource &source) {
        return m_playSession->BindRuntimeDispatch(source);
    }

    void EditorWorkspaceController::UpdatePlayFixed(const std::span<const Gameplay::GameplayInputAction> input,
                                                    const Runtime::FixedStepContext &context) {
        ApplyNativeGameplayReload();
        ApplyPendingGameplayRegistry();
        if (auto updated = m_playSession->OnRuntimeFixedUpdate(input, context); updated.HasError())
            LOG_ERROR("editor.play_mode", "Play Mode fixed update failed: %s", updated.ErrorValue().message.c_str());
        // Presentation projection/extraction waits for ordinary update, after the real commit or abort.
    }

    void EditorWorkspaceController::PreparePlayFixedCommit(const Runtime::FixedStepContext &context) {
        if (auto prepared = m_playSession->PrepareRuntimeFixedCommit(context); prepared.HasError())
            LOG_ERROR("editor.play_mode", "Play Mode fixed preparation failed: %s", prepared.ErrorValue().message.c_str());
    }

    void EditorWorkspaceController::CommitPlayFixedUpdate(const Runtime::FixedStepContext &context) noexcept {
        m_playSession->CommitRuntimeFixedUpdate(context);
    }

    void EditorWorkspaceController::AbortPlayFixedUpdate(const Runtime::FixedStepContext &context) noexcept {
        m_playSession->AbortRuntimeFixedUpdate(context);
    }

    EditorViewportCamera EditorWorkspaceController::ResolvePlayViewportCamera(const Runtime::RuntimeSceneView &runtimeView) const {
        EditorViewportCamera camera = m_viewport.Current().camera;
        for (std::size_t slot = 0; slot < runtimeView.SlotCount(); ++slot) {
            const std::optional<Runtime::RuntimeEntityView> entity = runtimeView.EntityAt(slot);
            if (!entity || !entity->components->camera.has_value())
                continue;
            const Runtime::CameraComponent &authoredCamera = *entity->components->camera;
            const Math::Transform worldTransform = ResolveRuntimeEntityTransform(runtimeView, *entity);
            return EditorViewportCamera{
                .projection = authoredCamera.projection,
                .position = worldTransform.translation,
                .target = worldTransform.translation + worldTransform.rotation.Rotate({0.0F, 0.0F, -1.0F}),
                .up = worldTransform.rotation.Rotate({0.0F, 1.0F, 0.0F}),
                .verticalFovRadians = authoredCamera.verticalFieldOfViewRadians,
                .orthographicHeight = authoredCamera.orthographicHeight,
                .nearPlane = authoredCamera.nearPlane,
                .farPlane = authoredCamera.farPlane,
            };
        }
        return camera;
    }

    void EditorWorkspaceController::ExtractPlayViewportScene() {
        if (m_playSession->UsesMountedViewport()) {
            if (m_viewportPublication->scene.runtimeSceneId.IsValid())
                ClearSimulatorViewport();
            return;
        }
        const auto playScene = m_playSession->SceneView();
        if (!playScene)
            return;
        if (!m_selectedXrPlayHost) {
            ExtractPlayViewportWithCamera(*playScene, ResolvePlayViewportCamera(*playScene));
            return;
        }
        if (const auto updated = m_selectedXrPlayHost->UpdateScene(*playScene); updated.HasError()) {
            ClearSimulatorViewport();
            LOG_ERROR("editor.xr", "XR Scene presentation revoked: %s", updated.ErrorValue().message.c_str());
            StopPlaySession();
            return;
        }
        if (m_selectedXrPlayHost->ViewSource() != EditorPlayViewSource::Simulator)
            return;
        const auto preview = m_selectedXrPlayHost->Preview();
        if (!preview) {
            ClearSimulatorViewport();
            return;
        }
        const EditorViewportCamera camera{.position = preview->position,
                                          .target = preview->position + preview->orientation.Rotate({0, 0, -1}),
                                          .up = preview->orientation.Rotate({0, 1, 0}),
                                          .verticalFovRadians = preview->verticalFovRadians,
                                          .nearPlane = preview->nearPlane,
                                          .farPlane = preview->farPlane};
        ExtractPlayViewportWithCamera(*playScene, camera);
    }

    void EditorWorkspaceController::ClearSimulatorViewport() {
        m_viewModel->simulatorPreviewAvailable = false;
        m_viewportPublication->scene = {};
        AdvanceViewportSceneRevision();
    }

    void EditorWorkspaceController::ExtractPlayViewportWithCamera(const Runtime::RuntimeSceneView &runtimeView,
                                                                  const EditorViewportCamera &camera) {
        LoadDocumentAssetMeshes();
        const SceneDocumentSnapshot document = SceneState().document.Snapshot();
        auto &publication = *m_viewportPublication;
        auto extracted = ExtractEditorViewportScene(runtimeView, m_playSession->AuthoringRevision(), camera, publication.primitiveMeshes,
                                                    &document, &publication.assetMeshes, false);
        if (extracted.HasError()) {
            if (m_selectedXrPlayHost)
                ClearSimulatorViewport();
            LOG_ERROR("editor.play_mode", "Game viewport extraction failed: %s", extracted.ErrorValue().message.c_str());
            return;
        }
        publication.scene = std::move(extracted).Value();
        AdvanceViewportSceneRevision();
        m_viewModel->viewportCamera = camera;
        m_viewModel->simulatorPreviewAvailable =
            m_selectedXrPlayHost && m_selectedXrPlayHost->ViewSource() == EditorPlayViewSource::Simulator;
        RefreshViewportLightProjection();
    }

    void EditorWorkspaceController::RefreshSelectionProjection() {
        ReconcileAudioPreview();
        auto &viewportScene = m_viewportPublication->scene;
        if (m_viewModel->physicsSelectionRevision != m_selection.Current().revision.value)
            m_viewModel->physicsEditError.clear();
        m_viewModel->physicsSelectionRevision = m_selection.Current().revision.value;
        const SelectionSnapshot &selection = m_selection.Current();
        if (m_viewModel->selectionRevision != selection.revision.value)
            InvalidateAgentSceneSelection();
        if (selection.primary || !selection.objects.empty())
            m_viewModel->PrefabSelection().reset();
        m_viewModel->primarySelection = selection.primary;
        m_viewModel->selectedObjects = selection.objects;
        m_viewModel->selectionRevision = selection.revision.value;
        m_viewModel->viewportCamera = viewportScene.camera;
        m_viewModel->primarySelectionWorldTransform.reset();
        m_viewModel->primarySelectionPreviewWorldTransform.reset();
        m_viewModel->primarySelectionParentWorldTransform.reset();
        m_viewModel->primarySelectionWorldBounds.reset();
        m_viewModel->primarySnapBounds.reset();
        m_viewModel->snapTargets.clear();
        if (const std::optional<Runtime::RuntimeSceneView> active = ReadAuthoredRuntimeScene();
            selection.primary && active && viewportScene.runtimeSceneId == active->RuntimeId()) {
            const Result<SceneObjectWorldTransforms> transforms = ResolveSceneObjectWorldTransforms(*active, *selection.primary);
            if (transforms.HasValue()) {
                m_viewModel->primarySelectionWorldTransform = transforms.Value().localToWorld;
                m_viewModel->primarySelectionParentWorldTransform = transforms.Value().parentToWorld;
            } else {
                LOG_ERROR("editor.viewport", "Selected object transform projection failed: %s", transforms.ErrorValue().message.c_str());
            }
        }
        if (viewportScene.instances.size() != viewportScene.instanceObjects.size()) {
            return;
        }
        for (std::size_t index = 0; index < viewportScene.instances.size(); ++index) {
            if (!viewportScene.instanceObjects[index].IsValid())
                continue;
            auto &instance = viewportScene.instances[index];
            instance.presentation = index < viewportScene.authoredTints.size() ? viewportScene.authoredTints[index].display
                                                                               : Render::RenderInstancePresentation{};
            if (std::ranges::find(selection.objects, viewportScene.instanceObjects[index]) != selection.objects.end())
                instance.presentation = {{0.12F, 0.72F, 1.0F}, 0.65F};
            else if (selection.primary && selection.objects.size() == 1)
                m_viewModel->snapTargets.emplace_back(instance.localBounds, instance.localToWorld);
            if (selection.primary == viewportScene.instanceObjects[index]) {
                m_viewModel->primarySnapBounds = instance.localBounds;
                const Result<Math::Aabb> bounds = Math::TransformAabb(instance.localBounds, instance.localToWorld);
                if (bounds.HasValue())
                    m_viewModel->primarySelectionWorldBounds = bounds.Value();
                else
                    LOG_ERROR("editor.viewport", "Selected object bounds projection failed: %s", bounds.ErrorValue().message.c_str());
            }
        }
    }

    void EditorWorkspaceController::RefreshViewportLightProjection() {
        const auto &viewportScene = m_viewportPublication->scene;
        m_viewModel->viewportLights.clear();
        if (viewportScene.lights.size() != viewportScene.lightObjects.size())
            return;
        m_viewModel->viewportLights.reserve(viewportScene.lights.size());
        for (std::size_t index = 0; index < viewportScene.lights.size(); ++index) {
            m_viewModel->viewportLights.emplace_back(viewportScene.lightObjects[index], viewportScene.lights[index]);
        }
    }
}  // namespace Horo::Editor
