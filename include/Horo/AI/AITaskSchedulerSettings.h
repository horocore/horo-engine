#pragma once

/** @file AITaskSchedulerSettings.h @brief Scene-wide AI work limits and scheduling policy. */

#include <cstddef>
#include <cstdint>
#include <optional>

namespace Horo::AI {
    /** @brief Deterministic full-rate owner admission versus best-effort bounded time slicing. */
    enum class AiSchedulingMode : std::uint8_t {
        Deterministic,
        BestEffort,
        Count
    };

    /** @brief Host-authored best-effort distance bands and temporal hysteresis. */
    struct AiDecisionSimulationProfile final {
        std::uint64_t fullDistanceMillimeters{};       /**< Inclusive full cadence limit. */
        std::uint64_t reducedDistanceMillimeters{};    /**< Inclusive reduced cadence limit. */
        std::uint64_t suspensionDistanceMillimeters{}; /**< Beyond this band, unrelated agents may suspend. */
        std::uint64_t reducedIntervalTicks{};          /**< Minimum positive reduced cadence, greater than one. */
        std::uint64_t demotionDelayTicks{};            /**< Positive ticks for which the candidate tier must persist. */
    };

    /** @brief Finite scene-wide limits, independent of renderer, wall clock and worker count. */
    struct AiTaskSchedulerSettings final {
        static constexpr std::size_t HardAgents = 65'536;
        static constexpr std::size_t HardWorkUnits = 1'048'576;
        std::size_t maximumAgents{1'024};
        std::size_t evaluationsPerTick{128};
        std::size_t workUnitsPerTick{8'192};
        std::size_t commandsPerTick{2'048};
        std::size_t workerSubmissionsPerTick{128};
        std::size_t pendingWorkers{128};
        std::uint64_t starvationTicks{8};
        AiSchedulingMode mode{AiSchedulingMode::Deterministic};
        std::optional<AiDecisionSimulationProfile> simulationProfile; /**< Opt-in; accepted only in BestEffort mode. */
    };
}  // namespace Horo::AI
