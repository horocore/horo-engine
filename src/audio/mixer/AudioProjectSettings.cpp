#include "Horo/Audio/AudioProjectSettings.h"

#include "MixerPlanState.h"

#include <utility>

namespace Horo::Audio {
    namespace {
        /** @brief Retain the original error from a failed control admission stage. */
        AudioProjectAdmission Reject(AudioProjectAdmission &report, const AudioProjectStatus status, std::optional<Error> failure = {}) {
            report.status = status;
            report.failure = std::move(failure);
            return std::move(report);
        }

        /** @brief Size one mono voice at the negotiated mix rate for the complete admitted callback range. */
        AudioSpatialProfile Spatial(const AudioProjectSettings &settings, const AudioProjectQuality &quality) {
            AudioSpatialProfile profile;
            profile.voice.requested = settings.spatializer;
            profile.voice.policy = settings.providerPolicy;
            profile.voice.required = settings.required;
            profile.voice.conversion = {AudioResamplerStage::ClipToMix,
                                        AudioResamplerQuality::Linear,
                                        quality.sampleRate,
                                        quality.sampleRate,
                                        1,
                                        quality.period.maximumFrames};
            profile.bankProfile = settings.bankProfile;
            profile.bankRevision = settings.bankRevision;
            profile.quality = quality.hrtf;
            profile.productLimit = quality.maximumHrtfProducts;
            profile.maximumCoefficientBytes = quality.maximumCoefficientBytes;
            return profile;
        }

        /** @brief Derive one graph profile from the same output request used for device negotiation. */
        MixerCompileProfile Mixer(const AudioDeviceFormatRequest &request, const AudioProjectBudgets &limits) {
            MixerCompileProfile profile;
            profile.sampleRate = request.preferred.sampleRate;
            profile.outputLayout = request.preferred.layout;
            profile.maximumFrames = request.period.maximumFrames;
            profile.maximumVoices = limits.voices;
            profile.maximumStorageBytes = limits.storageBytes;
            profile.maximumScratchBytes = limits.scratchBytes;
            profile.maximumSampleOperations = limits.sampleOperations;
            return profile;
        }

        /** @brief Resolve policy errors before querying any backend or local endpoint. */
        AudioProjectStatus CheckPolicy(const AudioProjectSettings &settings, const AudioProjectQuality &quality,
                                       const AudioDeviceFormatRequest &request) {
            using enum AudioProjectStatus;
            if (!IsAudioLatencyProfile(quality.latency))
                return InvalidLatency;
            if (quality.hrtf > HrtfQuality::Full128)
                return InvalidHrtfQuality;
            if (settings.device > AudioDefaultDeviceRole::Communications)
                return InvalidDeviceRole;
            if (!ValidateAudioDeviceFormatRequest(request)) {
                if (!ValidateAudioProcessingFormat(request.preferred))
                    return InvalidSampleRate;
                return settings.nativeRate > AudioDeviceRatePolicy::AllowPreparedResampler ? InvalidRatePolicy : InvalidPeriod;
            }
            return Accepted;
        }

        /** @brief Preserve the negotiated evidence even if the selected endpoint or its epoch is rejected. */
        AudioProjectStatus CheckDevice(const AudioProjectSettings &settings, const AudioProjectCandidate &candidate,
                                       const AudioDeviceFormatRequest &request, AudioProjectAdmission &report) {
            using enum AudioProjectStatus;
            if (!ValidateAudioBackendProbe(candidate.probe))
                return InvalidProbe;
            if (settings.backend != candidate.probe.backend || settings.backend != candidate.discovery.backend)
                return BackendMismatch;
            if (candidate.probe.availability != AudioBackendAvailability::Available)
                return BackendUnavailable;
            report.exclusiveMode = QueryAudioBackendCapability(candidate.probe, AudioBackendCapability::ExclusiveMode);
            if (settings.requireExclusiveMode && report.exclusiveMode != AudioCapabilitySupport::Available)
                return ExclusiveModeUnavailable;

            report.negotiation = ValidateAudioDeviceNegotiation(request, candidate.discovery, candidate.format);
            if (report.negotiation.status != AudioDeviceNegotiationStatus::Accepted)
                return DeviceRejected;
            if (settings.requireExclusiveMode && candidate.endpointExclusive != AudioCapabilitySupport::Available)
                return EndpointExclusiveUnavailable;
            const auto &epoch = candidate.epoch;
            if (epoch.device != candidate.format.device || epoch.formatRevision != candidate.format.formatRevision ||
                !MatchesAudioDeviceEpoch(epoch, candidate.spatial.epoch) || !candidate.clockDiscontinuityRevision)
                return StaleEpoch;
            return Accepted;
        }
    }  // namespace

    /** @copydoc ResolveAudioProjectQuality */
    AudioProjectQuality ResolveAudioProjectQuality(const AudioProjectQuality &base, const AudioProjectQualityOverride &overrides) noexcept {
        return {overrides.sampleRate.value_or(base.sampleRate),
                overrides.period.value_or(base.period),
                overrides.latency.value_or(base.latency),
                overrides.mixer.value_or(base.mixer),
                overrides.hrtf.value_or(base.hrtf),
                overrides.maximumHrtfProducts.value_or(base.maximumHrtfProducts),
                overrides.maximumCoefficientBytes.value_or(base.maximumCoefficientBytes)};
    }

    /** @copydoc MakeAudioProjectRequest */
    AudioDeviceFormatRequest MakeAudioProjectRequest(const AudioProjectSettings &settings, const AudioProjectQuality &quality,
                                                     const std::optional<AudioDeviceId> localDevice) {
        const AudioDeviceSelection selection = localDevice ? AudioDeviceSelection{*localDevice} : AudioDeviceSelection{settings.device};
        return {selection,
                {quality.sampleRate, MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo)},
                {},
                quality.period,
                settings.nativeRate};
    }

    /** @copydoc PreflightAudioProject */
    AudioProjectAdmission PreflightAudioProject(const AudioProjectSettings &settings, const AudioProjectQualityOverride &overrides,
                                                const AudioProjectCandidate &candidate, IMixerDSPFactory *factory) {
        using enum AudioProjectStatus;
        AudioProjectAdmission report;
        report.quality = ResolveAudioProjectQuality(settings.quality, overrides);
        const auto request = MakeAudioProjectRequest(settings, report.quality, candidate.localDevice);
        if (const auto status = CheckPolicy(settings, report.quality, request); status != Accepted)
            return Reject(report, status);
        if (const auto status = CheckDevice(settings, candidate, request, report); status != Accepted)
            return Reject(report, status);
        const auto &epoch = candidate.epoch;
        const auto focus = AudioFocusController::Create(candidate.mode, settings.focus, epoch, candidate.clockDiscontinuityRevision);
        if (focus.HasError())
            return Reject(report, InvalidFocus, focus.ErrorValue());
        if (!settings.defaultMixer.IsValid() || settings.defaultMixer != candidate.mixer ||
            candidate.identity.owner != candidate.discovery.owner)
            return Reject(report, MixerMismatch);

        report.mixer = Mixer(request, report.quality.mixer);
        if (const auto limits = MixerDetail::ValidateProfile(report.mixer); limits.HasError())
            return Reject(report, InvalidBudgets, limits.ErrorValue());
        report.spatial = Spatial(settings, report.quality);
        AudioSpatialProviderRegistry registry(epoch);
        const auto voice = registry.Register(candidate.spatial, report.spatial);
        if (voice.HasError())
            return Reject(report, SpatializerRejected, voice.ErrorValue());
        report.selected = voice.Value().Selected();
        report.fallback = voice.Value().Fallback();

        auto plan = CompileMixerGraph(candidate.schema, candidate.identity, report.mixer, factory);
        if (plan.HasError())
            return Reject(report, MixerRejected, plan.ErrorValue());
        report.plan = std::move(plan).Value();
        report.status = Accepted;
        return report;
    }
}  // namespace Horo::Audio
