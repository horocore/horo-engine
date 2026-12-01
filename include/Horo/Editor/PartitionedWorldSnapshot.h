#pragma once

/** @file PartitionedWorldSnapshot.h
 * @brief Immutable partitioned-world, working-set and selection publications for Editor readers.
 */

#include "Horo/Editor/PartitionedWorldDocument.h"
#include "Horo/Editor/WorldDocumentTypes.h"
#include "Horo/Foundation/Result.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Horo::SceneSource {
    struct SceneObjectSnapshot;
    struct ScenePrefabInstance;
}  // namespace Horo::SceneSource

namespace Horo::Editor {
    class PartitionedWorldWorkspace;
    class SceneDocument;

    /** @brief Read lease over one actual immutable SceneDocument.
     * @details Include Horo/Scene/SceneSourceModel.h when consuming object or prefab spans.
     */
    class WorldPageContentLease final {
    public:
        /** @brief Returns admitted authored objects. @return Owner-independent view retained by this lease. */
        [[nodiscard]] std::span<const SceneSource::SceneObjectSnapshot> Objects() const noexcept;
        /** @brief Returns admitted prefab placements. @return Owner-independent view retained by this lease. */
        [[nodiscard]] std::span<const SceneSource::ScenePrefabInstance> PrefabInstances() const noexcept;
        /** @brief Queries actual document dirty state. @return Whether content requires explicit save/discard. */
        [[nodiscard]] bool IsDirty() const noexcept;

    private:
        friend class PartitionedWorldWorkspace;
        std::shared_ptr<const SceneDocument> document_;
    };

    /** @brief One loaded page charged to the editor owner, independently of runtime residency. */
    struct WorldLoadedPage final {
        WorldStreaming::WorldAuthoringPageDescriptor head;
        WorldPageContentLease content;
        std::size_t sourceBytes{}; /**< Admission charge; not a measurement of allocator memory. */
        bool pinned{};             /**< Explicit owner-local pin; does not bypass capacity. */
    };

    /** @brief Immutable read lease; retained leases survive replacement, close and workspace destruction. */
    struct PartitionedWorldSnapshot final {
        WorldDocumentFence fence;
        PartitionedWorldDocument document;
        std::vector<Assets::AssetId> openPages; /**< Transient authoring working set, never runtime residency. */
        WorldLayerOutlinerFilter layerFilter;
        std::optional<WorldStreaming::StreamingLayerId> currentLayer;
        std::size_t layerUndoCount{};
        std::size_t layerRedoCount{};
        std::vector<WorldLoadedPage> loadedPages;
        std::vector<WorldStreaming::WorldAuthoringObjectAddress> selectedObjects; /**< Transient selection; never runtime entities. */
        std::optional<WorldStreaming::WorldAuthoringObjectAddress> primary;       /**< Optional selected primary address. */
        bool dirty{}; /**< Authored metadata changed since explicit Open/Replace; never an assertion of disk durability. */
    };

    /** @brief Finite query budgets; automatic plus effective cell lists share the aggregate ceiling. */
    struct WorldObjectInspectionLimits final {
        std::uint32_t maximumCellsPerObject{4096};
        std::uint32_t maximumTotalCells{65536};
    };

    /** @brief Complete explanation for one selected exact source object, including unloaded-page metadata.
     * @details A diagnostic preserves the source bounds/override and available automatic coverage; no effective placement is claimed.
     * Always-present objects have NonSpatial placement and empty coverage. Spanning means coverage of more than one cell;
     * requiresDirective means coverage exceeds the authored direct-cell threshold.
     */
    struct WorldObjectInspection final {
        PartitionedWorldObject source;
        std::vector<WorldStreaming::StreamingCellId> automaticCells;
        std::vector<WorldStreaming::StreamingCellId> placementCells;
        bool spanning{};
        bool requiresDirective{};
        std::optional<WorldStreaming::WorldSpanningObjectPlacement> placement;
        std::optional<Error> diagnostic; /**< Original WorldStreaming validation identity; never replaced by display text. */
    };

    /** @brief Immutable selection explanation tied to the exact source AND selection publication. */
    struct WorldObjectSelectionInspection final {
        WorldDocumentFence fence;
        std::optional<WorldStreaming::WorldAuthoringObjectAddress> primary;
        std::vector<WorldObjectInspection> objects; /**< Stable selection order. Empty selection is valid. */
    };

    /** @brief Shared immutable Inspector result; no source, runtime or widget mutation capability. */
    using WorldObjectInspectionLease = std::shared_ptr<const WorldObjectSelectionInspection>;
}  // namespace Horo::Editor
