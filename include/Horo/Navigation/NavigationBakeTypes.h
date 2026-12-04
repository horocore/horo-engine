#pragma once

/** @file NavigationBakeTypes.h @brief Bake execution and resource limits shared by owners and read-only clients. */

#include "Horo/Foundation/Time.h"

#include <cstddef>
#include <cstdint>

namespace Horo::Navigation {
    /** @brief Closed execution contracts; validation owns neither builder work nor publication acknowledgement. */
    enum class NavigationBakeExecutionMode : std::uint8_t {
        BuildAndPublish,
        ValidateOnly,
        Count,
    };

    /** @brief Hard resource and drain bounds copied from one grounded bake profile. */
    struct NavigationBakeJobBudget final {
        std::size_t maximumConcurrentJobs{1};
        std::uint64_t maximumResidentBytes{1};
        std::uint64_t maximumTemporaryBytes{1};
        std::size_t maximumWorkItems{1};
        std::uint64_t maximumWorkUnits{1};
        Duration childDrainTimeout{Duration::FromMilliseconds(30'000)};
    };
}  // namespace Horo::Navigation
