#pragma once

/** @file WorldWorkspacePresentation.h @brief Detached World document and preview state published to the workspace. */

#include "Horo/Editor/WorldDocumentTypes.h"
#include "Horo/Foundation/OperationId.h"
#include "Horo/Foundation/Result.h"

#include <memory>
#include <optional>
#include <string>

namespace Horo::Editor {
    struct WorldStreamingPreviewGeometry;

    /** @brief Values projected by the World owner for synchronous workspace presentation. */
    struct WorldWorkspacePresentation final {
        WorldViewportBinding viewport;
        std::shared_ptr<const WorldStreamingPreviewGeometry> streamingPreview;
        std::optional<Error> streamingPreviewError;
        std::optional<Error> streamingMountError;
        std::string streamingIndexPath;
        bool streamingPreparing{};
        std::optional<Error> sourceError;
        std::optional<Error> layerFailure;      /**< Canonical layer failure; presentation resolves localized copy. */
        PartitionedWorldSnapshotLease document; /**< Immutable capture from the controller's canonical owner. */
        std::optional<WorldBrowserSnapshot> browser;
        WorldBrowserQuery browserQuery;
        std::optional<Error> documentError;
        std::string documentSource;
        bool bakeAvailable{};
        std::optional<OperationId> bakeOperation;
        bool bakeCurrent{}; /**< Exact published output matches current source and project capture. */
    };
}  // namespace Horo::Editor
