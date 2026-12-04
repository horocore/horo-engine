#pragma once

/** @file DecisionNodeRole.h @brief Decision contribution metadata shared by registration and presentation. */

#include <cstdint>

namespace Horo::AI {
    /** @brief Authored role of a registered decision node descriptor. */
    enum class DecisionNodeRole : std::uint8_t {
        Task,
        Condition,
        Service,
        Count
    };
}  // namespace Horo::AI
