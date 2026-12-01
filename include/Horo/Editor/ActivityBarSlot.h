#pragma once

/** @file ActivityBarSlot.h @brief Value coordinates for activity bar placement commands and events. */

#include <cstddef>
#include <cstdint>

namespace Horo::Editor {
    /** @brief The workspace edge containing an activity group. */
    enum class ActivityBarRail : std::uint8_t {
        Left,
        Right,
        Bottom,
        DocumentTop,
    };

    /** @brief A position within one group of a workspace activity rail. */
    struct ActivityBarSlot {
        ActivityBarRail rail = ActivityBarRail::Left;
        std::size_t groupIndex = 0;
        std::size_t itemIndex = 0;

        friend bool operator==(const ActivityBarSlot &, const ActivityBarSlot &) = default;
    };
}  // namespace Horo::Editor
