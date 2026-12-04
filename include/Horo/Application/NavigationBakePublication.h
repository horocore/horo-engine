#pragma once

/** @file NavigationBakePublication.h @brief Immutable output of a successful Navigation bake. */

#include "Horo/Assets/AssetCookResult.h"
#include "Horo/Navigation/NavigationTileArtifact.h"

#include <cstddef>

namespace Horo::Application {
    /** @brief Last successfully published immutable generation; retained readers survive subsequent submissions. */
    struct NavigationBakePublication {
        Assets::AssetCookGeneration generation;
        Navigation::NavigationCookedTileSet tiles;
        std::size_t rebuiltTiles{};
        std::size_t reusedTiles{};
    };
}  // namespace Horo::Application
