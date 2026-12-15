#pragma once

/** @file SequenceTimelineModel.h @brief Transient timeline state and track availability. */

#include "Horo/Cinematic/SequenceAsset.h"
#include "Horo/Editor/SequenceTimelineState.h"

namespace Horo::Editor {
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
