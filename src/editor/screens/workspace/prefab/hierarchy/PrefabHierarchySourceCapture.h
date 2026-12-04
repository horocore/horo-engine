#pragma once

/** @file PrefabHierarchySourceCapture.h @brief Callback contract for explicit workspace Prefab source capture. */

#include "Horo/Assets/AssetId.h"
#include "Horo/Foundation/Result.h"

#include <functional>
#include <span>

namespace Horo {
    class CancellationToken;
}

namespace Horo::Assets {
    class AssetRegistrySnapshot;
}

namespace Horo::Prefab {
    class PrefabLimitProfile;
}

namespace Horo::Editor {
    struct PreparedPrefabHierarchySources;

    /** @brief Explicit host-owned loader; no application discovery or filesystem work is allowed in Draw. */
    using PrefabHierarchySourceCapture =
        std::function<Result<PreparedPrefabHierarchySources>(const Assets::AssetRegistrySnapshot &, std::span<const Assets::AssetId>,
                                                             const Prefab::PrefabLimitProfile &, const CancellationToken &)>;
}  // namespace Horo::Editor
