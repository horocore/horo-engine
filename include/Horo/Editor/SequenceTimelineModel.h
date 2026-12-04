#pragma once

/** @file SequenceTimelineModel.h @brief Transient timeline state and track availability. */

#include "Horo/Cinematic/SequenceAsset.h"
#include "Horo/Editor/SequenceTimelineState.h"

namespace Horo::Editor {
    /** @brief Reports delivered track types available in the foundation view.
     * @param type Source track type. @return True for implemented transform, property, camera-cut and event tracks. */
    [[nodiscard]] bool IsTimelineTrackAvailable(Cinematic::SequenceTrackType type) noexcept;
}  // namespace Horo::Editor
