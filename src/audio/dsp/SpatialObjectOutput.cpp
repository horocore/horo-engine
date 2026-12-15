#include "Horo/Audio/SpatialObjectOutput.h"

#include "Horo/Audio/HrtfVoice.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace Horo::Audio {
    namespace {
        /** @brief Validate the v1 envelope before preparing any layout or assigning slots. */
        bool ValidCapabilities(const SpatialObjectCapabilities &caps) {
            return caps.contractVersion == 1 && caps.provider.IsValid() && caps.provider != CoreStereoProviderId() &&
                   caps.provider != HrtfProviderId() && caps.epoch.device.IsValid() && caps.epoch.callbackEpoch &&
                   caps.epoch.formatRevision && caps.revision && caps.bed <= AudioSpeakerPreset::SevenPointOneFour &&
                   caps.sampleRate >= MinimumAudioSampleRate && caps.sampleRate <= MaximumAudioSampleRate && caps.maximumFrames &&
                   caps.maximumFrames <= MaximumAudioCallbackFrames && caps.dynamicCapacity <= MaximumSpatialObjectVoices;
        }

        /** @brief No conversion or implicit loss of a hard capability occurs at the endpoint. */
        bool ValidVoice(const SpatialObjectVoice &candidate, const SpatialObjectCapabilities &caps) noexcept {
            const auto &request = candidate.request;
            const auto &pcm = request.conversion;
            return candidate.voice.IsValid() && candidate.voice.slot <= MaximumAudioHandleSlots &&
                   candidate.voice.owner == caps.epoch.device.owner && candidate.priority <= MaximumAudioPriority &&
                   request.requested == caps.provider && request.policy <= SpatialVoicePolicy::AllowCoreStereoFallback &&
                   (request.required == SpatialVoiceCapability::ObjectOutput ||
                    (request.required == SpatialVoiceCapability::StereoPanning && request.output == AudioSpeakerPreset::Stereo)) &&
                   request.requiredObjects <= 1 && request.input == AudioSpeakerPreset::Mono && request.output == caps.bed &&
                   pcm.stage == AudioResamplerStage::ClipToMix && pcm.quality == AudioResamplerQuality::Linear &&
                   pcm.inputRate == caps.sampleRate && pcm.outputRate == caps.sampleRate && pcm.channels == 1 &&
                   pcm.maximumOutputFrames == caps.maximumFrames && pcm.pitch == 1.0 && pcm.playbackSpeed == 1.0;
        }

        /** @brief Exact provider selection and hard object requirements take precedence over preference. */
        bool Mandatory(const SpatialVoiceRequest &request) noexcept {
            return request.requiredObjects || request.required == SpatialVoiceCapability::ObjectOutput ||
                   request.policy == SpatialVoicePolicy::RequireExact;
        }

        /** @brief Caller order is never used to break a tie. */
        bool Earlier(const SpatialObjectVoice *left, const SpatialObjectVoice *right) noexcept {
            const bool mandatory = Mandatory(left->request);
            if (mandatory != Mandatory(right->request))
                return mandatory;
            if (left->priority != right->priority)
                return left->priority > right->priority;
            return left->voice.slot < right->voice.slot;
        }

        /** @brief Read-only shape check for host-prepared storage. No channel map discovery or pointer range construction. */
        bool ValidBed(const AudioPlanarBlockView &bed, const SpatialObjectCapabilities &caps, const AudioChannelLayout &layout) noexcept {
            return !layout.orderedChannels.empty() && bed.validFrames && bed.validFrames <= bed.capacityFrames &&
                   bed.capacityFrames <= MaximumAudioCallbackFrames && bed.validFrames <= caps.maximumFrames &&
                   bed.sampleRate == caps.sampleRate && bed.layout.kind == AudioLayoutKind::Speaker && !bed.layout.ambisonic &&
                   bed.planes.size() == layout.orderedChannels.size() &&
                   std::ranges::equal(bed.layout.orderedChannels, layout.orderedChannels);
        }

        /** @brief Preserve finite mix headroom. The private output adapter owns final sample coding and clipping. */
        bool Finite(const std::span<const AudioSample> samples) noexcept {
            return std::ranges::all_of(samples, [](const auto value) {
                return std::isfinite(value);
            });
        }
    }  // namespace

    /** @copydoc SpatialObjectPlan::Preflight */
    Result<SpatialObjectPlan> SpatialObjectPlan::Preflight(const SpatialObjectCapabilities &capabilities,
                                                           const std::span<const SpatialObjectVoice> voices) {
        using Output = Result<SpatialObjectPlan>;
        if (!ValidCapabilities(capabilities) || voices.size() > MaximumSpatialObjectVoices)
            return Output::Failure(MakeError(AudioErrors::CapabilityUnavailable));
        std::array<const SpatialObjectVoice *, MaximumSpatialObjectVoices> storage{};
        const auto order = std::span(storage).first(voices.size());
        for (std::size_t i = 0; i < voices.size(); ++i) {
            if (!ValidVoice(voices[i], capabilities))
                return Output::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
            for (const auto &prior : voices.first(i))
                if (prior.voice.slot == voices[i].voice.slot)
                    return Output::Failure(MakeError(AudioErrors::HandleStale));
            order[i] = &voices[i];
        }
        std::ranges::sort(order, Earlier);
        SpatialObjectPlan plan;
        plan.capabilities_ = capabilities;
        plan.objectCount_ = std::min<std::size_t>(voices.size(), capabilities.dynamicCapacity);
        if (plan.objectCount_ < order.size() && Mandatory(order[plan.objectCount_]->request))
            return Output::Failure(MakeError(AudioErrors::CapabilityUnavailable));
        plan.layout_ = MakeAudioSpeakerLayout(capabilities.bed);
        plan.routes_.reserve(order.size());
        for (const auto *voice : order) {
            SpatialObjectRoute route{voice->voice, {}};
            if (plan.routes_.size() >= plan.objectCount_) {
                auto core = SpatialVoicePlan::Preflight(voice->request);
                if (core.HasError())
                    return Output::Failure(core.ErrorValue());
                route.fallback.emplace(std::move(core).Value());
            }
            plan.routes_.push_back(std::move(route));
        }
        return Output::Success(std::move(plan));
    }

    /** @copydoc SpatialObjectPlan::Routes */
    std::span<const SpatialObjectRoute> SpatialObjectPlan::Routes() const noexcept {
        return routes_;
    }

    /** @copydoc SpatialObjectPlan::ObjectCount */
    std::size_t SpatialObjectPlan::ObjectCount() const noexcept {
        return objectCount_;
    }

    /** @copydoc SpatialObjectPlan::Project */
    SpatialObjectStatus SpatialObjectPlan::Project(const SpatialObjectCapabilities &current, const AudioPlanarBlockView &bed,
                                                   const std::span<const SpatialObjectBuffer> objects,
                                                   SpatialObjectPacket &packet) const noexcept {
        using enum SpatialObjectStatus;
        packet = {};
        if (current != capabilities_)
            return CapabilitiesChanged;
        if (!ValidBed(bed, current, layout_))
            return InvalidBed;
        if (objects.size() != objectCount_ || objectCount_ > routes_.size())
            return InvalidObject;
        for (std::size_t i = 0; i < objects.size(); ++i) {
            const auto &object = objects[i];
            if (object.voice != routes_[i].voice || object.mono.size() != bed.validFrames)
                return InvalidObject;
            if (!Math::IsFinite(object.listenerRelativeMetres) || !Finite(object.mono))
                return NonFinite;
        }
        for (const auto *plane : bed.planes) {
            if (!plane)
                return InvalidBed;
            if (!Finite({plane, bed.validFrames}))
                return NonFinite;
        }
        packet.capabilities = current;
        packet.objects = objects;
        for (const auto *plane : bed.planes)
            packet.bed[packet.bedChannels++] = {plane, bed.validFrames};
        return Ready;
    }
}  // namespace Horo::Audio
