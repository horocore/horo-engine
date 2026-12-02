#pragma once

/**
 * @file WorldPartitionBounds.h
 * @brief Canonical inclusive bounds for world content.
 */

#include "Horo/Math/WorldCoordinate64.h"

#include <compare>

namespace Horo::WorldStreaming {
    /** @brief Exact inclusive world-space content bounds in canonical millimeters. */
    struct WorldPartitionBounds final {
        Math::WorldCoordinate64 minimum{}; /**< Inclusive minimum content coordinate. */
        Math::WorldCoordinate64 maximum{}; /**< Inclusive maximum content coordinate. */

        [[nodiscard]] constexpr auto operator<=>(const WorldPartitionBounds &) const noexcept = default;
    };
}  // namespace Horo::WorldStreaming
