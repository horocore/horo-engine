#pragma once

/** @file SpatialEnvironmentDebug.h
 * @brief Bounded off-callback capture of already extracted spatial and environmental observations.
 */

#include "Horo/Audio/AudioRaycastOcclusion.h"
#include "Horo/Audio/AudioZones.h"
#include "Horo/Audio/SpatialVoiceDebug.h"

namespace Horo::Audio {
    /** @brief Host-selected source/listener pairs per publication. No implicit truncation. */
    inline constexpr std::size_t MaximumSpatialEnvironmentPairs = 4;

    /** @brief One admitted spatial snapshot and optional matching environment sources.
     * @details A supplied occlusion owner must belong to this scene, use the spatial slots and
     * generations, and have a settled value for the selected pair. Supply both identities to
     * zone preparation even for a single-subject region. Omit unavailable overlays explicitly.
     */
    struct SpatialEnvironmentDebugPair final {
        const SpatialVoiceDebugSnapshot &spatial;
        const AudioRaycastOcclusion *occlusion{};
        const AudioZoneReport *zones{};
    };

    /** @brief Independent spatial and control clocks sampled together by the host. */
    struct SpatialEnvironmentDebugUpdate final {
        AudioSceneContextHandle scene;
        std::uint64_t graphGeneration{};
        std::uint64_t controlUpdate{};
        std::uint64_t spatialSequence{};
        std::span<const SpatialEnvironmentDebugPair> pairs;
    };

    /** @brief Owned pair. Zone targets precede smoothing, occlusion includes the current control ramp. */
    struct SpatialEnvironmentObservation final {
        SpatialVoiceDebugSnapshot spatial;
        std::optional<AudioOcclusionValue> occlusion;
        std::optional<AudioZoneReport> zones;
    };

    /** @brief Owned page. Consume the populated prefix only, after host-managed handoff. */
    struct SpatialEnvironmentDebugSnapshot final {
        AudioSceneContextHandle scene;
        std::uint64_t graphGeneration{};
        std::uint64_t controlUpdate{};
        std::uint64_t spatialSequence{};
        std::array<SpatialEnvironmentObservation, MaximumSpatialEnvironmentPairs> pairs{};
        std::size_t count{};
    };

    /** @brief Transactional capture result. Every rejection preserves the preceding output. */
    enum class SpatialEnvironmentDebugStatus : std::uint8_t {
        Ok,
        InvalidScope,
        Stale,
        Throttled,
        Capacity,
        InvalidPair,
        InvalidOcclusion,
        InvalidZones
    };

    /** @brief Single control owner for one scene and mixer generation. Never called by the audio callback. */
    class SpatialEnvironmentDebug final {
    public:
        /** @brief Bind a page publisher to a fixed scope.
         * @param scene Exact scene context. @param graphGeneration Nonzero live mixer generation.
         * @param minimumInterval Positive number of control ticks between inspection attempts.
         */
        SpatialEnvironmentDebug(AudioSceneContextHandle scene, std::uint64_t graphGeneration,
                                std::uint64_t minimumInterval) noexcept;
        /** @brief Copy a bounded page without re-evaluating spatial processing or querying the world.
         * @param update Immutable control evidence for the current host update. Empty pages clear the view.
         * @param output Replaced only on success. No borrowed views or live processor state are retained.
         * @return Rejection reason or Ok. Inspecting even one malformed page consumes its interval.
         * @pre Call from the occlusion owner thread, using successful spatial and zone extractions.
         */
        [[nodiscard]] SpatialEnvironmentDebugStatus Capture(const SpatialEnvironmentDebugUpdate &update,
                                                            SpatialEnvironmentDebugSnapshot &output) noexcept;

    private:
        AudioSceneContextHandle scene_;
        std::uint64_t graphGeneration_{};
        std::uint64_t interval_{};
        std::uint64_t lastAttempt_{};
        std::uint64_t lastSequence_{};
    };
}  // namespace Horo::Audio
