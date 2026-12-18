#include "SequenceDocumentView.h"

#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/SequenceTimelineControl.h"

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <imgui.h>
#include <limits>
#include <string>
#include <string_view>

namespace Horo::Editor {
    /** @copydoc DrawSequenceDocumentView */
    std::optional<SequenceTimelineIntent> DrawSequenceDocumentView(const SequenceDocumentFrame &frame,
                                                                   const ILocalizationService &localization, const Theme::Fonts &fonts) {
        const auto text = [&](const std::string_view key) -> const std::string & {
            return localization.Get("editor", key);
        };
        const Ui::SequenceTimelineLabels labels{
            .zoom = text("workspace.sequence.zoom"),
            .scroll = text("workspace.sequence.scroll"),
            .playhead = text("workspace.sequence.playhead"),
            .noContext = text("workspace.sequence.no_context"),
            .unavailable = text("workspace.sequence.unavailable"),
            .empty = text("workspace.sequence.empty"),
            .keys = text("workspace.sequence.keys"),
            .value = text("workspace.sequence.value"),
            .interpolation = text("workspace.sequence.interpolation"),
            .modes = {text("workspace.sequence.constant"), text("workspace.sequence.linear"), text("workspace.sequence.cubic"),
                      text("workspace.sequence.hermite")},
            .incomingFrames = text("workspace.sequence.incoming_frames"),
            .outgoingFrames = text("workspace.sequence.outgoing_frames"),
            .incoming = text("workspace.sequence.incoming"),
            .outgoing = text("workspace.sequence.outgoing"),
            .set_key = text("workspace.sequence.set_key"),
            .move_key = text("workspace.sequence.move_key"),
            .delete_key = text("workspace.sequence.delete_key"),
            .undo = text("workspace.sequence.undo"),
            .redo = text("workspace.sequence.redo"),
            .save = text("workspace.sequence.save"),
            .solo = text("workspace.sequence.solo"),
            .mute = text("workspace.sequence.mute"),
            .sample = text("workspace.sequence.sample"),
            .record = text("workspace.sequence.record"),
            .compact = text("workspace.sequence.compact"),
            .linear_only = text("workspace.sequence.linear_only"),
            .add_property = text("workspace.sequence.add_property"),
            .camera_object = text("workspace.sequence.camera_object"),
            .preview_camera = text("workspace.sequence.preview_camera"),
            .play = text("workspace.sequence.play"),
            .pause = text("workspace.sequence.pause"),
            .reload = text("workspace.sequence.reload"),
            .trackTypes = {text("workspace.sequence.transform"), text("workspace.sequence.property"), text("workspace.sequence.camera_cut"),
                           text("workspace.sequence.event"), text("workspace.sequence.audio"), text("workspace.sequence.sub_sequence"),
                           text("workspace.sequence.animation")},
        };
        // Keep the active controls attached to the document that owns the interaction.
        std::array<char, std::numeric_limits<std::uint64_t>::digits10 + 1> id{};
        const auto end = std::to_chars(id.data(), id.data() + id.size(), frame.document.Value()).ptr;
        ImGui::PushID(id.data(), end);
        SequenceTimelineState draft = frame.timeline;
        const bool changed = Ui::SequenceTimeline(frame.asset, draft, labels, fonts);
        ImGui::PopID();
        if (changed)
            return SequenceTimelineIntent{frame.document, draft};
        return std::nullopt;
    }
}  // namespace Horo::Editor
