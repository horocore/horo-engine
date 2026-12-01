#pragma once

/** @file LatticeQueryAuthoringFactory.h @brief Composition port for creating an initial lattice query source. */

#include "Horo/AI/AIIdentity.h"
#include "Horo/Foundation/Result.h"

#include <cstdint>
#include <string>

namespace Horo::AI {
    class EnvironmentQueryAsset;
    struct QueryPointLattice;

    /** @brief Pure initial-source factory installed by the application with the matching provider registry. */
    using LatticeQueryAuthoringFactory = Result<EnvironmentQueryAsset> (*)(QueryId, QueryStageId, QueryResultSchemaId, std::string,
                                                                           const QueryPointLattice &, std::uint32_t);
}  // namespace Horo::AI
