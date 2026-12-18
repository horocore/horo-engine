#pragma once

/** @file SequenceTimelineControl.h @brief The shared Editor sequence timeline. */

#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/SequenceTimelineModel.h"

#include <array>
#include <string>

namespace Horo::Editor::Ui {
    /** @brief Localized copy supplied by the workspace host to the shared timeline control. */
    struct SequenceTimelineLabels {
        std::string zoom;
        std::string scroll;
        std::string playhead;
        std::string noContext;
        std::string unavailable;
        std::string empty;
        std::string keys;
        std::string value;
        std::string interpolation;
        std::array<std::string, static_cast<std::size_t>(Cinematic::CurveInterpolation::Count)> modes;
        std::string incomingFrames;
        std::string outgoingFrames;
        std::string incoming;
        std::string outgoing;
        std::string set_key;
        std::string move_key;
        std::string delete_key;
        std::string undo;
        std::string redo;
        std::string save;
        std::string solo;
        std::string mute;
        std::string sample;
        std::string record;
        std::string compact;
        std::string linear_only;
        std::string add_property;
        std::string camera_object;
        std::string preview_camera;
        std::string play;
        std::string pause;
        std::string reload;
        std::array<std::string, static_cast<std::size_t>(Cinematic::SequenceTrackType::Count)> trackTypes;
    };

    /** @brief Draws themed native navigation controls and token-backed track lanes without authoring mutations.
     * @param asset Immutable authored sequence metadata. @param state Transient timeline state updated by interaction.
     * @param labels Localized visible copy. @param fonts Shared editor typography.
     * @return True when transient presentation changed; source data is never modified. */
    [[nodiscard]] bool SequenceTimeline(const Cinematic::SequenceAsset &asset, SequenceTimelineState &state,
                                        const SequenceTimelineLabels &labels, const Theme::Fonts &fonts);
}  // namespace Horo::Editor::Ui
