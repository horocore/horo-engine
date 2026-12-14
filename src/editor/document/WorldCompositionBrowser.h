#pragma once

/** @file WorldCompositionBrowser.h @brief Bounded read-only World Composition metadata query. */

#include "Horo/Editor/WorldDocumentTypes.h"
#include "Horo/Foundation/Result.h"

#include <span>
#include <stop_token>
#include <vector>

namespace Horo::Editor {
    struct PartitionedWorldDocument;

    /** @brief Complete query rows ready for the caller to attach to their admitted source lease. */
    struct WorldBrowserRows final {
        std::vector<WorldBrowserLayer> layers;
        std::vector<WorldBrowserCell> cells;
    };

    /** @brief Derives browser rows from admitted metadata and its exact working set without reading page content.
     * @param document Canonical admitted source metadata.
     * @param openPages Authoring working set from the same publication, borrowed for this call.
     * @param query Exact requested filters and output ceiling.
     * @param cancellation Cooperative cancellation observer.
     * @return Complete rows or a typed rejection. The calling owner establishes the publication fence before querying.
     */
    [[nodiscard]] Result<WorldBrowserRows> BuildWorldBrowserRows(const PartitionedWorldDocument &document,
                                                                 std::span<const Assets::AssetId> openPages, const WorldBrowserQuery &query,
                                                                 std::stop_token cancellation = {});
}  // namespace Horo::Editor
