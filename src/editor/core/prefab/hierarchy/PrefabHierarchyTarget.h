#pragma once

/** @file PrefabHierarchyTarget.h @brief Source-qualified identity of a prefab hierarchy selection. */
#include "Horo/Prefab/PrefabObjectIdentity.h"

#include <optional>

namespace Horo::Editor {
    /** @brief Stable placement or exact nested member; never a runtime entity or panel row ordinal. */
    struct PrefabHierarchyTarget final {
        Prefab::PrefabInstanceId instance;
        std::optional<Prefab::ExpandedPrefabObjectKey> member; /**< Empty selects the containing placement. */
        [[nodiscard]] auto operator<=>(const PrefabHierarchyTarget &) const noexcept = default;
    };
}  // namespace Horo::Editor
