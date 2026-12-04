#pragma once

/** @file EditorViewportCrossFadeCapacity.h @brief Capacity observation for admitting a viewport camera cross-fade. */

#include <cstdint>

namespace Horo::Editor {
    /** @brief Observable reserved-view capacity from the selected private viewport owner. */
    struct EditorViewportCrossFadeCapacity final {
        std::uint64_t generation{};
        std::uint8_t availableViews{};
    };
}  // namespace Horo::Editor
