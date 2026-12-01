#pragma once

/** @file WorldSourceToolCommand.h
 * @brief Fenced world source authoring requests emitted by the viewport.
 */

#include "Horo/Editor/WorldSourceEdit.h"

#include <cstdint>

namespace Horo::Editor {
    /** @brief The source authoring operation requested by the viewport. */
    enum class WorldSourceToolAction : std::uint8_t {
        Create,
        Edit,
        Remove,
        Undo,
        Redo
    };

    /** @brief Requires both the document fence and the active viewport binding at dispatch. */
    struct WorldSourceToolCommand {
        WorldSourceToolAction action{};
        WorldSourceEdit edit;
        Math::WorldCoordinate64 globalOrigin;
        std::uint64_t viewRevision{};
    };
}  // namespace Horo::Editor
