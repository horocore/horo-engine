#include "Horo/Audio/SpatialVoiceProvider.h"

#include "Horo/Audio/AudioErrors.h"

#include <utility>

namespace Horo::Audio {
    namespace {
        /** @brief Require an explicit compatible provider choice and every hard rendering feature. */
        bool Compatible(const SpatialVoiceRequest &request, const SpatialProviderId core) noexcept {
            const bool exact = request.requested == core && request.policy == SpatialVoicePolicy::RequireExact;
            const bool fallback = request.policy == SpatialVoicePolicy::AllowCoreStereoFallback;
            return request.requested.IsValid() && (exact || fallback) && request.required == SpatialVoiceDescriptor::Capability &&
                   request.output == SpatialVoiceDescriptor::Output && request.requiredObjects <= SpatialVoiceDescriptor::ObjectCapacity;
        }

        /** @brief Bind canonical source layout and reject unsupported conversion stages or qualities. */
        bool ValidConversion(const AudioSpeakerPreset input, const AudioResamplerDescriptor &conversion) noexcept {
            const bool mono = input == AudioSpeakerPreset::Mono && conversion.channels == 1;
            const bool stereo = input == AudioSpeakerPreset::Stereo && conversion.channels == 2;
            return (mono || stereo) && conversion.stage == AudioResamplerStage::ClipToMix &&
                   conversion.quality == AudioResamplerQuality::Linear && conversion.pitch == 1.0 && conversion.playbackSpeed == 1.0;
        }
    }  // namespace

    /** @copydoc CoreStereoProviderId */
    SpatialProviderId CoreStereoProviderId() {
        return SpatialProviderId::Create(1).Value();
    }

    /** @copydoc SpatialVoicePlan::SpatialVoicePlan */
    SpatialVoicePlan::SpatialVoicePlan(const SpatialVoiceDescriptor &descriptor, const AudioResamplerPlan &conversion)
        : descriptor_(descriptor), conversion_(conversion) {}

    /** @copydoc SpatialVoicePlan::Preflight */
    Result<SpatialVoicePlan> SpatialVoicePlan::Preflight(const SpatialVoiceRequest &request) {
        const auto core = CoreStereoProviderId();
        if (!Compatible(request, core))
            return Result<SpatialVoicePlan>::Failure(MakeError(AudioErrors::CapabilityUnavailable));
        const auto &conversion = request.conversion;
        if (!ValidConversion(request.input, conversion))
            return Result<SpatialVoicePlan>::Failure(MakeError(AudioErrors::ResamplerInvalid));
        const AudioResamplerBudget budget{2ULL * conversion.channels * conversion.maximumOutputFrames,
                                          2ULL * conversion.channels * sizeof(float), request.maximumLookAheadFrames};
        auto plan = AudioResamplerPlan::Prepare(conversion, budget);
        if (plan.HasError())
            return Result<SpatialVoicePlan>::Failure(plan.ErrorValue());
        const auto stateBytes = sizeof(CoreStereoSpatialRenderer) + AudioResampler::PreparedStorageBytes(plan.Value());
        if (stateBytes > request.maximumStateBytes)
            return Result<SpatialVoicePlan>::Failure(MakeError(AudioErrors::MemoryBudgetExceeded));

        const SpatialVoiceDescriptor descriptor{.requested = request.requested,
                                                .selected = core,
                                                .fallback = request.requested != core,
                                                .input = request.input,
                                                .conversion = conversion,
                                                .stateBytes = stateBytes,
                                                .lookAheadFrames = plan.Value().Requirements().maximumLookAheadFrames,
                                                .tailPaddingFrames = plan.Value().Taps()};
        return Result<SpatialVoicePlan>::Success(SpatialVoicePlan{descriptor, plan.Value()});
    }

    /** @copydoc SpatialVoicePlan::Descriptor */
    const SpatialVoiceDescriptor &SpatialVoicePlan::Descriptor() const noexcept {
        return descriptor_;
    }

    /** @copydoc SpatialVoicePlan::Prepare */
    Result<CoreStereoSpatialRenderer> SpatialVoicePlan::Prepare(const std::uint64_t maximumCoefficientBytes) const {
        auto converter = AudioResampler::Create(conversion_, maximumCoefficientBytes);
        if (converter.HasError())
            return Result<CoreStereoSpatialRenderer>::Failure(converter.ErrorValue());
        return Result<CoreStereoSpatialRenderer>::Success(CoreStereoSpatialRenderer{std::move(converter).Value(), descriptor_.conversion});
    }
}  // namespace Horo::Audio
