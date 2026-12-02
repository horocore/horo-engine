#pragma once

/** @file WorldDocumentTypes.h
 * @brief Revision fences, read projections, and typed requests shared by partitioned-world consumers.
 */

#include "Horo/Editor/WorldBrowserQuery.h"
#include "Horo/Editor/WorldDocumentFence.h"
#include "Horo/Editor/WorldViewportBinding.h"
#include "Horo/WorldStreaming/WorldLayerDescriptor.h"
#include "Horo/WorldStreaming/WorldStreamingIdentity.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace Horo::Editor {
    /** @brief Undoable presentation filter; matching is exact UTF-8 substring, never locale-dependent. */
    struct WorldLayerOutlinerFilter final {
        std::string name;
        std::optional<WorldStreaming::WorldLayerOwnership> ownership;
        [[nodiscard]] auto operator<=>(const WorldLayerOutlinerFilter &) const noexcept = default;
    };

    /** @brief Inserts one explicitly identified layer at a document ordinal; IDs are never row indices. */
    struct CreateWorldLayer final {
        WorldStreaming::WorldLayerDescriptor layer;
        std::size_t position{};
    };

    /** @brief Moves an existing stable layer to its final ordinal in the complete unfiltered document. */
    struct ReorderWorldLayer final {
        WorldStreaming::StreamingLayerId layer;
        std::size_t position{};
    };

    /** @brief Changes the outliner filter without changing authored layers or current authoring context. */
    struct FilterWorldLayers final {
        WorldLayerOutlinerFilter filter;
    };

    /** @brief Selects an existing layer, or explicitly clears authoring context; filtering never retargets it. */
    struct SetCurrentWorldLayer final {
        std::optional<WorldStreaming::StreamingLayerId> layer;
    };

    /** @brief Canonical typed outliner intent, executed by the document/history owner. */
    using WorldLayerCommand = std::variant<CreateWorldLayer, ReorderWorldLayer, FilterWorldLayers, SetCurrentWorldLayer>;

    /** @brief One stable cell's source coverage, independent from cooked packages and runtime state. */
    struct WorldBrowserCell final {
        WorldStreaming::StreamingCellId id;
        std::uint32_t objects{};
        std::uint32_t openObjects{};
    };

    /** @brief Layer metadata and unfiltered authoring status, including always-present objects. */
    struct WorldBrowserLayer final {
        WorldStreaming::WorldLayerDescriptor descriptor;
        std::uint32_t objects{};
        std::uint32_t openObjects{};
        std::uint32_t alwaysPresentObjects{};
    };

    /** @brief Detached complete query output; source lease fences every row and survives owner teardown. */
    struct WorldBrowserSnapshot final {
        PartitionedWorldSnapshotLease source;
        std::vector<WorldBrowserLayer> layers;
        std::vector<WorldBrowserCell> cells;
    };
}  // namespace Horo::Editor
