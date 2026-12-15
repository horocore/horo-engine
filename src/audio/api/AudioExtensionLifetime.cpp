#include "Horo/Audio/AudioExtensionLifetime.h"

#include "Horo/Audio/AudioErrors.h"

#include <utility>

namespace Horo::Audio {
    AudioExtensionLifetime::AudioExtensionLifetime(const std::uint64_t activation, std::shared_ptr<const void> lease) noexcept
        : activation_(activation), admission_(std::move(lease)), retirement_(admission_) {}

    /** @copydoc AudioExtensionLifetime::AudioExtensionLifetime */
    AudioExtensionLifetime::AudioExtensionLifetime(AudioExtensionLifetime &&other) noexcept
        : activation_(std::exchange(other.activation_, 0)), admission_(std::move(other.admission_)),
          retirement_(std::move(other.retirement_)) {}

    /** @copydoc AudioExtensionLifetime::Create */
    Result<AudioExtensionLifetime> AudioExtensionLifetime::Create(const std::uint64_t activation, std::shared_ptr<const void> lease) {
        if (activation == 0 || !lease || lease.use_count() == 0)
            return Result<AudioExtensionLifetime>::Failure(MakeError(AudioErrors::ProviderUnavailable));
        return Result<AudioExtensionLifetime>::Success(AudioExtensionLifetime{activation, std::move(lease)});
    }

    /** @copydoc AudioExtensionLifetime::Pin */
    Result<std::shared_ptr<const void>> AudioExtensionLifetime::Pin(const std::uint64_t activation) const {
        if (activation == 0 || activation != activation_)
            return Result<std::shared_ptr<const void>>::Failure(MakeError(AudioErrors::HandleStale));
        if (!admission_)
            return Result<std::shared_ptr<const void>>::Failure(MakeError(AudioErrors::ProviderUnavailable));
        return Result<std::shared_ptr<const void>>::Success(admission_);
    }

    /** @copydoc AudioExtensionLifetime::TryUnload */
    AudioExtensionUnload AudioExtensionLifetime::TryUnload(const std::uint64_t activation) noexcept {
        if (activation == 0 || activation != activation_)
            return AudioExtensionUnload::Stale;
        // The last strong reference can expire before a synchronous host deleter returns.
        if (releasing_)
            return AudioExtensionUnload::InUse;
        releasing_ = true;
        admission_.reset();
        const bool retired = retirement_.expired();
        if (retired)
            retirement_.reset();
        releasing_ = false;
        return retired ? AudioExtensionUnload::Retired : AudioExtensionUnload::InUse;
    }
}  // namespace Horo::Audio
