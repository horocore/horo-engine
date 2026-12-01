#pragma once

/** @file EnvironmentQueryCreationRequest.h @brief Initial authored query data. */

#include "Horo/AI/EnvironmentQueryAuthoringValues.h"

#include <cstdint>
#include <optional>
#include <string>

namespace Horo::Editor {
    /** @brief Confirmed creation with an explicit directory and typed native query options. */
    struct EnvironmentQueryCreationRequest final {
        std::string directory;
        std::string name;
        AI::QueryPointLattice lattice;
        std::uint32_t maximumResults{};
        std::optional<AI::QueryPointDistanceTest> distance;
        std::optional<AI::QueryPerceptionMatch> perception; /**< Present for an Actor Perception query. */
        AI::AlternatePointGenerator alternateGenerator;
    };
}  // namespace Horo::Editor
