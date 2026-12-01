#include "../../docking/WorkspacePathText.h"
#include "Horo/Editor/EditorWorkspaceEvents.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/project_model/EditorViewportModel.h"
#include "editor/screens/workspace/scene/EditorWorkspaceSceneDocumentState.h"
#include "editor/gameplay/EditorPlaySessionController.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/prefab/document/PrefabDocumentSession.h"

#include <algorithm>
#include <filesystem>

namespace Horo::Editor {
    /** @copydoc EditorWorkspaceController::ProcessCommand */
    void EditorWorkspaceController::ProcessCommand(const EditorWorkspaceViewCommandData &cmd, const UiCanvasWorkspaceAction *canvasAction,
                                                    const NavigationInspectorRequest *navigationRequest) {
        if (m_prefabRefreshing)
            return;
        // A transient overlay must not survive the interaction or workspace action that owns it.
        if (!m_viewport.Current().transformPreviews.empty() && cmd.command != EditorWorkspaceViewCommand::None &&
            cmd.command != EditorWorkspaceViewCommand::PreviewObjectTransform &&
            cmd.command != EditorWorkspaceViewCommand::CommitObjectTransform &&
            cmd.command != EditorWorkspaceViewCommand::ResolveAgentSceneReview &&
            cmd.command != EditorWorkspaceViewCommand::CancelObjectTransformPreview) {
            const bool hadReview = SceneState().agentReview.has_value();
            CancelObjectTransformPreview();
            if (hadReview)
                NotifyAgentSceneReviewWithdrawn();
        }
        if (m_viewport.Current().lightPreview.has_value() && cmd.command != EditorWorkspaceViewCommand::None &&
            cmd.command != EditorWorkspaceViewCommand::PreviewLightComponent &&
            cmd.command != EditorWorkspaceViewCommand::UpdateLightComponent &&
            cmd.command != EditorWorkspaceViewCommand::CancelLightComponentPreview) {
            CancelLightComponentPreview();
        }
        if ((m_assetPlacementPreviewActive || HasPrefabDrop()) && cmd.command != EditorWorkspaceViewCommand::None &&
            cmd.command != EditorWorkspaceViewCommand::PreviewAssetPlacement &&
            cmd.command != EditorWorkspaceViewCommand::InstantiateAsset &&
            cmd.command != EditorWorkspaceViewCommand::CancelAssetPlacementPreview) {
            CancelAssetPlacementPreview();
        }
        if (cmd.command != EditorWorkspaceViewCommand::None && cmd.command != EditorWorkspaceViewCommand::EditPCGGraph)
            CancelPCGCanvasGestures();
        if (!m_viewModel->selectedColliders.empty() && cmd.command != EditorWorkspaceViewCommand::None &&
            cmd.command != EditorWorkspaceViewCommand::SelectPhysicsColliders &&
            cmd.command != EditorWorkspaceViewCommand::CommitPhysicsColliders &&
            cmd.command != EditorWorkspaceViewCommand::NavigateViewport && cmd.command != EditorWorkspaceViewCommand::AlignViewportToAxis &&
            cmd.command != EditorWorkspaceViewCommand::ChangeViewportProjection &&
            cmd.command != EditorWorkspaceViewCommand::FocusViewportSelection &&
            cmd.command != EditorWorkspaceViewCommand::ChangeTransformTool &&
            cmd.command != EditorWorkspaceViewCommand::ChangeTransformSpace) {
            m_viewModel->selectedColliders.clear();
            ++m_viewModel->colliderSelectionRevision;
        }
        DispatchWorkspaceCommand(cmd, canvasAction, navigationRequest);
        RefreshWorldDocumentProjection();
        UpdateWorldBake();
        RefreshSourceDocumentProjection();
        RefreshTerrainDocuments();
        RefreshPrefabDocuments();
    }

    /** @copydoc EditorWorkspaceController::DispatchWorkspaceCommand */
    void EditorWorkspaceController::DispatchWorkspaceCommand(const EditorWorkspaceViewCommandData &cmd,
                                                               const UiCanvasWorkspaceAction *canvasAction,
                                                               const NavigationInspectorRequest *navigationRequest) {
        if (cmd.command == EditorWorkspaceViewCommand::ControlPlayDecision) {
            if (cmd.playDecisionDebugCommand && m_playSession->ApplyDecisionDebugCommand(*cmd.playDecisionDebugCommand))
                m_viewModel->playDecisionDebug = m_playSession->ReadDecisionDebugState();
            return;
        }
        if (cmd.command == EditorWorkspaceViewCommand::NavigatePlayDecisionProblem) {
            if (cmd.playDecisionNavigation)
                NavigatePlayDecisionProblem(*cmd.playDecisionNavigation);
            return;
        }
        if (cmd.command == EditorWorkspaceViewCommand::NavigatePlayDecisionDiagnostic) {
            NavigatePlayDecisionDiagnostic(cmd.playDecisionDiagnosticSequence);
            return;
        }
        if (cmd.command == EditorWorkspaceViewCommand::NavigatePlayDecisionGraphProblem) {
            if (cmd.playDecisionGraphNavigation)
                NavigatePlayDecisionGraphProblem(*cmd.playDecisionGraphNavigation);
            return;
        }
        if (cmd.command == EditorWorkspaceViewCommand::RestorePrefabApplyRecovery) {
            RestorePrefabApplyRecovery(cmd.prefabApplyRecovery);
            return;
        }
        if (cmd.command == EditorWorkspaceViewCommand::WorldLayerAuthoring) {
            const auto result = cmd.worldLayerIntent
                                    ? ApplyWorldLayerIntent(*cmd.worldLayerIntent)
                                    : Result<PartitionedWorldSnapshotLease>::Failure(MakeError(WorldDocumentErrors::Invalid));
            m_viewModel->worldLayerFailure = result.HasError() ? std::optional{result.ErrorValue()} : std::nullopt;
            RefreshWorldDocumentProjection();
            return;
        }
        if (ProcessTerrainDocumentCommand(cmd))
            return;
        if (ProcessWorldStreamingPreviewCommand(cmd) || ProcessWorldBakeCommand(cmd) || ProcessWorldCompositionCommand(cmd) ||
            ProcessWorldSourceCommand(cmd) || ProcessUiCanvasCommand(cmd, canvasAction) || ProcessAiDocumentCommand(cmd) ||
            ProcessPrefabDocumentCommand(cmd) || ProcessWorkspaceDocumentCommand(cmd) || ProcessSequenceDocumentCommand(cmd) ||
            ProcessSourceDocumentCommand(cmd) || ProcessPCGDocumentCommand(cmd) || ProcessContentBrowserCommand(cmd) ||
            ProcessActivePanelCommand(cmd) || ProcessLayoutCommand(cmd))
            return;
        if (m_activeTerrainDocument) {
            ProcessFocusedTerrainCommand(cmd);
            return;
        }
        if (m_activePrefabDocument) {
            ProcessFocusedPrefabCommand(cmd);
            return;
        }
        static_cast<void>(ProcessDocumentCommand(cmd) || ProcessPlayCommand(cmd) || ProcessCreatePrefabCommand(cmd) ||
                          ProcessPrefabHierarchyCommand(cmd) || ProcessSceneObjectCommand(cmd) || ProcessViewportPickCommand(cmd) ||
                          ProcessViewportCommand(cmd) || ProcessComponentCommand(cmd, navigationRequest));
    }

    /** @copydoc EditorWorkspaceController::ProcessAiDocumentCommand */
    bool EditorWorkspaceController::ProcessAiDocumentCommand(const EditorWorkspaceViewCommandData &cmd) {
        using Command = EditorWorkspaceViewCommand;
        switch (cmd.command) {
            case Command::BlackboardDocument:
                if (cmd.blackboard)
                    ProcessBlackboardDocumentCommand(*cmd.blackboard);
                return true;
            case Command::PreviewEnvironmentQuery:
                return ProcessEnvironmentQueryPreview(cmd);
            case Command::EditEnvironmentQuery:
                if (cmd.environmentQueryEdit)
                    ProcessEnvironmentQueryEdit(*cmd.environmentQueryEdit);
                return true;
            case Command::ReloadExternalDecisionGraph:
                if (cmd.decisionGraphFence)
                    ReloadExternalDecisionGraph(*cmd.decisionGraphFence);
                return true;
            case Command::MergeExternalDecisionGraph:
            case Command::KeepLocalDecisionGraph:
                if (cmd.decisionGraphFence) {
                    const auto action = cmd.command == Command::KeepLocalDecisionGraph ? DecisionExternalAction::KeepDraft
                                                                                       : DecisionExternalAction::Merge;
                    ResolveExternalDecisionGraph(*cmd.decisionGraphFence, action);
                }
                return true;
            case Command::RestoreDecisionGraphRecovery:
            case Command::DiscardDecisionGraphRecovery:
                if (cmd.decisionGraphFence && cmd.decisionGraphRecovery) {
                    const auto action = cmd.command == Command::DiscardDecisionGraphRecovery ? DecisionRecoveryAction::Discard
                                                                                                : DecisionRecoveryAction::Restore;
                    ProcessDecisionRecovery(*cmd.decisionGraphFence, cmd.decisionGraphRecovery, action);
                }
                return true;
            case Command::ResolveDecisionExternalChange:
                if (cmd.decisionExternal)
                    ProcessDecisionExternalChange(*cmd.decisionExternal);
                return true;
            case Command::OpenDecisionDiagnosticKey:
                if (cmd.decisionDiagnosticKey)
                    OpenDecisionDiagnosticKey(*cmd.decisionDiagnosticKey);
                return true;
            case Command::EditDecisionStateMachine:
                if (cmd.stateMachineEdit)
                    ProcessDecisionGraphEdit(*cmd.stateMachineEdit);
                return true;
            case Command::EditDecisionBehaviorTree:
                if (cmd.behaviorTreeEdit)
                    ProcessDecisionGraphEdit(*cmd.behaviorTreeEdit);
                return true;
            case Command::EditDecisionUtilityGraph:
                if (cmd.utilityGraphEdit)
                    ProcessDecisionGraphEdit(*cmd.utilityGraphEdit);
                return true;
            case Command::EditDecisionLayout:
                if (cmd.decisionLayoutEdit)
                    ProcessDecisionGraphEdit(*cmd.decisionLayoutEdit);
                return true;
            default:
                return false;
        }
    }

    /** @copydoc EditorWorkspaceController::ProcessFocusedPrefabCommand */
    void EditorWorkspaceController::ProcessFocusedPrefabCommand(const EditorWorkspaceViewCommandData &command) {
        using enum EditorWorkspaceViewCommand;
        if (command.command == DiscardSceneRecovery) {
            static_cast<void>(ProcessDocumentCommand(command));
            return;
        }
        if (command.command == StopPlay || command.command == PausePlay || command.command == ResumePlay || command.command == StepPlay) {
            static_cast<void>(ProcessPlayCommand(command));
            return;
        }
        using enum PrefabDocumentAction;
        PrefabDocumentAction action;
        switch (command.command) {
            case SaveScene:
                action = Save;
                break;
            case UndoScene:
                action = Undo;
                break;
            case RedoScene:
                action = Redo;
                break;
            default:
                return;
        }
        const auto entry = std::ranges::find_if(m_prefabDocuments, [this](const auto &document) {
            return document->Instance() == m_activePrefabDocument;
        });
        if (entry == m_prefabDocuments.end())
            return;
        EditorWorkspaceViewCommandData request;
        request.command = PrefabDocument;
        request.prefabFence = (*entry)->Snapshot().fence;
        request.prefabAction = action;
        static_cast<void>(ProcessPrefabDocumentCommand(request));
    }

    bool EditorWorkspaceController::ProcessDocumentCommand(const EditorWorkspaceViewCommandData &cmd) {
        switch (cmd.command) {
            case EditorWorkspaceViewCommand::None:
            case EditorWorkspaceViewCommand::ReturnToWelcome:
            case EditorWorkspaceViewCommand::CompareExternalScene:
                break;
            case EditorWorkspaceViewCommand::SaveScene:
                SaveScene();
                break;
            case EditorWorkspaceViewCommand::SaveSceneAs:
                if (cmd.stringPayload.has_value())
                    SaveSceneToPath(WorkspaceNativePath(*cmd.stringPayload), false);
                break;
            case EditorWorkspaceViewCommand::SaveSceneCopyAs:
                if (cmd.stringPayload.has_value())
                    SaveSceneToPath(WorkspaceNativePath(*cmd.stringPayload), true);
                break;
            case EditorWorkspaceViewCommand::ReloadExternalScene:
                ReloadExternalScene();
                break;
            case EditorWorkspaceViewCommand::OverwriteExternalScene:
                SaveScene(true);
                break;
            case EditorWorkspaceViewCommand::RestoreSceneRecovery:
                RestoreSceneRecovery();
                break;
            case EditorWorkspaceViewCommand::DiscardSceneRecovery:
                DiscardSceneRecovery();
                break;
            case EditorWorkspaceViewCommand::UndoScene:
            case EditorWorkspaceViewCommand::RedoScene: {
                const bool redo = cmd.command == EditorWorkspaceViewCommand::RedoScene;
                auto paired = ReplayPrefabApply(redo);
                if (paired.HasError()) {
                    m_viewModel->prefabOverrideError = std::move(paired).ErrorValue();
                    HandleDocumentCommandResult(Result<SceneCommandResult>::Failure(*m_viewModel->prefabOverrideError),
                                                redo ? "Redo prefab overrides" : "Undo prefab overrides");
                } else if (!paired.Value())
                    HandleDocumentCommandResult(redo ? SceneState().commands.Redo() : SceneState().commands.Undo(), redo ? "Redo" : "Undo");
                break;
            }
            default:
                return false;
        }
        return true;
    }

    bool EditorWorkspaceController::ProcessPlayCommand(const EditorWorkspaceViewCommandData &cmd) {
        switch (cmd.command) {
            case EditorWorkspaceViewCommand::StartPlay:
                StartPlaySession();
                break;
            case EditorWorkspaceViewCommand::PausePlay: {
                if (const Result<void> paused = m_playSession->Pause(); paused.HasError())
                    LOG_WARN("editor.play_mode", "%s", paused.ErrorValue().message.c_str());
                RefreshPlayStateProjection();
                break;
            }
            case EditorWorkspaceViewCommand::ResumePlay: {
                if (const Result<void> resumed = m_playSession->Resume(); resumed.HasError())
                    LOG_WARN("editor.play_mode", "%s", resumed.ErrorValue().message.c_str());
                RefreshPlayStateProjection();
                break;
            }
            case EditorWorkspaceViewCommand::StepPlay: {
                if (const Result<void> stepped = m_playSession->Step(); stepped.HasError())
                    LOG_WARN("editor.play_mode", "%s", stepped.ErrorValue().message.c_str());
                RefreshPlayStateProjection();
                break;
            }
            case EditorWorkspaceViewCommand::StopPlay:
                StopPlaySession();
                break;
            default:
                return false;
        }
        return true;
    }

    bool EditorWorkspaceController::ProcessSceneObjectCommand(const EditorWorkspaceViewCommandData &cmd) {
        switch (cmd.command) {
            case EditorWorkspaceViewCommand::CreatePrimitive:
                if (cmd.primitivePayload.has_value())
                    HandleCreatePrimitive(*cmd.primitivePayload, cmd.objectPayload);
                break;
            case EditorWorkspaceViewCommand::PreviewAssetPlacement:
                if (cmd.assetSceneDrop.has_value())
                    PreviewAssetPlacement(*cmd.assetSceneDrop);
                break;
            case EditorWorkspaceViewCommand::CancelAssetPlacementPreview:
                CancelAssetPlacementPreview();
                break;
            case EditorWorkspaceViewCommand::InstantiateAsset:
                if (cmd.assetSceneDrop.has_value())
                    HandleInstantiateAsset(*cmd.assetSceneDrop);
                break;
            case EditorWorkspaceViewCommand::DuplicateObject:
                if (cmd.objectPayload.has_value())
                    HandleDuplicateObject(*cmd.objectPayload);
                break;
            case EditorWorkspaceViewCommand::DeleteObject:
                if (cmd.objectPayload.has_value())
                    HandleDeleteObject(*cmd.objectPayload);
                break;
            case EditorWorkspaceViewCommand::DeleteSelectedObjects:
                if (cmd.objectSelection.has_value())
                    HandleDeleteSelectedObjects(cmd.objectSelection->objects);
                break;
            case EditorWorkspaceViewCommand::SelectObject:
                m_viewModel->prefabSelection.reset();
                if (cmd.objectSelection.has_value() || cmd.objectPayload.has_value()) {
                    ObjectSelectionRequest request;
                    if (cmd.objectSelection.has_value()) {
                        request = *cmd.objectSelection;
                    } else {
                        request.objects = {*cmd.objectPayload};
                        request.primary = *cmd.objectPayload;
                    }
                    if (const Result<void> selected = m_selection.SetObjects(request.objects, request.primary); selected.HasError())
                        LOG_ERROR("editor.selection", "Select object failed: %s", selected.ErrorValue().message.c_str());

                    RefreshSelectionProjection();
                }
                break;
            default:
                return false;
        }
        return true;
    }
}  // namespace Horo::Editor
