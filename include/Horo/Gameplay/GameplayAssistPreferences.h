#pragma once

/** @file GameplayAssistPreferences.h @brief Desired player preferences offered to fixed-step gameplay callbacks. */

namespace Horo::Gameplay {
    /** @brief Tick-stable desired settings. Each game still authorizes and implements the assists it supports. */
    struct GameplayAssistPreferences final {
        float aimAssist{};
        bool autoAimSnap{};
        float aggressionReduction{};
        float reactionTimeMultiplier{1};
        bool skipQuickTimeEvents{};
        float postHitInvulnerabilitySeconds{};
        float damageMultiplier{1};

        /** @brief Inclusive multiplier ceiling shared with the configuration schema. */
        static constexpr int MaximumMultiplier = 10;
        /** @brief Longest configurable post-hit window in seconds. */
        static constexpr int MaximumInvulnerabilitySeconds = 60;

        /** @brief Checks a direct host publication using the same inclusive limits as tick capture.
         * @return True only when every preference is finite and in range.
         */
        [[nodiscard]] constexpr bool IsValid() const noexcept {
            return aimAssist >= 0 && aimAssist <= 1 && aggressionReduction >= 0 && aggressionReduction <= 1 &&
                   reactionTimeMultiplier >= 1 && reactionTimeMultiplier <= MaximumMultiplier && postHitInvulnerabilitySeconds >= 0 &&
                   postHitInvulnerabilitySeconds <= MaximumInvulnerabilitySeconds && damageMultiplier >= 0 &&
                   damageMultiplier <= MaximumMultiplier;
        }
    };
}  // namespace Horo::Gameplay
