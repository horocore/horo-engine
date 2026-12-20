#include "Horo/Foundation/Logging/Logger.h"
#include "Horo/Gameplay/BehaviorComponent.h"
#include "Horo/Runtime/Scene/CameraComponent.h"
#include "Horo/Runtime/Scene/CharacterSceneComponents.h"
#include "Horo/Runtime/Scene/TriggerVolumeComponent.h"
#include "editor/gameplay/ProjectGameplayRegistry.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/scene/EditorWorkspaceSceneDocumentState.h"
#include "editor/screens/workspace/sequence/SequenceSceneRecording.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace Horo::Editor {

    bool EditorWorkspaceController::ProcessObjectPropertyCommand(const EditorWorkspaceViewCommandData &cmd,
                                                                 const NavigationInspectorRequest *navigationRequest) {
        switch (cmd.command) {
            case EditorWorkspaceViewCommand::UpdateNavigationComponents:
                if (navigationRequest)
                    ApplyNavigationInspectorCommand(*navigationRequest);
                break;
            case EditorWorkspaceViewCommand::SelectPhysicsColliders:
            case EditorWorkspaceViewCommand::CommitPhysicsColliders:
                ApplyColliderViewportCommand(cmd);
                break;
            case EditorWorkspaceViewCommand::UpdatePhysicsComponents:
                ApplyPhysicsInspectorCommand(cmd);
                break;
            case EditorWorkspaceViewCommand::UpdateObjectName:
                if (cmd.objectPayload.has_value() && cmd.stringPayload.has_value()) {
                    HandleDocumentCommandResult(SceneState().commands.Execute(
                                                    RenameSceneObjectCommand{*cmd.objectPayload, *cmd.stringPayload}),
                                                "Rename object");
                }
                break;
            case EditorWorkspaceViewCommand::AddComponentToObject:
                if (cmd.objectPayload.has_value() && cmd.componentTypePayload.has_value()) {
                    HandleDocumentCommandResult(SceneState().commands.Execute(
                                                    AddSceneObjectComponentCommand{*cmd.objectPayload, *cmd.componentTypePayload}),
                                                "Add component");
                }
                break;
            case EditorWorkspaceViewCommand::RemoveComponentFromObject:
                if (cmd.objectPayload.has_value() && cmd.componentTypePayload.has_value()) {
                    HandleDocumentCommandResult(SceneState().commands.Execute(
                                                    RemoveSceneObjectComponentCommand{*cmd.objectPayload, *cmd.componentTypePayload}),
                                                "Remove component");
                }
                break;
            default:
                return ProcessObjectComponentValueCommand(cmd);
        }
        return true;
    }

    bool EditorWorkspaceController::ProcessObjectComponentValueCommand(const EditorWorkspaceViewCommandData &cmd) {
        switch (cmd.command) {
            case EditorWorkspaceViewCommand::UpdateCameraComponent:
                if (cmd.objectPayload && cmd.cameraPayload) {
                    HandleDocumentCommandResult(SceneState().commands.Execute(
                                                    SetSceneObjectCameraCommand{*cmd.objectPayload, *cmd.cameraPayload}),
                                                "Update camera");
                }
                break;
            case EditorWorkspaceViewCommand::UpdateLightComponent: {
                if (!cmd.objectPayload || !cmd.lightPayload)
                    break;
                const auto result = SceneState().commands.Execute(SetSceneObjectLightCommand{*cmd.objectPayload, *cmd.lightPayload});
                if (result.HasValue() && result.Value().committed)
                    RecordSequenceSceneCommand(*m_viewModel, *m_workspacePanelHost, cmd);
                HandleDocumentCommandResult(result, "Update light");
                break;
            }
            case EditorWorkspaceViewCommand::UpdateTriggerVolumeComponent:
                if (cmd.objectPayload && cmd.triggerVolumePayload) {
                    HandleDocumentCommandResult(SceneState().commands.Execute(
                                                    SetSceneObjectTriggerVolumeCommand{*cmd.objectPayload, *cmd.triggerVolumePayload}),
                                                "Update trigger volume");
                }
                break;
            case EditorWorkspaceViewCommand::UpdateCharacterComponent:
                if (cmd.objectPayload && cmd.characterPayload)
                    HandleDocumentCommandResult(SceneState().commands.Execute(
                                                    SetSceneObjectCharacterCommand{*cmd.objectPayload, *cmd.characterPayload}),
                                                "Update Character");
                break;
            case EditorWorkspaceViewCommand::ReparentObject:
                if (cmd.hierarchyDrop && cmd.hierarchyDrop->revision == SceneState().document.Revision()) {
                    const auto &drop = *cmd.hierarchyDrop;
                    auto result = SceneState().commands.Execute(ReparentSceneObjectCommand{drop.object, drop.parent});
                    if (!result.HasError() && m_viewModel) {
                        m_viewModel->hierarchyRevealObject = drop.object;
                        m_viewModel->hierarchyRevealRevision = SceneState().document.Revision();
                    }
                    HandleDocumentCommandResult(std::move(result), "Reparent object");
                }
                break;
            case EditorWorkspaceViewCommand::UpdateObjectEditorState:
                if (cmd.objectPayload.has_value() && cmd.editorStatePayload.has_value()) {
                    const auto objects = SceneState().document.Objects();
                    const auto object = std::ranges::find(objects, *cmd.objectPayload, &SceneObjectSnapshot::id);
                    if (object == objects.end())
                        break;
                    auto state = object->editorState;
                    state.visible = cmd.editorStatePayload->visible;
                    state.locked = cmd.editorStatePayload->locked;
                    HandleDocumentCommandResult(SceneState().commands.Execute(
                                                    SetSceneObjectEditorStateCommand{*cmd.objectPayload, state}),
                                                "Update object editor state");
                }
                break;
            default:
                return ProcessAudioComponentCommand(cmd);
        }
        return true;
    }

    bool EditorWorkspaceController::ProcessBehaviorCommand(const EditorWorkspaceViewCommandData &cmd) {
        if (ProcessInspectorContributionCommand(cmd))
            return true;
        switch (cmd.command) {
            case EditorWorkspaceViewCommand::AttachBehaviorToObject:
                if (cmd.objectPayload.has_value() && cmd.behaviorTypePayload.has_value()) {
                    const Gameplay::BehaviorRegistration *registration =
                        m_gameplayRegistry != nullptr ? m_gameplayRegistry->Registry().Find(*cmd.behaviorTypePayload) : nullptr;
                    if (registration == nullptr) {
                        LOG_ERROR("editor.gameplay", "Attach behavior rejected because the descriptor is unavailable.");
                        break;
                    }
                    std::vector<Gameplay::BehaviorField> fields;
                    fields.reserve(registration->descriptor.fields.size());
                    for (const Gameplay::BehaviorFieldDescriptor &field : registration->descriptor.fields)
                        fields.emplace_back(field.name, field.defaultValue);
                    HandleDocumentCommandResult(SceneState().commands.Execute(
                                                    AttachSceneObjectBehaviorCommand{*cmd.objectPayload, registration->descriptor.typeId,
                                                                                     registration->descriptor.schemaVersion, true,
                                                                                     registration->descriptor.allowMultiple,
                                                                                     std::move(fields)}),
                                                "Attach behavior");
                }
                break;
            case EditorWorkspaceViewCommand::UpdateBehaviorOnObject:
                if (cmd.objectPayload && cmd.behaviorPayload)
                    HandleDocumentCommandResult(SceneState().commands.Execute(
                                                    SetSceneObjectBehaviorCommand{*cmd.objectPayload, *cmd.behaviorPayload}),
                                                "Update behavior");
                break;
            case EditorWorkspaceViewCommand::RemoveBehaviorFromObject:
                if (cmd.objectPayload.has_value() && cmd.behaviorInstancePayload.has_value())
                    HandleDocumentCommandResult(SceneState().commands.Execute(
                                                    RemoveSceneObjectBehaviorCommand{*cmd.objectPayload, *cmd.behaviorInstancePayload}),
                                                "Remove behavior");
                break;
            default:
                return false;
        }
        return true;
    }
}  // namespace Horo::Editor
