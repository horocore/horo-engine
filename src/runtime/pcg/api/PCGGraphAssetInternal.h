#pragma once

#include "Horo/PCG/PCGGraphAsset.h"

namespace Horo::PCG::Detail {
    // Fixed wire extents shared by encoded-size validation and preallocation checks.
    inline constexpr std::size_t GraphEnvelopeBytes = 46;
    inline constexpr std::size_t EncodedNodeHeaderBytes = 26;
    inline constexpr std::size_t EncodedPinHeaderBytes = 12;
    inline constexpr std::size_t EncodedEdgeBytes = 40;
    inline constexpr std::size_t EncodedInputHeaderBytes = 26;

    [[nodiscard]] Result<std::size_t> ValidateAndCanonicalizeGraph(PCGGraphSourceData &candidate, const PCGGraphSourceContext &context,
                                                                   const PCGGraphSourceLimits &limits);
}  // namespace Horo::PCG::Detail
