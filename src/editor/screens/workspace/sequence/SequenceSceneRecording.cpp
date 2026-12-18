#include "SequenceSceneRecording.h"

#include "Horo/Editor/WorkspacePanelHost.h"
#include "SequenceWorkspaceDocument.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"

#include <algorithm>
#include <array>
#include <vector>

namespace Horo::Editor {
    namespace {
        using Sample = SequenceHistory::Sample;
        using Channel = Cinematic::SequenceChannel;

        /** @brief Match the translation, quaternion, scale order consumed by TransformCurveSet. */
        void AppendTransform(std::vector<Sample> &samples, std::uint64_t object, const Math::Transform &local) {
            const auto &[t, q, s] = local;
            constexpr std::array channels{Channel::TranslationX, Channel::TranslationY, Channel::TranslationZ, Channel::RotationX,
                                          Channel::RotationY,    Channel::RotationZ,    Channel::RotationW,    Channel::ScaleX,
                                          Channel::ScaleY,       Channel::ScaleZ};
            const std::array values{t.x, t.y, t.z, q.x, q.y, q.z, q.w, s.x, s.y, s.z};
            for (std::size_t i = 0; i < channels.size(); ++i)
                samples.push_back({{object, channels[i]}, values[i]});
        }

        std::vector<Sample> Capture(const EditorWorkspaceViewCommandData &cmd) {
            std::vector<Sample> samples;
            if (cmd.command == EditorWorkspaceViewCommand::UpdateLightComponent && cmd.lightPayload && cmd.objectPayload)
                samples.push_back({{cmd.objectPayload->value, Channel::LightIntensity}, cmd.lightPayload->intensity});
            if (cmd.command == EditorWorkspaceViewCommand::CommitObjectTransform) {
                if (cmd.transformUpdates) {
                    if (cmd.transformUpdates->size() > Cinematic::SequenceSchemaHardLimits::Tracks / 10)
                        return {};
                    for (const auto &update : *cmd.transformUpdates)
                        AppendTransform(samples, update.object.value, update.localTransform);
                } else if (cmd.objectPayload && cmd.transformPayload)
                    AppendTransform(samples, cmd.objectPayload->value, *cmd.transformPayload);
            }
            return samples;
        }
    }  // namespace

    /** @copydoc StopSequenceRecording */
    void StopSequenceRecording(EditorWorkspaceViewModel &view) {
        for (auto &session : view.sequenceDocuments) {
            session.timeline.recording = false;
            session.history.EndRecording();
        }
    }

    /** @copydoc RecordSequenceSceneCommand */
    void RecordSequenceSceneCommand(EditorWorkspaceViewModel &view, WorkspacePanelHost &host,
                                    const EditorWorkspaceViewCommandData &command) {
        const auto active = view.ActiveDocument();

        auto found = std::ranges::find_if(view.sequenceDocuments, [&](const auto &session) {
            return (!active || session.source->identity.instance == *active) && session.timeline.recording && !session.timeline.compact;
        });
        if (found == view.sequenceDocuments.end())
            return;
        const auto samples = Capture(command);
        auto next = found->history.Record(found->source, found->timeline, samples);
        if (next.HasError()) {
            view.contentBrowserOperationError = "workspace.sequence.invalid";
            return;
        }
        found->source = std::move(next).Value();
        static_cast<void>(host.SetDocumentDirty(found->source->identity.instance, true));
    }
}  // namespace Horo::Editor
