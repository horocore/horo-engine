#include "Horo/Audio/AudioSpatialProviderRegistry.h"

#include "Horo/Audio/AudioDeviceTiming.h"
#include "Horo/Audio/AudioErrors.h"

#include <atomic>
#include <utility>

namespace Horo::Audio {
    /** @brief Immutable after publication except the one-way revocation gate. */
    struct SpatialProviderSnapshot final {
        AudioSpatialRegistration registration;
        AudioSpatialProfile profile;
        SpatialProviderId selected;
        SpatialFallbackReason fallback{SpatialFallbackReason::None};
        // Control closes admission. An already entered block retains all storage until control detaches its voice.
        static_assert(std::atomic<bool>::is_always_lock_free);
        std::atomic<bool> available{true};

        SpatialProviderSnapshot(const AudioSpatialRegistration &offered, const AudioSpatialProfile &requested)
            : registration(offered), profile(requested), selected() {}
    };

    namespace {
        /** @brief Check every offered contribution, even when the profile has no hard acoustic requirement. */
        bool Compatible(const AudioSpatialRegistration &registration, const AudioSpatialProfile &profile) noexcept {
            if (registration.bank && registration.bank.use_count() == 0)
                return false;
            const auto &actual = registration.acoustics;
            const auto &required = profile.requiredAcoustics;
            // A null alias can still keep an unrelated activation alive.
            if (!actual)
                return !required && !registration.acousticOwner && registration.acousticOwner.use_count() == 0;
            if (!registration.acousticOwner || registration.acousticOwner.use_count() == 0 ||
                !ValidateAudioAcousticProviderCapabilities(*actual) || actual->generation != registration.generation)
                return false;
            if (!required)
                return true;
            if (!ValidateAudioAcousticProviderCapabilities(*required) || actual->provider != required->provider ||
                actual->generation != required->generation || actual->maximumOutstandingQueries < required->maximumOutstandingQueries ||
                actual->minimumUpdateInterval > required->minimumUpdateInterval ||
                actual->maximumSmoothingUpdates < required->maximumSmoothingUpdates)
                return false;
            for (std::size_t i = 0; i < required->features.size(); ++i)
                if (required->features[i] && !actual->features[i])
                    return false;
            return true;
        }

        /** @brief Callback and job readers only inspect the gate. They never copy ownership. */
        bool Active(const std::shared_ptr<const SpatialProviderSnapshot> &snapshot) noexcept {
            return snapshot && snapshot->available.load(std::memory_order_acquire);
        }
    }  // namespace

    AcousticProviderLease::AcousticProviderLease(std::shared_ptr<const SpatialProviderSnapshot> snapshot)
        : snapshot_(std::move(snapshot)) {}

    /** @copydoc AcousticProviderLease::Capabilities */
    const AudioAcousticProviderCapabilities *AcousticProviderLease::Capabilities() const noexcept {
        return Active(snapshot_) ? &*snapshot_->registration.acoustics : nullptr;
    }

    PreparedSpatialVoice::PreparedSpatialVoice(std::shared_ptr<const SpatialProviderSnapshot> snapshot, Processor processor)
        : snapshot_(std::move(snapshot)), processor_(std::move(processor)) {}

    /** @copydoc PreparedSpatialVoice::Selected */
    SpatialProviderId PreparedSpatialVoice::Selected() const noexcept {
        return snapshot_ ? snapshot_->selected : SpatialProviderId{};
    }

    /** @copydoc PreparedSpatialVoice::Fallback */
    SpatialFallbackReason PreparedSpatialVoice::Fallback() const noexcept {
        return snapshot_ ? snapshot_->fallback : SpatialFallbackReason::Unavailable;
    }

    /** @copydoc PreparedSpatialVoice::ApplyPreparedTarget */
    bool PreparedSpatialVoice::ApplyPreparedTarget(const AudioStereoSpatialTarget &target, const std::uint32_t smoothingFrames,
                                                   const bool resetHistory) noexcept {
        auto *core = std::get_if<CoreStereoSpatialRenderer>(&processor_);
        return core && Active(snapshot_) && core->ApplyPreparedTarget(target, smoothingFrames, resetHistory);
    }

    /** @copydoc PreparedSpatialVoice::ProcessStereo */
    SpatialVoiceResult PreparedSpatialVoice::ProcessStereo(const AudioResamplerInput input, const AudioResamplerOutput output) noexcept {
        auto *core = std::get_if<CoreStereoSpatialRenderer>(&processor_);
        if (!core || !Active(snapshot_))
            return {SpatialVoiceFault::InvalidState, {}};
        return core->ProcessSpatial(input, output);
    }

    /** @copydoc PreparedSpatialVoice::ProcessHrtf */
    HrtfResult PreparedSpatialVoice::ProcessHrtf(const AudioPlanarBlockView &input, AudioPlanarBlockView &output,
                                                 const HrtfDirection direction) noexcept {
        auto *hrtf = std::get_if<HrtfVoice>(&processor_);
        if (!hrtf || !Active(snapshot_))
            return {};
        return hrtf->Process(input, output, direction);
    }

    /** @copydoc AudioSpatialProviderRegistry::AudioSpatialProviderRegistry */
    AudioSpatialProviderRegistry::AudioSpatialProviderRegistry(const AudioDeviceEpoch epoch) noexcept : epoch_(epoch) {}

    /** @brief Invalidate detached registrations even if the host destroys the registry before the last pin. */
    AudioSpatialProviderRegistry::~AudioSpatialProviderRegistry() {
        if (current_)
            current_->available.store(false, std::memory_order_release);
    }

    /** @brief Prepare actual processing state. Only the unpublished candidate may negotiate a different provider. */
    Result<PreparedSpatialVoice> AudioSpatialProviderRegistry::Build(const std::shared_ptr<SpatialProviderSnapshot> &snapshot) {
        const auto &profile = snapshot->profile;
        const auto &bank = snapshot->registration.bank;
        const bool unpublished = !snapshot->selected.IsValid();
        const auto provider = unpublished ? profile.voice.requested : snapshot->selected;
        auto reason = SpatialFallbackReason::Unavailable;
        if (provider == HrtfProviderId() && bank) {
            reason = SpatialFallbackReason::BankMismatch;
            if (bank->Grid().profile == profile.bankProfile && bank->Grid().revision == profile.bankRevision) {
                auto voice = HrtfVoice::Prepare(profile.voice, bank, profile.quality, profile.smoothingFrames, profile.productLimit);
                if (voice.HasValue()) {
                    if (unpublished)
                        snapshot->selected = provider;
                    return Result<PreparedSpatialVoice>::Success(PreparedSpatialVoice{snapshot, std::move(voice).Value()});
                }
                if (!unpublished || profile.voice.policy != SpatialVoicePolicy::AllowCoreStereoFallback ||
                    profile.voice.required != SpatialVoiceCapability::StereoPanning)
                    return Result<PreparedSpatialVoice>::Failure(voice.ErrorValue());
                reason = SpatialFallbackReason::PreparationFailed;
            }
        }
        auto plan = SpatialVoicePlan::Preflight(profile.voice);
        if (plan.HasError())
            return Result<PreparedSpatialVoice>::Failure(plan.ErrorValue());
        auto renderer = plan.Value().Prepare(profile.maximumCoefficientBytes);
        if (renderer.HasError())
            return Result<PreparedSpatialVoice>::Failure(renderer.ErrorValue());
        if (unpublished) {
            const auto &descriptor = plan.Value().Descriptor();
            snapshot->selected = descriptor.selected;
            snapshot->fallback = descriptor.fallback ? reason : SpatialFallbackReason::None;
            // Stereo selection is final for this generation. Its voices and acoustic jobs never need the offered HRTF bank.
            snapshot->registration.bank.reset();
        }
        return Result<PreparedSpatialVoice>::Success(PreparedSpatialVoice{snapshot, std::move(renderer).Value()});
    }

    /** @copydoc AudioSpatialProviderRegistry::Register */
    Result<PreparedSpatialVoice> AudioSpatialProviderRegistry::Register(const AudioSpatialRegistration &registration,
                                                                        const AudioSpatialProfile &profile) {
        if (registration.generation <= lastGeneration_ || !MatchesAudioDeviceEpoch(epoch_, registration.epoch))
            return Result<PreparedSpatialVoice>::Failure(MakeError(AudioErrors::HandleStale));
        if (current_ && (!current_->available.load(std::memory_order_acquire) || current_.use_count() != 1))
            return Result<PreparedSpatialVoice>::Failure(MakeError(AudioErrors::VoiceAdmissionClosed));
        if (!Compatible(registration, profile))
            return Result<PreparedSpatialVoice>::Failure(MakeError(AudioErrors::CapabilityUnavailable));
        try {
            auto candidate = std::make_shared<SpatialProviderSnapshot>(registration, profile);
            auto first = Build(candidate);
            if (first.HasValue()) {
                lastGeneration_ = registration.generation;
                current_ = std::move(candidate);
            }
            return first;
        } catch (const std::bad_alloc &) {
            return Result<PreparedSpatialVoice>::Failure(MakeError(AudioErrors::MemoryAllocationFailed));
        }
    }

    /** @copydoc AudioSpatialProviderRegistry::Prepare */
    Result<PreparedSpatialVoice> AudioSpatialProviderRegistry::Prepare(const std::uint64_t generation) const {
        if (!current_ || generation != lastGeneration_ || !current_->available.load(std::memory_order_acquire))
            return Result<PreparedSpatialVoice>::Failure(MakeError(AudioErrors::HandleStale));
        return Build(current_);
    }

    /** @copydoc AudioSpatialProviderRegistry::PinAcoustics */
    Result<AcousticProviderLease> AudioSpatialProviderRegistry::PinAcoustics(const std::uint64_t generation) const {
        if (!current_ || generation != lastGeneration_ || !current_->available.load(std::memory_order_acquire))
            return Result<AcousticProviderLease>::Failure(MakeError(AudioErrors::HandleStale));
        if (!current_->registration.acoustics)
            return Result<AcousticProviderLease>::Failure(MakeError(AudioErrors::ProviderUnavailable));
        return Result<AcousticProviderLease>::Success(AcousticProviderLease{current_});
    }

    /** @copydoc AudioSpatialProviderRegistry::Remove */
    SpatialRemoval AudioSpatialProviderRegistry::Remove(const std::uint64_t generation) noexcept {
        if (!current_ || generation != lastGeneration_)
            return SpatialRemoval::Stale;
        current_->available.store(false, std::memory_order_release);
        // Only serialized control can create or release pins, and the snapshot never exposes weak references.
        if (current_.use_count() != 1)
            return SpatialRemoval::Pending;
        current_.reset();
        return SpatialRemoval::Removed;
    }
}  // namespace Horo::Audio
