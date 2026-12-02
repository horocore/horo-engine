#pragma once

/** @file DecisionPlanKind.h @brief Runtime plan families persisted by Decision sources. */

#include <cstdint>

namespace Horo::AI {
    /** @brief Runtime plan family expected by one decision asset or dependency. */
    enum class DecisionPlanKind : std::uint8_t {
        BehaviorTree,
        StateMachine,
        Utility,
        Count,
    };
}  // namespace Horo::AI
