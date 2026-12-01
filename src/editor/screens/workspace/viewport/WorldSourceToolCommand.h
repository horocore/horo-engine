#pragma once

/** @file WorldSourceToolCommand.h
 * @brief Fenced world source authoring requests emitted by the viewport.
 */

#include "Horo/Editor/WorldDocumentTypes.h"
#include "Horo/Math/WorldCoordinate64.h"
#include "Horo/WorldStreaming/WorldStreamingIdentity.h"

#include <cstdint>
#include <memory>

namespace Horo::Editor {
    struct PartitionedWorldSource;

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
        WorldDocumentFence expected;
        WorldStreaming::StreamingSourceId source;
        std::shared_ptr<const PartitionedWorldSource> draft; /**< Captured on explicit create or edit submission. */
        Math::WorldCoordinate64 globalOrigin;
        std::uint64_t viewRevision{};
    };
}  // namespace Horo::Editor
