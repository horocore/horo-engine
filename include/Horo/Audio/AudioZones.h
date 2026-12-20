#pragma once

/** @file AudioZones.h
 * @brief Control-only environment volume blending into bounded mixer automation.
 */

#include "Horo/Audio/AudioSpatialModel.h"
#include "Horo/Audio/ScheduledAudioCommandBatch.h"

#include <array>
#include <span>

namespace Horo::Audio {
    inline constexpr std::size_t MaximumAudioZones = 64;
    struct AudioZoneIdentityTag;
    struct AudioZoneShapeTag;
    using AudioZoneId = AudioStableIdentity<AudioZoneIdentityTag>;
    using AudioZoneShapeHandle = AudioHandle<AudioZoneShapeTag>;

    /** @brief The selected source and listener are distinct even when their slot numbers coincide. */
    enum class AudioZoneSubject : std::uint8_t {
        Source,
        Listener
    };

    /** @brief One resolved send gain or filter parameter in its binding's model units. */
    struct AudioZoneTarget final {
        AudioParameterAddress address;
        float value{};

        /** @brief Check address shape and zone units. @return True for a bounded send gain or a finite DSP value.
         * The prepared graph binding supplies any narrower parameter range.
         */
        [[nodiscard]] bool IsValid() const noexcept;
    };

    /** @brief Per-generation region. Geometry and intersections remain with the extraction owner. */
    struct AudioZoneRegion final {
        AudioZoneId id;
        AudioZoneId parent; /**< Empty for a root. Parents must cover the same subject. */
        AudioZoneShapeHandle shape;
        AudioZoneSubject subject{AudioZoneSubject::Listener};
        std::int32_t priority{};                  /**< Higher priority layers are applied later. */
        float blendMetres{};                      /**< Finite nonnegative exterior blend width. Zero means a hard edge. */
        std::span<const AudioZoneTarget> targets; /**< Unique subset of the transition's bindings. */
    };

    /** @brief One borrowed region paired with independently copied off-thread intersection evidence. */
    struct AudioZoneSample final {
        AudioZoneRegion region;
        AudioZoneShapeHandle shape;
        AudioZoneSubject subject{AudioZoneSubject::Listener};
        AudioSpatialIdentity identity;
        std::uint64_t controlUpdate{};
        float signedDistanceMetres{}; /**< Nonpositive inside, positive outside. */
    };

    /** @brief One consistent control update for one source/listener mix and exact mixer generation.
     * @details Each supplied identity must belong to this exact scene even on exit.
     * A subject without regions may be omitted with an empty identity.
     */
    struct AudioZoneTransition final {
        AudioSampleClock clock; /**< Running clock at the intended sample boundary. */
        AudioSceneContextHandle scene;
        AudioSpatialIdentity source;   /**< Required for source regions. */
        AudioSpatialIdentity listener; /**< Required for listener regions. */
        std::uint64_t graphGeneration{};
        std::uint64_t controlUpdate{};
        std::span<const AudioZoneSample> zones;
        std::span<const AudioAutomationParameter> bindings; /**< Dedicated zone lanes. Initial values are the outside mix. */
        std::uint64_t firstRequestId{};
        std::uint32_t durationFrames{}; /**< Zero only for Immediate, which applies mandatory binding smoothing. */
        AudioAutomationCurve curve{AudioAutomationCurve::Immediate};
    };

    /** @brief Scalar evidence copied in the exact compositing order used by control. */
    struct AudioZoneLayer final {
        AudioZoneId zone;
        AudioZoneShapeHandle shape;
        AudioZoneSubject subject{};
        std::size_t depth{};
        double coverage{};
    };

    /** @brief Control-only overlay. Prefixes contain effective layers and resolved targets before smoothing. */
    struct AudioZoneReport final {
        AudioSceneContextHandle scene;
        std::uint64_t controlUpdate{}, graphGeneration{};
        std::array<AudioZoneLayer, MaximumAudioZones> layers{};
        std::array<AudioZoneTarget, MaximumScheduledAudioCommands> targets{};
        std::size_t layerCount{}, targetCount{};
        AudioSpatialIdentity source{};   /**< Exact transition subject when supplied. */
        AudioSpatialIdentity listener{}; /**< Exact transition subject when supplied. */
    };

    /** @brief Rejections leave caller storage and live automation untouched. */
    enum class AudioZoneStatus : std::uint8_t {
        Ok,
        Capacity,
        InvalidRegion,
        InvalidHierarchy,
        StaleObservation,
        InvalidBinding,
        InvalidTransition
    };

    /**
     * @brief Resolve one complete set of zone samples outside the audio callback.
     * @param transition Borrowed observations, admitted bindings and sample-clock authority.
     * @param batch Owned exact-frame automation commands, assigned only on success.
     * @param report Optional copied overlay, replaced only on successful preparation.
     * @return Typed preparation status. The host validates live handles and applies the retained batch
     * through AudioParameterAutomation::ApplyBatch at dispatch. Queue and runtime admission remain separate.
     * @details Samples must share the current or immediately preceding update. Coverage falls linearly
     * outside the region and is capped by every ancestor. Blend from the outside mix in increasing priority,
     * then increasing depth, then decreasing stable zone ID. Smaller IDs win otherwise equal full overlaps.
     * Every binding receives one command in canonical address order, restoring the outside mix on exit.
     */
    [[nodiscard]] AudioZoneStatus PrepareAudioZoneTransition(const AudioZoneTransition &transition, ScheduledAudioCommandBatch &batch,
                                                             AudioZoneReport *report = nullptr) noexcept;
}  // namespace Horo::Audio
