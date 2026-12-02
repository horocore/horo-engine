#pragma once

/** @file WorldViewportBinding.h @brief Binds a World publication to its exact viewport origin. */

#include "Horo/Editor/WorldDocumentFence.h"
#include "Horo/Math/WorldCoordinate64.h"

#include <cstdint>

namespace Horo::Editor {
    /** @brief One coherent world-view capture. The camera/renderer use meters relative to this exact global origin.
     * Host increments viewRevision whenever the origin or active view changes, independently of source document revisions. */
    struct WorldViewportBinding final {
        PartitionedWorldSnapshotLease snapshot;
        Math::WorldCoordinate64 globalOrigin;
        std::uint64_t viewRevision{};
    };
}  // namespace Horo::Editor
