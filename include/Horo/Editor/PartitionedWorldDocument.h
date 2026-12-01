#pragma once

/** @file PartitionedWorldDocument.h
 * @brief Owned authored partitioned-world metadata, independent of page content or runtime state.
 */

#include "Horo/Editor/WorldSourceEdit.h"
#include "Horo/WorldStreaming/WorldAuthoringContract.h"
#include "Horo/WorldStreaming/WorldSpanningObjectPlan.h"
#include "Horo/WorldStreaming/WorldSpatialObjectDescriptor.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace Horo::Editor {
    /** @brief Authored settings; no cooked cells, packages or mounted runtime state are required. */
    struct PartitionedWorldSettings final {
        WorldStreaming::WorldPartitionId partition{};
        WorldStreaming::WorldPartitionBounds bounds{};
        WorldStreaming::WorldCellQuantizationPolicy grid;
        std::uint32_t maximumDirectCellsPerObject{1}; /**< Source spanning-policy threshold; at most 4096. */
    };

    /** @brief One persistent object address and its stable authored layer membership. */
    struct PartitionedWorldObject final {
        WorldStreaming::WorldSpatialObjectDescriptor descriptor{};
        WorldStreaming::StreamingLayerId layer{};
        std::uint8_t assignmentLod{};
        std::optional<WorldStreaming::WorldSpanningObjectDirective> spanning; /**< Exact source override, never widget state. */
        std::optional<WorldStreaming::WorldObjectAnchor> anchor; /**< Explicit canonical position, independent of local Scene transforms. */
        [[nodiscard]] auto operator<=>(const PartitionedWorldObject &) const noexcept = default;
    };

    /** @brief Complete immutable source-page revision, not a cooked streaming cell. */
    struct PartitionedWorldPage final {
        WorldStreaming::WorldAuthoringPageDescriptor head{};
        std::vector<PartitionedWorldObject> objects;
        [[nodiscard]] auto operator<=>(const PartitionedWorldPage &) const noexcept = default;
    };

    /** @brief Owned editable source metadata; pages may describe unloaded geometry. */
    struct PartitionedWorldDocument final {
        std::uint16_t version{1}; /**< In-memory model schema; not a persistent file-format version. */
        PartitionedWorldSettings settings;
        std::vector<WorldStreaming::WorldLayerDescriptor> layers;
        std::vector<PartitionedWorldPage> pages;
        std::vector<PartitionedWorldSource> sources; /**< Canonical authored sources, never an independent viewport store. */
    };
}  // namespace Horo::Editor
