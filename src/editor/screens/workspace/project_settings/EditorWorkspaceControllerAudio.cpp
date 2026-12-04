#include "Horo/Editor/AudioComponentPreview.h"
#include "Horo/Runtime/Scene/AudioSceneComponents.h"
#include "Horo/Runtime/Scene/RuntimeSceneView.h"
#include "Horo/Runtime/Scene/AudioSceneExtraction.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/scene/EditorWorkspaceSceneDocumentState.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "WorkspaceAudioPreviewPresentation.h"

#include <algorithm>

namespace Horo::Editor {
    /** @copydoc EditorWorkspaceController::ProcessAudioComponentCommand */
    bool EditorWorkspaceController::ProcessAudioComponentCommand(const EditorWorkspaceViewCommandData &cmd) {
        switch (cmd.command) {
            case EditorWorkspaceViewCommand::StartAudioComponentPreview:
                if (cmd.objectPayload && cmd.audioPreviewRevision)
                    static_cast<void>(StartAudioPreview(*cmd.objectPayload, *cmd.audioPreviewRevision, cmd.audioPreviewOutputSwitch));
                break;
            case EditorWorkspaceViewCommand::StopAudioComponentPreview:
                StopAudioPreview();
                break;
            case EditorWorkspaceViewCommand::UpdateAudioSourceComponent:
                if (cmd.objectPayload && cmd.audioSourcePayload) {
                    HandleDocumentCommandResult(SceneState().commands.Execute(
                                                    SetSceneObjectAudioSourceCommand{*cmd.objectPayload, *cmd.audioSourcePayload}),
                                                "Update audio source");
                }
                break;
            case EditorWorkspaceViewCommand::UpdateAudioListenerComponent:
                if (cmd.objectPayload && cmd.audioListenerPayload) {
                    HandleDocumentCommandResult(SceneState().commands.Execute(
                                                    SetSceneObjectAudioListenerCommand{*cmd.objectPayload, *cmd.audioListenerPayload}),
                                                "Update audio listener");
                }
                break;
            default:
                return false;
        }
        return true;
    }

    /** @copydoc EditorWorkspaceController::StartAudioPreview */
    Result<void> EditorWorkspaceController::StartAudioPreview(const SceneObjectId object, const DocumentRevision revision,
                                                              std::optional<AudioComponentPreviewOutputSwitch> outputSwitch) {
        auto &preview = m_viewModel->AudioPreview();
        const auto fail = [&preview](const Error &error) {
            preview.failure = error;
            return Result<void>::Failure(error);
        };
        if (!m_audioPreview)
            return fail(MakeError(AudioComponentPreviewErrors::ProviderUnavailable));
        const auto scene = ReadAuthoredRuntimeScene();
        if (revision != SceneState().document.Revision() || m_viewModel->primarySelection != object || !scene ||
            m_activeRuntimeRevision.value != SceneState().document.State().value)
            return fail(MakeError(AudioComponentPreviewErrors::Stale));
        if (outputSwitch) {
            if (auto switched = m_audioPreview->Start({.workspace = m_audioPreviewWorkspace,
                                                       .revision = revision.value,
                                                       .object = object.value,
                                                       .outputSwitch = std::move(outputSwitch)});
                switched.HasError())
                return fail(switched.ErrorValue());
            preview.failure.reset();
            ReconcileAudioPreview();
            return Result<void>::Success();
        }
        const auto entity = scene->Find(Runtime::SceneObjectId{object.value});
        if (!entity)
            return fail(MakeError(AudioComponentPreviewErrors::Stale));
        Runtime::AudioSceneExtractor extractor;
        const auto owner = Audio::AudioRuntimeId::Create(1).Value();
        auto frame = extractor.Capture(*scene, {{owner, 1, 1}, 1, 1.0F, Audio::AudioListenerPolicy::Primary, {}, true});
        if (frame.HasError())
            return fail(frame.ErrorValue());
        const auto sources = frame.Value().Sources();
        const auto source = std::ranges::find_if(sources, [&entity](const auto &value) {
            return value.identity.slot == entity->entity.index + 1 && value.identity.generation == entity->entity.generation;
        });
        if (source == sources.end())
            return fail(MakeError(AudioComponentPreviewErrors::Stale));
        const auto listeners = frame.Value().Listeners();
        AudioComponentPreviewRequest request{m_audioPreviewWorkspace,
                                             revision.value,
                                             object.value,
                                             ValidatedDocumentProjectRoot(),
                                             m_assetRegistry,
                                             *source,
                                             listeners.empty() ? std::nullopt : std::optional{listeners.front()}};
        if (auto started = m_audioPreview->Start(request); started.HasError())
            return fail(started.ErrorValue());
        preview.failure.reset();
        ReconcileAudioPreview();
        return Result<void>::Success();
    }

    /** @copydoc EditorWorkspaceController::StopAudioPreview */
    void EditorWorkspaceController::StopAudioPreview() noexcept {
        if (m_audioPreview)
            m_audioPreview->Stop(m_audioPreviewWorkspace);
    }

    /** @copydoc EditorWorkspaceController::ReconcileAudioPreview */
    void EditorWorkspaceController::ReconcileAudioPreview() {
        if (!m_audioPreview)
            return;
        auto snapshot = m_audioPreview->Snapshot();
        if (snapshot.workspace != m_audioPreviewWorkspace)
            return;
        auto &preview = m_viewModel->AudioPreview();
        const auto selected = m_selection.Current().primary;
        if (snapshot.revision != SceneState().document.Revision().value || !selected || snapshot.object != selected->value) {
            StopAudioPreview();
            preview.failure.reset();
            preview.snapshot.reset();
            return;
        }
        preview.snapshot = std::move(snapshot);
        if (preview.snapshot->failure)
            preview.failure = preview.snapshot->failure;
    }
}  // namespace Horo::Editor
