#pragma once

/** @file PCGPreviewOverlay.h @brief Immutable generated preview output and its source fence. */

#include "Horo/Editor/PCGDocumentSessionId.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/PCG/PCGCpuEvaluator.h"

#include <compare>
#include <cstdint>

namespace Horo::Editor {
    /** @brief Exact document/provider fence; memory lifetime alone does not imply currentness. */
    struct PCGPreviewFence final {
        DocumentSessionId session;
        std::uint64_t documentRevision{};
        std::uint64_t catalogRevision{};
        Sha256Digest sourceState{};
        PCG::SpatialSnapshotId snapshot;
        PCG::SpatialProviderId provider;
        PCG::SpatialSourceId providerSource;
        PCG::SpatialRevision providerRevision;
        std::uint64_t originEpoch{};
        auto operator<=>(const PCGPreviewFence &) const = default;
    };

    /** @brief Disposable immutable overlay; generated outputs retain node/pin identities and point transforms/bounds. */
    struct PCGPreviewOverlay final {
        std::uint64_t request{};
        PCGPreviewFence fence;
        PCG::PCGCpuCandidate candidate;
    };
}  // namespace Horo::Editor
