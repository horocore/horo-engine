#pragma once

/** @file WorkspaceDockPlacement.h
 * @brief Typed dock area and split slot selected by a workspace interaction.
 */

#include "Horo/Editor/WorkspaceDockArea.h"

#include <optional>

namespace Horo::Editor {
    enum class BottomDockSlot {
        Left,
        Right
    };
    enum class SideDockSlot {
        Top,
        Bottom
    };

    /** @brief Full-area or split-slot placement for one panel. */
    struct WorkspaceDockPlacement final {
        WorkspaceDockArea area{WorkspaceDockArea::Document};
        std::optional<SideDockSlot> sideSlot;
        std::optional<BottomDockSlot> bottomSlot;

        friend bool operator==(const WorkspaceDockPlacement &, const WorkspaceDockPlacement &) = default;
    };
}  // namespace Horo::Editor
