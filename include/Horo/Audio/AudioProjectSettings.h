#pragma once

/** @file AudioProjectSettings.h
 * @brief Control-side project output policy and detached preflight for the first-party stereo composition.
 */

#include "Horo/Assets/AssetId.h"
#include "Horo/Audio/AudioBackendCapabilities.h"
#include "Horo/Audio/AudioDeviceNegotiation.h"
#include "Horo/Audio/AudioFocusPolicy.h"
#include "Horo/Audio/AudioSpatialProviderRegistry.h"
#include "Horo/Audio/MixerGraphCompiler.h"

namespace Horo::Audio {
    /** @brief Independent mixer ceilings. The compiled graph must fit every limit. */
    struct AudioProjectBudgets final {
        std::uint32_t voices{256};
        std::size_t storageBytes{MaximumAudioMemoryBytes};
        std::size_t scratchBytes{MaximumAudioDSPScratchBytes};
        std::uint64_t sampleOperations{64U * 1024U * 1024U};
    };

    /** @brief Requested render quality. These preferences never assert backend or provider support. */
    struct AudioProjectQuality final {
        std::uint32_t sampleRate{48'000};
        AudioDevicePeriodRequest period{64, 256, 512};
        AudioLatencyProfile latency{AudioLatencyProfile::Balanced};
        AudioProjectBudgets mixer;
        HrtfQuality hrtf{HrtfQuality::Compact32};
        std::uint64_t maximumHrtfProducts{1'000'000};
        std::uint64_t maximumCoefficientBytes{64U * 1024U};
    };

    /** @brief One host-selected override. Omitted entries inherit project defaults, including explicit zero budgets. */
    struct AudioProjectQualityOverride final {
        std::optional<std::uint32_t> sampleRate;
        std::optional<AudioDevicePeriodRequest> period;
        std::optional<AudioLatencyProfile> latency;
        std::optional<AudioProjectBudgets> mixer;
        std::optional<HrtfQuality> hrtf;
        std::optional<std::uint64_t> maximumHrtfProducts;
        std::optional<std::uint64_t> maximumCoefficientBytes;
    };

    /** @brief Persistent policy. Store a device role and stable identities, never a runtime device handle. */
    struct AudioProjectSettings final {
        AudioBackendKind backend{AudioBackendKind::NullAudio};
        AudioDefaultDeviceRole device{AudioDefaultDeviceRole::Multimedia};
        AudioDeviceRatePolicy nativeRate{AudioDeviceRatePolicy::Exact};
        bool requireExclusiveMode{};
        Assets::AssetId defaultMixer;
        AudioFocusProfile focus;
        SpatialProviderId spatializer;
        SpatialVoiceCapability required{SpatialVoiceCapability::StereoPanning};
        SpatialVoicePolicy providerPolicy{SpatialVoicePolicy::RequireExact};
        std::uint64_t bankProfile{};
        std::uint64_t bankRevision{};
        AudioProjectQuality quality;
    };

    /** @brief Borrowed control facts for a single candidate. A local endpoint override is session-only. */
    struct AudioProjectCandidate final {
        const AudioBackendProbe &probe;
        const AudioDeviceSnapshot &discovery;
        const AudioNegotiatedDeviceFormat &format;
        AudioDeviceEpoch epoch;
        AudioFocusHostMode mode;
        std::uint64_t clockDiscontinuityRevision{};
        const AudioSpatialRegistration &spatial;
        Assets::AssetId mixer;
        const MixerAssetSchema &schema;
        MixerPlanIdentity identity;
        std::optional<AudioDeviceId> localDevice;
        AudioCapabilitySupport endpointExclusive{AudioCapabilitySupport::Unknown}; /**< Exact candidate mode evidence. */
    };

    /** @brief Identify the first selection requiring correction, preserving nested device and preparation evidence. */
    enum class AudioProjectStatus : std::uint8_t {
        InvalidSampleRate,
        InvalidPeriod,
        InvalidLatency,
        InvalidHrtfQuality,
        InvalidRatePolicy,
        InvalidDeviceRole,
        InvalidProbe,
        BackendMismatch,
        BackendUnavailable,
        ExclusiveModeUnavailable,
        DeviceRejected,
        EndpointExclusiveUnavailable,
        StaleEpoch,
        InvalidFocus,
        MixerMismatch,
        InvalidBudgets,
        SpatializerRejected,
        MixerRejected,
        Accepted
    };

    /** @brief Control-only evidence and detached plan. Only Accepted returns a graph. */
    struct AudioProjectAdmission final {
        AudioProjectStatus status{AudioProjectStatus::InvalidSampleRate};
        AudioProjectQuality quality;
        AudioDeviceNegotiationResult negotiation;
        AudioCapabilitySupport exclusiveMode{AudioCapabilitySupport::Unknown};
        AudioSpatialProfile spatial;
        SpatialProviderId selected;
        SpatialFallbackReason fallback{SpatialFallbackReason::None};
        MixerCompileProfile mixer;
        std::optional<Error> failure;
        std::unique_ptr<MixerRenderPlan> plan;
    };

    /** @brief Overlay quality choices before probing. No backend, focus or provider requirement can change.
     * @param base Project defaults. @param overrides One explicit host-selected profile.
     * @return Effective policy, still subject to preflight.
     */
    [[nodiscard]] AudioProjectQuality ResolveAudioProjectQuality(const AudioProjectQuality &base,
                                                                const AudioProjectQualityOverride &overrides) noexcept;

    /** @brief Build the same stereo request used for preflight, before opening an endpoint.
     * @param settings Project requirements. @param quality Resolved quality.
     * @param localDevice Optional runtime preference, resolved against live discovery.
     * @return Owned request. @throws std::bad_alloc On layout allocation failure.
     */
    [[nodiscard]] AudioDeviceFormatRequest MakeAudioProjectRequest(const AudioProjectSettings &settings,
                                                                  const AudioProjectQuality &quality,
                                                                  std::optional<AudioDeviceId> localDevice = {});

    /** @brief Check one host-supplied composition on control without opening a device or publishing callback state.
     * @param settings Project policy. @param overrides Host-selected quality overrides.
     * @param candidate Immutable backend, format, clock, spatial registration and mixer evidence.
     * @param factory Optional control-side factory for the default mixer's inserts.
     * @return Stage-specific rejection or a detached plan with the effective mixer and mono spatial voice profiles.
     * @pre The host maintains matching catalog revisions and owner leases throughout this call.
     * @post Revalidate epochs, register the spatial profile and complete adapter admission before activation.
     * @throws std::bad_alloc On control storage allocation failure.
     */
    [[nodiscard]] AudioProjectAdmission PreflightAudioProject(const AudioProjectSettings &settings,
                                                              const AudioProjectQualityOverride &overrides,
                                                              const AudioProjectCandidate &candidate, IMixerDSPFactory *factory = nullptr);
}  // namespace Horo::Audio
