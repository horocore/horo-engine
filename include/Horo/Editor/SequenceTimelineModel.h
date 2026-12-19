#pragma once

/** @file SequenceTimelineModel.h @brief Transient timeline state and track availability. */

#include "Horo/Cinematic/SequenceAsset.h"
#include "Horo/Editor/SequenceTimelineState.h"

namespace Horo::Editor {
    /** @brief Prefer the playback lane, then an empty editable lane, then legacy metadata.
     * @param tracks Document lanes. @return Lane index or tracks.size() if no camera lane exists. */
    [[nodiscard]] std::size_t CameraLaneIndex(std::span<const Cinematic::SequenceTrackSchema> tracks) noexcept;

    /** @brief Selects the lane and copies the exact key at the playhead, preserving the captured key between samples.
     * @param track Authored lane. @param state Transient controls for the active document. */
    void SelectTimelineKey(const Cinematic::SequenceTrackSchema &track, SequenceTimelineState &state) noexcept;

    /** @brief Refreshes controls and removes obsolete filters after undo or redo.
     * @param asset Restored source. @param state Transient controls for the active document. */
    void RestoreTimelineSelection(const Cinematic::SequenceAsset &asset, SequenceTimelineState &state) noexcept;

    /** @brief Picks the nearest visible authored key inside a normalized pointer radius, otherwise scrubs freely.
     * @param state Clamped viewport. @param duration Sequence length in frames.
     * @param keys Ordered scalar keys. @param position Horizontal fraction. @param radius Hit radius as a fraction of width.
     * @return Visible source frame. */
    [[nodiscard]] std::uint64_t PickTimelineFrame(const SequenceTimelineState &state, std::uint64_t duration,
                                                  std::span<const Cinematic::ScalarCurveKey> keys, double position, double radius) noexcept;

    /** @brief Reports delivered track types available in the foundation view.
     * @param type Source track type. @return True for implemented transform, property, camera-cut and event tracks. */
    [[nodiscard]] bool IsTimelineTrackAvailable(Cinematic::SequenceTrackType type) noexcept;
}  // namespace Horo::Editor
