#pragma once

/** @file AdaptiveMusicSequence.h
 * @brief Deterministic horizontal section choice for a game or package orchestrator.
 */

#include "Horo/Audio/AdaptiveMusicDefinition.h"

#include <array>
#include <random>

namespace Horo::Audio {
    /** @brief Only Selected advances state. Blocked may be retried after inputs, time or compatible targets change. */
    enum class AdaptiveMusicSequenceStatus : std::uint8_t {
        InvalidGraph,
        Unreachable,
        Stale,
        InvalidInput,
        Blocked,
        Terminal,
        Selected
    };

    /** @brief One detached suggestion. Only Selected names a destination or carries a transport policy. */
    struct AdaptiveMusicStep final {
        AdaptiveMusicSequenceStatus status{};
        AdaptiveMusicStateId destination;
        AdaptiveMusicSelection policy;
        bool operator==(const AdaptiveMusicStep &) const = default;
    };

    /** @brief Copyable orchestrator cursor. A linear path is a playlist, branches are weighted, and sinks terminate.
     * @details Start at the authored entry. Keep the definition immutable per revision. For speculative scheduling
     * advance a copy and retain that copy only after successful transport admission. No Audio renderer owns this
     * cursor. Evaluation runs off the callback and never resolves media or schedules commands.
     */
    class AdaptiveMusicSequence final {
    public:
        /** @brief Start one deterministic variation stream.
         * @param definition Authored graph, checked before each choice. No reference survives construction.
         * @param seed Standard 32-bit Mersenne Twister seed. Identical admitted inputs reproduce across platforms.
         */
        AdaptiveMusicSequence(const AdaptiveMusicDefinition &definition, std::uint32_t seed) noexcept;

        /** @brief Return the current authored state. @return Entry until the first successful selection. */
        [[nodiscard]] AdaptiveMusicStateId Current() const noexcept {
            return current_;
        }

        /** @brief Evaluate reachable destinations using the highest-priority matching rule for each pair.
         * @param definition Original immutable definition and revision. All states must be reachable from entry.
         * @param tick Nondecreasing orchestrator tick. Cooldowns use elapsed ticks since the last accepted choice.
         * @param compatible Eligible transport targets supplied by the host. A missing target never falls back implicitly.
         * @param values Committed parameter overrides. Missing values use definition defaults.
         * @return Selected policy or typed rejection. Rejections preserve the cursor, cooldowns and random stream.
         */
        [[nodiscard]] AdaptiveMusicStep Advance(const AdaptiveMusicDefinition &definition, std::uint64_t tick,
                                                std::span<const AudioMusicTarget> compatible,
                                                std::span<const AdaptiveMusicValue> values = {}) noexcept;

    private:
        struct Usage final {
            AdaptiveMusicRuleId rule;
            std::uint64_t tick{};
        };

        AdaptiveMusicDefinitionId definition_;
        std::uint64_t revision_{};
        AdaptiveMusicStateId current_;
        std::uint64_t lastTick_{};
        std::mt19937 random_;
        std::array<Usage, MaximumAdaptiveMusicRules> history_{};
    };
}  // namespace Horo::Audio
