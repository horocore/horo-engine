#pragma once

/** @file CinematicTime.h @brief Shared exact timeline position for curves and sequence playback. */

#include <cstdint>

namespace Horo::Cinematic {
    /** @brief Exact timeline tick used by cooked scalar curves. */
    using CurveTime = std::int64_t;

    /** @brief Exact sequence timeline position shared with cooked curve sampling. */
    using SequenceTime = CurveTime;
}  // namespace Horo::Cinematic
