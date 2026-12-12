#pragma once

/** @file UtilityConsideration.h @brief Authored scalar scoring policy for one Utility option. */

#include "Horo/AI/AIIdentity.h"

#include <cmath>
#include <cstdint>

namespace Horo::AI {
    /** @brief Response applied to a normalized scalar. */
    enum class UtilityResponseCurve : std::uint8_t {
        Linear,
        Power,
        Logistic,
        Step,
        Count,
    };

    /** @brief Accepts ordered finite endpoints even when their difference exceeds double precision's range. */
    [[nodiscard]] inline bool IsValidUtilityRange(const double minimum, const double maximum) noexcept {
        return std::isfinite(minimum) && std::isfinite(maximum) && minimum < maximum;
    }

    /** @brief One typed scalar key and its fixed-range utility policy. */
    struct UtilityConsideration final {
        BlackboardKeyId key;
        double minimum{};
        double maximum{1};
        double weight{1};
        UtilityResponseCurve curve{UtilityResponseCurve::Linear};
        double parameter{1}; /**< Exponent, logistic slope, or normalized step threshold. */
        bool invert{};
    };
}  // namespace Horo::AI
