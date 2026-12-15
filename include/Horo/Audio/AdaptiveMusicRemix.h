#pragma once

/** @file AdaptiveMusicRemix.h
 * @brief Translate an orchestrator's stem intensity snapshot into one atomic gain automation batch.
 */

#include "Horo/Audio/AdaptiveMusicDefinition.h"

#include <optional>

namespace Horo::Audio {
    /** @brief One independently routed layer in an admitted musical segment. */
    struct AdaptiveMusicLayer final {
        AdaptiveMusicStemId id;
        AudioParameterAddress gain;                     /**< One dedicated voice or bus gain binding retained by the host. */
        std::optional<AudioParameterId> intensity;      /**< Normalize this axis over its entire nonconstant domain and scale stem gain. */
        std::vector<AdaptiveMusicCondition> conditions; /**< All must match. A failed condition ramps the layer to silence. */
        std::uint32_t rampFrames{};                     /**< Positive duration for both entry and exit. */
        AudioAutomationCurve curve{AudioAutomationCurve::Linear}; /**< Linear or Smoothstep. */
    };

    /**
     * @brief Control-owned binding for one orchestrator-selected state and transport generation.
     *
     * Each stem has its own gain lane before summation. A summed AudioMusicStemGroup cannot
     * expose individual layers. The host retains all physical lanes through mute and release.
     * An accepted transition limits the outgoing window. Rebuild the window on cancellation,
     * rescheduling or replacement and reconcile pending batches through normal command ownership.
     */
    struct AdaptiveMusicRemix final {
        AdaptiveMusicDefinitionId definition;
        AudioMusicTimeline timeline;
        AdaptiveMusicStateId state;
        std::uint64_t beginFrame{};                                       /**< First admitted frame for this state. */
        std::optional<std::uint64_t> transitionFrame;                     /**< Exclusive end. Ramps must settle by this boundary. */
        std::uint32_t maximumActiveLayers{MaximumScheduledAudioCommands}; /**< Positive target gains, separate from physical lane cost. */
        std::vector<AdaptiveMusicLayer> layers; /**< Exactly one lane per stem, up to MaximumScheduledAudioCommands. */
    };

    /** @brief One complete intensity update for a selected state and exact sample epoch. */
    struct AdaptiveMusicRemixRequest final {
        AudioMusicTimeline timeline;
        AdaptiveMusicStateId state;
        std::uint64_t sampleFrame{};
        std::uint64_t firstRequestId{}; /**< First of layers.size() globally increasing automation IDs reserved by the host. */
    };

    /** @brief Only Ready produces a batch. All failures leave the destination unchanged. */
    enum class AdaptiveMusicRemixStatus : std::uint8_t {
        InvalidDefinition,
        Stale,
        InvalidValues,
        InvalidLayer,
        InvalidBinding,
        InvalidRamp,
        InvalidRequest,
        TransitionConflict,
        BudgetExceeded,
        Ready
    };

    /** @brief Build an automation-only gain snapshot on the orchestrator or control owner.
     * @param definition Authored states, aligned stem groups and finite parameter domains.
     * @param remix Bound state window. Each physical target is exclusive to one layer.
     * @param request Exact timeline, selected state, sample frame and reserved request IDs.
     * @param values Unique overrides. Absent axes use their authored defaults.
     * @param batch Receives one normalized gain ramp per stem, including silent targets, in stable stem ID order.
     * @return Ready or a typed rejection. Publication uses ordinary retained scheduled commands.
     * The owner dispatches AudioParameterAutomation::ApplyBatch at the exact sample and checks admission.
     * Liveness, smoothing, capacity and physical gain projection remain the existing engine and host contracts.
     */
    [[nodiscard]] AdaptiveMusicRemixStatus BuildAdaptiveMusicRemix(const AdaptiveMusicDefinition &definition,
                                                                   const AdaptiveMusicRemix &remix,
                                                                   const AdaptiveMusicRemixRequest &request,
                                                                   std::span<const AdaptiveMusicValue> values,
                                                                   ScheduledAudioCommandBatch &batch) noexcept;
}  // namespace Horo::Audio
