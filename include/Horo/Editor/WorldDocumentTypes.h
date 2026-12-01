#pragma once

/** @file WorldDocumentTypes.h
 * @brief Revision fences, read projections, and typed requests shared by partitioned-world consumers.
 */

#include "Horo/Assets/AssetId.h"
#include "Horo/Foundation/StrongId.h"
#include "Horo/Math/WorldCoordinate64.h"
#include "Horo/WorldStreaming/WorldPartitionDescriptor.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace Horo::Editor {
    struct PartitionedWorldSnapshot;

    /** @brief Stable failures owned by the Editor document boundary. */
    namespace WorldDocumentErrors {
        /** @brief Malformed source metadata, owner identity or resource ceilings. */
        extern const ErrorCodeDescriptor Invalid;
        /** @brief Unknown source schema, policy or lifecycle disposition. */
        extern const ErrorCodeDescriptor Unsupported;
        /** @brief Duplicate identities or inconsistent world/page/layer membership. */
        extern const ErrorCodeDescriptor Conflict;
        /** @brief Owner, incarnation, snapshot revision or page successor no longer matches. */
        extern const ErrorCodeDescriptor Stale;
        /** @brief Source metadata or transient working-set capacity is exceeded. */
        extern const ErrorCodeDescriptor Capacity;
        /** @brief No open document or owner admission is cancelling/closed. */
        extern const ErrorCodeDescriptor Lifecycle;
        /** @brief Dirty source metadata cannot be silently discarded. */
        extern const ErrorCodeDescriptor Dirty;
        /** @brief Cancellation was observed before a publication. */
        extern const ErrorCodeDescriptor Cancelled;
        /** @brief Service access was attempted from a non-owning thread. */
        extern const ErrorCodeDescriptor WrongThread;
        /** @brief Workspace generation or publication revision cannot advance without wrapping. */
        extern const ErrorCodeDescriptor Exhausted;
    }  // namespace WorldDocumentErrors

    namespace Detail {
        struct WorldDocumentGenerationTag;
        struct WorldDocumentRevisionTag;
    }  // namespace Detail

    /** @brief Non-wrapping incarnation issued by one workspace owner. */
    using WorldDocumentGeneration = Foundation::Detail::NonZeroId64<Detail::WorldDocumentGenerationTag, WorldDocumentErrors::Invalid>;
    /** @brief Non-wrapping publication sequence, including transient working-set changes. */
    using WorldDocumentRevision = Foundation::Detail::NonZeroId64<Detail::WorldDocumentRevisionTag, WorldDocumentErrors::Invalid>;

    /** @brief Exact workspace, incarnation and publication required by every mutation. */
    struct WorldDocumentFence final {
        Assets::AssetId owner{};
        WorldDocumentGeneration generation{};
        WorldDocumentRevision revision{};
        [[nodiscard]] auto operator<=>(const WorldDocumentFence &) const noexcept = default;
    };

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

    /** @brief Shared immutable snapshot safe for synchronized handoff to readers. */
    using PartitionedWorldSnapshotLease = std::shared_ptr<const PartitionedWorldSnapshot>;

    /** @brief One coherent world-view capture. The camera/renderer use meters relative to this exact global origin.
     * Host increments viewRevision whenever the origin or active view changes, independently of source document revisions. */
    struct WorldViewportBinding final {
        PartitionedWorldSnapshotLease snapshot;
        Math::WorldCoordinate64 globalOrigin;
        std::uint64_t viewRevision{};
    };

    /** @brief Authoring working-set filter; never represents runtime residency. */
    enum class WorldBrowserStatus : std::uint8_t {
        All,
        Open,
        Closed,
        Mixed
    };

    /** @brief Bounded presentation query over one exact canonical document publication. */
    struct WorldBrowserQuery final {
        std::string search; /**< UTF-8 substring, ASCII case insensitive; at most 256 bytes. */
        std::optional<WorldStreaming::StreamingLayerId> layer;
        WorldBrowserStatus status{WorldBrowserStatus::All};
        std::uint32_t maximumCells{8192}; /**< Finite output ceiling, at most 65536; overflow rejects the whole query. */
        [[nodiscard]] auto operator<=>(const WorldBrowserQuery &) const noexcept = default;
    };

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
