#pragma once

/** @file ViewportSceneReviewDecision.h @brief Detached local response to an exact scene review. */

#include <cstdint>

namespace Horo::Editor {
    /** @brief Explicit local decision for the exact currently displayed review. */
    struct AgentSceneReviewDecision final {
        enum class Action : std::uint8_t {
            Discard,
            ConfirmImpact,
            Apply
        };
        std::uint64_t id{};
        Action action{Action::Discard};
    };
}  // namespace Horo::Editor
