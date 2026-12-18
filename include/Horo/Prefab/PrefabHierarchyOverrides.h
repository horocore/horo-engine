#pragma once

/** @file PrefabHierarchyOverrides.h
 * @brief Instance-local hierarchy transactions over a concrete prefab source.
 */
#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Prefab/PrefabDocument.h"

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace Horo::Prefab {
    /** @brief A new local child with no inherited component or behavior payloads. */
    struct AddPrefabChild final {
        LocalObjectId parent;
        std::string name;
        Math::Transform transform;
    };

    /** @brief Reparent or reorder an existing child only while its original edge still matches. */
    struct MovePrefabChild final {
        LocalObjectId expectedParent;
        LocalObjectId parent;
    };

    /** @brief Remove one child. Descendants require their own explicit move or removal. */
    struct RemovePrefabChild final {
        LocalObjectId expectedParent;
    };

    /** @brief One operation per non-root local identity. Equal sibling keys tie-break on local ID. */
    struct PrefabHierarchyDelta final {
        LocalObjectId child;
        std::uint64_t orderKey;
        std::variant<AddPrefabChild, MovePrefabChild, RemovePrefabChild> action;
    };

    /** @brief Detached intent retained by the caller across failed resolutions and source reloads. */
    struct PrefabHierarchyOverrides final {
        Assets::AssetId asset;
        PrefabInstanceId instance;
        std::vector<PrefabHierarchyDelta> changes;
    };

    /** @brief Prepare a complete instance hierarchy without modifying the source or edit history.
     * @param source Current concrete source. Unedited siblings use their stable local ID as order key.
     * @param instance Placement being edited. Cross-instance intent is rejected.
     * @param overrides Original edits, including prior parent edges for reconciliation.
     * @param limits Captured source and override budgets.
     * @param cancellation Cooperative cancellation before candidate publication.
     * @return A detached document for this placement, or a typed rejection with all inputs retained.
     */
    [[nodiscard]] Result<PrefabDocument> PreparePrefabHierarchyOverrides(const PrefabDocument &source, PrefabInstanceId instance,
                                                                         const PrefabHierarchyOverrides &overrides,
                                                                         const PrefabLimitProfile &limits,
                                                                         const CancellationToken &cancellation = {});
}  // namespace Horo::Prefab
