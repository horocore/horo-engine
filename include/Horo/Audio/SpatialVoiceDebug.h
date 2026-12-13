#pragma once

/** @file SpatialVoiceDebug.h
 * @brief Control-only numeric overlays for one prepared spatial voice and selected listener.
 */

#include "Horo/Audio/SpatialVoiceProvider.h"

namespace Horo::Audio {
    /** @brief History boundary observed between two extracted updates for one processing owner. */
    enum class SpatialVoiceContinuity : std::uint8_t {
        First,
        Rebound,
        Teleport,
        Continuous
    };

    /** @brief Explicit 3D pair and intended canonical speaker output after the stereo provider. */
    struct SpatialVoiceDebugRequest final {
        AudioSpatialIdentity source;
        AudioSpatialIdentity listener;
        AudioStereoSpatialSettings settings;
        AudioSpeakerPreset output{AudioSpeakerPreset::Stereo};
    };

    /**
     * @brief Owned control-side evidence. Pose, cone and distance settings can be drawn without scene access.
     * The target describes the admitted destination of any smoothing ramp, before listener weighting.
     * Provider facts describe preflight, without asserting that a native device is running.
     */
    struct SpatialVoiceDebugSnapshot final {
        std::uint64_t sequence{};
        SpatialVoiceDebugRequest request;
        SpatialVoiceDescriptor provider;
        AudioSpatialPose sourcePose;
        AudioSpatialPose listenerPose;
        std::uint64_t sourceRevision{};
        std::uint64_t listenerRevision{};
        SpatialVoiceContinuity continuity{};
        double distanceMetres{};
        float distanceGain{};
        float directivityGain{};
        AudioStereoSpatialTarget target{};
    };

    /**
     * @brief Evaluate an immutable spatial frame on control without inspecting live processor state.
     * @param frame Complete bounded frame from the scene extraction owner.
     * @param request Exact generation-qualified 3D pair, spatial policy and intended speaker output.
     * @param plan Admitted provider for this voice, before explicit output conversion.
     * @param previous Prior snapshot for this processor in the same scene context, or null on first use.
     * @return Owned evidence or a typed rejection for stale, ambiguous, malformed or unsupported data.
     * @throws std::bad_alloc On control-side layout preparation.
     * @pre Call outside the audio callback. Pass consecutive admitted updates to diagnose continuity.
     */
    [[nodiscard]] Result<SpatialVoiceDebugSnapshot> ExtractSpatialVoiceDebug(const AudioSpatialFrame &frame,
                                                                             const SpatialVoiceDebugRequest &request,
                                                                             const SpatialVoicePlan &plan,
                                                                             const SpatialVoiceDebugSnapshot *previous = nullptr);
}  // namespace Horo::Audio
