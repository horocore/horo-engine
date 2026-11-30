#include "AssetBrowserPaneLayout.h"

#include <algorithm>
#include <cmath>

namespace Horo::Editor {
    /** @copydoc ComputeAssetBrowserGridMetrics */
    AssetBrowserGridMetrics ComputeAssetBrowserGridMetrics(const float availableWidth) noexcept {
        const float safeWidth = std::max(1.0F, availableWidth);
        const float track = AssetBrowserLayout::CardMaximumWidth + AssetBrowserLayout::GridGap;
        const auto columns = static_cast<std::size_t>(std::max(1.0F, std::floor((safeWidth + AssetBrowserLayout::GridGap) / track)));
        const float cardWidth = std::min(safeWidth, AssetBrowserLayout::CardMaximumWidth);
        return {.columns = columns, .cardWidth = cardWidth};
    }
}  // namespace Horo::Editor
