#pragma once

/** @file WorldLayerIntent.h @brief Revision-fenced world layer authoring requests. */
#include "Horo/Editor/PartitionedWorldWorkspace.h"

#include <cstdint>
#include <optional>

namespace Horo::Editor {
    /** @brief Actions routed by the workspace for a world layer publication. */
    enum class WorldLayerAction : std::uint8_t {
        None,
        Execute,
        Undo,
        Redo,
        Create
    };

    /** @brief An action against one captured publication, with a typed command for Execute. */
    struct WorldLayerIntent final {
        WorldLayerAction action{};
        WorldDocumentFence expected;
        std::optional<WorldLayerCommand> command;
    };
}  // namespace Horo::Editor
