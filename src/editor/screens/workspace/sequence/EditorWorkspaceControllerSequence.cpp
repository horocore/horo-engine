#include "Horo/Cinematic/SequenceScene.h"
#include "Horo/Editor/SequenceDocument.h"
#include "Horo/Editor/SourceFileOpenService.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "Horo/Foundation/Platform.h"
#include "SequenceWorkspaceDocument.h"
#include "editor/core/project_model/SceneObjectLightPreview.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/sequence/SequenceSceneRecording.h"
#include "editor/screens/workspace/viewport/EditorWorkspaceCameraPreviewState.h"

#include <algorithm>
#include <memory>
#include <set>

namespace Horo::Editor {
    namespace {
        /** @brief Identifies only commands owned by the sequence document presentation boundary. */
        bool IsSequenceCommand(const EditorWorkspaceViewCommand command) noexcept {
            using enum EditorWorkspaceViewCommand;
            return command == FocusSequenceDocument || command == CloseSequenceDocument || command == UpdateSequenceTimeline;
        }

        /** @brief Acquire camera authority only for a deliberate preview gesture in the active scene. */
        bool StartTimelineCamera(EditorWorkspaceController &controller, const SequenceWorkspaceDocument &session, std::uint64_t frame) {
            const auto instance = session.source->identity.instance.Value();
            auto built = Cinematic::BuildSequenceCameraPlan(session.source->asset, {{instance, 1}, {instance, 1}}, frame);
            if (built.HasError())
                return false;
            auto owned = std::move(built).Value();
            const Cinematic::CameraCutActivation cuts{owned.bindings,
                                                      owned.activation.player.duration,
                                                      Cinematic::CameraCutEndPolicy::HoldLastUntilPlayerEnd,
                                                      1,
                                                      {instance, 1}};
            return controller.StartCameraCutPreview(std::move(owned.activation), cuts, {instance, 1}).HasValue();
        }

        struct ScenePreview {
            std::vector<SceneObjectTransformUpdate> transforms;
            std::vector<SceneObjectLightPreview> lights;
        };

        /** @brief Resolve only bound objects against their unmodified scene values. */
        std::optional<ScenePreview> SampleScene(const SequenceWorkspaceDocument &session, const EditorWorkspaceViewModel &view) {
            ScenePreview preview;
            std::set<std::uint64_t> seen;
            const auto &state = session.timeline;
            const auto &asset = session.source->asset;
            for (const auto &track : asset.Data().tracks) {
                const auto id = track.binding.object;
                if (!id || track.keys.empty() || track.id.stableValue == state.mutedTrack ||
                    (state.soloTrack && state.soloTrack != track.id.stableValue) || !seen.insert(id).second)
                    continue;
                const auto object = std::ranges::find(view.objects, SceneObjectId{id}, &SceneObject::id);
                if (object == view.objects.end())
                    return std::nullopt;
                const auto sample =
                    Cinematic::SampleSequenceObject(asset, id, object->localTransform, state.playhead, {state.soloTrack, state.mutedTrack});
                if (sample.HasError())
                    return std::nullopt;
                if (sample.Value().local)
                    preview.transforms.push_back({object->id, *sample.Value().local});
                if (sample.Value().lightIntensity) {
                    if (!object->components.light)
                        return std::nullopt;
                    auto light = *object->components.light;
                    light.intensity = *sample.Value().lightIntensity;
                    preview.lights.push_back({object->id, light});
                }
            }
            return preview;
        }

        /** @brief Preserve uncommitted controls on a history boundary where there is nothing to undo or redo. */
        void StepTimeline(SequenceWorkspaceDocument &session, SequenceTimelineState &request) {
            auto restored = session.history.Step(session.source, request.edit == SequenceEdit::Redo);
            if (restored == session.source)
                return;
            session.source = std::move(restored);
            RestoreTimelineSelection(session.source->asset, request);
        }

        /** @brief Apply one active document intent, keeping failures attached to the original draft. */
        const char *ApplyTimeline(SequenceWorkspaceDocument &session, SequenceTimelineState request, const std::filesystem::path &root,
                                  DurableFileSystem &files) {
            if (!request.recording || request.compact)
                session.history.EndRecording();
            if (request.edit == SequenceEdit::Reload) {
                auto loaded = session.history.Reload(session.source, session.path);
                if (loaded.HasError()) {
                    return "workspace.sequence.invalid";
                }
                session.source = std::move(loaded).Value();
                session.timeline = {};
                return nullptr;
            }
            if (request.edit == SequenceEdit::Undo || request.edit == SequenceEdit::Redo) {
                StepTimeline(session, request);
            } else if (request.edit == SequenceEdit::Save) {
                if (auto saved = session.Save(root, files); saved.HasError())
                    return SequenceSaveMessage(saved.ErrorValue());
            } else if (request.edit != SequenceEdit::None && request.edit != SequenceEdit::ToggleCamera) {
                auto edited = session.history.Apply(session.source, std::span(&request, 1));
                if (edited.HasError()) {
                    session.timeline.draggingKey = false;
                    return "workspace.sequence.invalid";
                }
                session.source = std::move(edited).Value();
            }
            if (request.edit == SequenceEdit::SetCamera || request.edit == SequenceEdit::DeleteCamera)
                request.cameraPreview = false;
            request.conflict = session.timeline.conflict;
            if (request.edit == SequenceEdit::AddProperty)
                request.selectedTrack = session.source->asset.Data().tracks.back().id.stableValue;
            session.timeline = request;
            if (request.edit == SequenceEdit::SetKey || request.edit == SequenceEdit::MoveKey || request.edit == SequenceEdit::RecordKey)
                session.timeline.selectedFrame = request.playhead;
            session.timeline.edit = SequenceEdit::None;
            session.timeline.Clamp(session.source->asset.Data().durationFrames);
            return nullptr;
        }
    }  // namespace

    /** @copydoc EditorWorkspaceController::OpenEmbeddedSequenceSource */
    void EditorWorkspaceController::OpenEmbeddedSequenceSource(const SourceOpenResult &result) {
        const DocumentOpenResult &opened = *result.document;
        auto &sessions = m_viewModel->sequenceDocuments;
        auto loaded = SequenceDocument::Open(opened.identity, result.location.absolutePath);
        if (loaded.HasError()) {
            if (opened.disposition == DocumentOpenDisposition::Opened)
                static_cast<void>(m_documentRegistry.Close(opened.identity.instance));
            m_viewModel->contentBrowserOperationError = "workspace.sequence.invalid";
            return;
        }
        if (const auto sameAsset = std::ranges::find_if(sessions,
                                                        [&](const SequenceWorkspaceDocument &session) {
            return session.source->identity.instance == opened.identity.instance ||
                   session.source->asset.Data().asset == loaded.Value().asset.Data().asset;
        });
            sameAsset != sessions.end()) {
            if (sameAsset->source->identity.instance != opened.identity.instance)
                static_cast<void>(m_documentRegistry.Close(opened.identity.instance));
            if (sameAsset->source->revision != loaded.Value().revision) {
                sameAsset->timeline.conflict = true;
                m_viewModel->contentBrowserOperationError = "workspace.sequence.conflict";
                return;
            }
            static_cast<void>(m_workspacePanelHost->FocusDocument(sameAsset->source->identity.instance));
            return;
        }
        // Source leases are load-time state; bound aggregate residency independently of per-file parser limits.
        if (constexpr std::size_t maximumOpenSequences = 32; sessions.size() >= maximumOpenSequences) {
            static_cast<void>(m_documentRegistry.Close(opened.identity.instance));
            m_viewModel->contentBrowserOperationError = "workspace.sequence.limit";
            return;
        }
        if (const auto tab = m_workspacePanelHost->OpenDocument(opened.identity.key); tab.HasError()) {
            static_cast<void>(m_documentRegistry.Close(opened.identity.instance));
            m_viewModel->contentBrowserOperationError = "workspace.source_open.unavailable";
            return;
        }
        sessions.push_back({std::make_shared<const SequenceDocument>(std::move(loaded).Value()), {}, result.location.absolutePath});
    }

    /** @copydoc EditorWorkspaceController::OpenEmbeddedAuthoredDocument */
    bool EditorWorkspaceController::OpenEmbeddedAuthoredDocument(const SourceOpenResult &result) {
        using enum SourceFileKind;
        if (!result.document || result.route != SourceOpenRoute::EmbeddedWorkspace)
            return false;
        switch (result.classification.kind) {
            case Prefab:
                OpenEmbeddedPrefabSource(result);
                return true;
            case PCGGraph:
                OpenEmbeddedPCGSource(result);
                return true;
            case Sequence:
                OpenEmbeddedSequenceSource(result);
                return true;
            case BlackboardSchema:
                OpenEmbeddedBlackboardSource(result);
                return true;
            case DecisionGraph:
                OpenEmbeddedDecisionGraphSource(result);
                return true;
            case EnvironmentQuery:
                OpenEmbeddedEnvironmentQuerySource(result);
                return true;
            case UiCanvas:
                OpenEmbeddedUiCanvasSource(result);
                return true;
            default:
                return false;
        }
    }

    /** @copydoc EditorWorkspaceController::UpdateTimelineCamera */
    void EditorWorkspaceController::UpdateTimelineCamera(SequenceWorkspaceDocument &session, std::uint64_t previous, bool toggle) {
        auto &state = session.timeline;
        const bool ownsView = m_cameraPreview && m_cameraPreview->document == session.source->identity.instance;
        if (state.cameraPreview && toggle) {
            if (m_cameraPreview || !StartTimelineCamera(*this, session, state.playhead)) {
                state.cameraPreview = false;
                m_viewModel->contentBrowserOperationError = "workspace.sequence.camera_error";
            } else {
                m_cameraPreview->document = session.source->identity.instance;
            }
        } else if (ownsView && !state.cameraPreview) {
            StopCameraCutPreview();
        } else if (state.cameraPreview &&
                   (!ownsView || (previous != state.playhead &&
                                  SeekCameraCutPreview(static_cast<Cinematic::SequenceTime>(state.playhead)).HasError()))) {
            state.cameraPreview = false;
            if (ownsView && m_cameraPreview)
                StopCameraCutPreview();
            m_viewModel->contentBrowserOperationError = "workspace.sequence.camera_error";
        }
    }

    /** @copydoc EditorWorkspaceController::ProcessSequenceDocumentCommand */
    bool EditorWorkspaceController::ProcessSequenceDocumentCommand(const EditorWorkspaceViewCommandData &cmd) {
        using enum EditorWorkspaceViewCommand;
        if (!IsSequenceCommand(cmd.command))
            return false;
        if (!cmd.documentInstance)
            return true;
        auto &sessions = m_viewModel->sequenceDocuments;
        const auto found = std::ranges::find_if(sessions, [&](const SequenceWorkspaceDocument &session) {
            return session.source->identity.instance == *cmd.documentInstance;
        });
        if (found == sessions.end())
            return true;
        NativeDurableFileSystem native;
        DurableFileSystem &files = m_durableFiles ? *m_durableFiles : native;
        if (cmd.command == FocusSequenceDocument) {
            static_cast<void>(m_workspacePanelHost->FocusDocument(*cmd.documentInstance));
        } else if (cmd.command == CloseSequenceDocument) {
            if (auto saved = found->Save(ValidatedDocumentProjectRoot(), files); saved.HasError()) {
                m_viewModel->contentBrowserOperationError = SequenceSaveMessage(saved.ErrorValue());
                return true;
            }
            static_cast<void>(m_workspacePanelHost->SetDocumentDirty(*cmd.documentInstance, false));
            if (m_cameraPreview && m_cameraPreview->document == cmd.documentInstance)
                StopCameraCutPreview();
            if (!m_workspacePanelHost->CloseDocument(*cmd.documentInstance).HasError())
                sessions.erase(found);
        } else if (cmd.sequenceTimeline && m_viewModel->ActiveDocument() == cmd.documentInstance) {
            if (cmd.sequenceTimeline->recording && !found->timeline.recording)
                StopSequenceRecording(*m_viewModel);
            const auto previous = found->timeline.playhead;
            if (const auto *error = ApplyTimeline(*found, *cmd.sequenceTimeline, ValidatedDocumentProjectRoot(), files)) {
                m_viewModel->contentBrowserOperationError = error;
                return true;
            }
            static_cast<void>(m_workspacePanelHost->SetDocumentDirty(*cmd.documentInstance, found->history.Dirty()));
            UpdateTimelineCamera(*found, previous, cmd.sequenceTimeline->edit == SequenceEdit::ToggleCamera);
            if (!found->timeline.recording && !m_viewModel->SceneReview()) {
                auto preview = SampleScene(*found, *m_viewModel);
                if (!preview)
                    m_viewModel->contentBrowserOperationError = "workspace.sequence.invalid";
                else {
                    if (!preview->transforms.empty())
                        PreviewObjectTransforms(preview->transforms);
                    if (!preview->lights.empty())
                        PreviewLightComponents(SceneLightPreviewSet{std::move(preview->lights)});
                }
            }
        }
        return true;
    }
}  // namespace Horo::Editor
