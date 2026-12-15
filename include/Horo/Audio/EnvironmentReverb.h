#pragma once

/** @file EnvironmentReverb.h
 * @brief Control-side environment presets for an authored mixer send and algorithmic reverb return.
 */

#include "Horo/Audio/AudioAcousticQuery.h"
#include "Horo/Audio/AudioZones.h"
#include "Horo/Audio/MixerGraphCompiler.h"

namespace Horo::Audio {
    /** @brief Source regions drive the send. Listener regions also set the source bus filter. */
    enum class EnvironmentPreset : std::uint8_t {
        Outdoor,
        Indoor,
        Underwater
    };

    /** @brief A preset supplies all targets. The borrowed sample must have an empty region.targets span. */
    struct EnvironmentRegion final {
        AudioZoneSample sample;
        EnvironmentPreset preset{EnvironmentPreset::Outdoor};
    };

    /** @brief One control update for the source mix and selected listener, with sample-clock smoothing. */
    struct EnvironmentTransition final {
        AudioSampleClock clock;
        AudioSceneContextHandle scene;
        AudioSpatialIdentity source;
        AudioSpatialIdentity listener;
        std::uint64_t controlUpdate{};
        std::span<const EnvironmentRegion> regions;
        std::optional<AudioAcousticAppliedValue> acoustic; /**< Ledger-approved EnvironmentSend for matching spatial slots. */
        std::uint64_t firstRequestId{};
        std::uint32_t durationFrames{};
        AudioAutomationCurve curve{AudioAutomationCurve::Immediate};
    };

    /** @brief Bind both lanes to the automation engine and graph before publishing. Retain the controls after moving the plan. */
    struct EnvironmentReverb final {
        std::unique_ptr<MixerRenderPlan> plan;
        std::array<AudioAutomationParameter, 2> bindings;
        MixerPlanIdentity identity;
        std::uint32_t sampleRate{};

        /** @brief Resolve a preset transition through the normal zone and automation validators on control.
         * @param transition Observations and exact frame. The host checks live identities and maps acoustic to spatial slots.
         * @param batch Receives both commands only on success. Use ApplyBatch at the selected boundary.
         * @param report Optional overlay published with the admitted batch.
         * @return Typed zone admission status.
         */
        [[nodiscard]] AudioZoneStatus Prepare(const EnvironmentTransition &transition, ScheduledAudioCommandBatch &batch,
                                              AudioZoneReport *report = nullptr) const noexcept;
    };

    /** @brief Compile one ordinary mixer plan with a dedicated environment path.
     * @param asset The source bus ends in a unity-Q low pass. The return contains only a wet-only reverb.
     * @param identity Exact pinned mixer generation.
     * @param profile Normal callback and resource bounds.
     * @param send Post-fader send with unity or lower outside gain. It must be the only enabled send from this source to this return.
     * @param otherEffects Optional factory for unrelated inserts, borrowed during compilation only.
     * @return Detached plan plus two automation bindings, or a typed rejection.
     */
    [[nodiscard]] Result<EnvironmentReverb> CompileEnvironmentReverb(const MixerAssetSchema &asset, const MixerPlanIdentity &identity,
                                                                     const MixerCompileProfile &profile, AudioRouteId send,
                                                                     IMixerDSPFactory *otherEffects = nullptr);
}  // namespace Horo::Audio
