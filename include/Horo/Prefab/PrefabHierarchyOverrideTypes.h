#pragma once

/** @file PrefabHierarchyOverrideTypes.h
 * @brief Inert child edit records shared by authored placements and source transactions.
 */
#include "Horo/Math/SceneMath.h"
#include "Horo/Prefab/PrefabObjectIdentity.h"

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
        [[nodiscard]] bool operator==(const AddPrefabChild &) const noexcept = default;
    };

    /** @brief Reparent or reorder an existing child only while its original edge still matches. */
    struct MovePrefabChild final {
        LocalObjectId expectedParent;
        LocalObjectId parent;
        [[nodiscard]] bool operator==(const MovePrefabChild &) const noexcept = default;
    };

    /** @brief Remove one child. Descendants require their own explicit move or removal. */
    struct RemovePrefabChild final {
        LocalObjectId expectedParent;
        [[nodiscard]] bool operator==(const RemovePrefabChild &) const noexcept = default;
    };

    /** @brief One operation per non-root local identity. Equal sibling keys tie-break on local ID. */
    struct PrefabHierarchyDelta final {
        LocalObjectId child;
        std::uint64_t orderKey;
        std::variant<AddPrefabChild, MovePrefabChild, RemovePrefabChild> action;
        [[nodiscard]] bool operator==(const PrefabHierarchyDelta &) const noexcept = default;
    };

    /** @brief Detached intent retained by the caller across failed resolutions and source reloads. */
    struct PrefabHierarchyOverrides final {
        Assets::AssetId asset;
        PrefabInstanceId instance;
        std::vector<PrefabHierarchyDelta> changes;
        [[nodiscard]] bool operator==(const PrefabHierarchyOverrides &) const noexcept = default;
    };

}  // namespace Horo::Prefab
