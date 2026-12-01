#pragma once

/** @file RecentAiAsset.h @brief Stable Asset Browser history entry for an authored AI resource. */

#include "Horo/Assets/AssetId.h"

#include <string>

namespace Horo::Editor {
    /** @brief Project-workspace recency keyed by a registered asset identity and type. */
    struct RecentAiAsset final {
        Assets::AssetId asset;
        Assets::AssetTypeId type;
        std::string path;
        bool available{true};
    };
}  // namespace Horo::Editor
