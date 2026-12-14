#pragma once

/** @file SpatialVoiceProvider.h
 * @brief Control-thread admission of one fixed-memory spatial processor per voice and listener.
 */

#include "Horo/Audio/AudioFormat.h"
#include "Horo/Audio/AudioIdentity.h"
#include "Horo/Audio/CoreStereoSpatialRenderer.h"

#include <limits>

namespace Horo::Audio {
    struct SpatialProviderIdentityTag;
    using SpatialProviderId = AudioStableIdentity<SpatialProviderIdentityTag>;

    /** @brief Identity of the built-in stereo implementation. @return Stable provider ID on control. */
    [[nodiscard]] SpatialProviderId CoreStereoProviderId();

    /** @brief Hard operation required by this voice, including when a preferred provider is unavailable. */
    enum class SpatialVoiceCapability : std::uint8_t {
        StereoPanning,
        BinauralHrtf,
        AmbisonicDecode,
        ObjectOutput
    };

    /** @brief The host selects core directly or explicitly requests fallback after a missing optional provider. */
    enum class SpatialVoicePolicy : std::uint8_t {
        RequireExact,
        AllowCoreStereoFallback
    };

    /** @brief Per-voice constraints supplied by the resolved output profile on control. */
    struct SpatialVoiceRequest final {
        SpatialProviderId requested;
        SpatialVoicePolicy policy{SpatialVoicePolicy::RequireExact};
        SpatialVoiceCapability required{SpatialVoiceCapability::StereoPanning};
        AudioSpeakerPreset input{AudioSpeakerPreset::Mono};
        AudioSpeakerPreset output{AudioSpeakerPreset::Stereo};
        AudioResamplerDescriptor conversion;     /**< ClipToMix, Linear, unity initial pitch and speed. */
        std::uint32_t requiredObjects{};         /**< Required native metadata slots. Core accepts zero. */
        std::uint32_t maximumLookAheadFrames{1}; /**< Latency limit in input frames. */
        std::uint64_t maximumStateBytes{std::numeric_limits<std::uint64_t>::max()};
    };

    /** @brief Immutable facts for one admitted in-engine implementation before allocation or publication. */
    struct SpatialVoiceDescriptor final {
        SpatialProviderId requested;
        SpatialProviderId selected;
        bool fallback{}; /**< The requested optional provider was unavailable. Keep this evidence with the output generation. */
        AudioSpeakerPreset input{};
        AudioResamplerDescriptor conversion; /**< Admitted rates, channel count, quality and output frame limit. */
        std::uint64_t stateBytes{};          /**< Processor and prepared payload, excluding allocator bookkeeping. */
        std::uint32_t lookAheadFrames{};     /**< Input frames of latency. */
        std::uint32_t tailPaddingFrames{};   /**< Upper bound on silent input frames during drain. */
        static constexpr std::uint32_t Version = 1;
        static constexpr auto Capability = SpatialVoiceCapability::StereoPanning;
        static constexpr auto Output = AudioSpeakerPreset::Stereo;
        static constexpr std::uint32_t ObjectCapacity = 0;
        static constexpr std::uint32_t ScratchBytes = 0; /**< Staging cells are charged to state. */
        static constexpr bool SupportsReset = true;
        static constexpr bool AllocationFreeProcessing = true;
        static constexpr bool RequiresHostQueries = false;
    };

    /**
     * @brief Preflight for the built-in provider only. External catalogs and publication belong to control.
     * Each prepared owner handles one voice and listener. The host validates generations and supplies
     * only a copied AudioStereoSpatialTarget, smoothing policy and borrowed PCM to the render lane.
     */
    class SpatialVoicePlan final {
    public:
        /** @brief Resolve a core candidate without allocating render state.
         * @param request Hard constraints plus the exact provider or explicitly allowed fallback.
         * @return Complete core plan or typed rejection. No hard requirement is weakened for fallback.
         */
        [[nodiscard]] static Result<SpatialVoicePlan> Preflight(const SpatialVoiceRequest &request);

        /** @brief Inspect admitted capabilities and resource charges. @return Stable facts owned by this plan. */
        [[nodiscard]] const SpatialVoiceDescriptor &Descriptor() const noexcept;

        /** @brief Allocate one independent voice on control. The caller retains the generation's admission evidence.
         * @param maximumCoefficientBytes Separate limit on coefficient bytes already included in stateBytes.
         * @return Prepared owner, or a typed preparation error.
         * @throws std::bad_alloc On allocation failure.
         */
        [[nodiscard]] Result<CoreStereoSpatialRenderer> Prepare(std::uint64_t maximumCoefficientBytes) const;

    private:
        SpatialVoicePlan(const SpatialVoiceDescriptor &descriptor, const AudioResamplerPlan &conversion);
        SpatialVoiceDescriptor descriptor_;
        AudioResamplerPlan conversion_;
    };
}  // namespace Horo::Audio
