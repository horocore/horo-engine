#pragma once

/** @file DecisionGraphLayoutFwd.h @brief Shared layout root type for detached Decision document publications. */

#include <vector>

namespace Horo::Editor {
    struct DecisionNodePlacement;

    /** @brief Bounded ordered set of position overrides separate from Decision topology. */
    using DecisionGraphLayout = std::vector<DecisionNodePlacement>;
}  // namespace Horo::Editor
