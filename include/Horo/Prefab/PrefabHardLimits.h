#pragma once

/** @file PrefabHardLimits.h @brief Immutable storage and processing ceilings for prefab data. */

#include <cstddef>

namespace Horo::Prefab {
    /** @brief Immutable engine safety ceilings for every bounded prefab capability. */
    struct PrefabHardLimits final {
        static constexpr std::size_t SourceDocumentBytes = 32U * 1024U * 1024U; /**< Encoded UTF-8 source-document bytes. */
        static constexpr std::size_t SourceJsonDepth = 32;                      /**< Canonical source JSON nesting depth. */
        static constexpr std::size_t SourceHierarchyDepth = 16;
        static constexpr std::size_t SourceObjectCount = 256;
        static constexpr std::size_t SourcePayloadBytes = 4U * 1024U * 1024U;
        static constexpr std::size_t ExpandedPayloadBytes = 4U * 1024U * 1024U;
        static constexpr std::size_t CookedPayloadBytes = 4U * 1024U * 1024U;
        static constexpr std::size_t ComponentsPerObject = 64;
        static constexpr std::size_t ObjectNameBytes = 256;
        static constexpr std::size_t ReferencedAssets = 256;
        static constexpr std::size_t DirectNestedPlacements = 256;
        static constexpr std::size_t VariantInheritanceDepth = 8;
        static constexpr std::size_t NestedPrefabDepth = 16;
        static constexpr std::size_t OverrideRecords = 16'384;
        static constexpr std::size_t ConflictAndOrphanRecords = 16'384;
        static constexpr std::size_t PropertyPathSegments = 32;
        static constexpr std::size_t OverrideValueBytes = 1U * 1024U * 1024U;
        static constexpr std::size_t OverrideSetBytes = 16U * 1024U * 1024U;
        static constexpr std::size_t BindingSlots = 64;
        static constexpr std::size_t BindingUses = 256;
        static constexpr std::size_t InstanceBindings = 64;
        static constexpr std::size_t RuntimeSpawnDepth = 8;
    };
}  // namespace Horo::Prefab
