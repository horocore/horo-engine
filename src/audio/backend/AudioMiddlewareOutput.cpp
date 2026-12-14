#include "Horo/Audio/Internal/AudioMiddlewareOutput.h"

namespace Horo::Audio::Backend {
    namespace {
        using Status = MiddlewareOutputStatus;
        using Phase = MiddlewareOutputPhase;
        constexpr auto Replacement = AudioMiddlewareModel::BackendReplacement;

        /** @brief Pin the non-reentrant control call until the adapter has returned. */
        struct AdapterCall final {
            bool &busy;

            explicit AdapterCall(bool &flag) noexcept : busy(flag) {
                busy = true;
            }

            ~AdapterCall() {
                busy = false;
            }
        };
    }  // namespace

    /** @copydoc AudioMiddlewareOutput::AudioMiddlewareOutput */
    AudioMiddlewareOutput::AudioMiddlewareOutput(const MiddlewareOutputConfig &config, IMiddlewareOutput &adapter) noexcept
        : config_(config), adapter_(adapter), stats_(config.scope) {}

    /** @copydoc AudioMiddlewareOutput::Access */
    MiddlewareOutputStatus AudioMiddlewareOutput::Access() const noexcept {
        if (std::this_thread::get_id() != owner_)
            return Status::WrongOwner;
        return calling_ ? Status::Busy : Status::Ok;
    }

    /** @copydoc AudioMiddlewareOutput::Fail */
    MiddlewareOutputStatus AudioMiddlewareOutput::Fail() noexcept {
        phase_ = Phase::Failed;
        return Status::HostPolicyRequired;
    }

    /** @copydoc AudioMiddlewareOutput::Open */
    MiddlewareOutputStatus AudioMiddlewareOutput::Open(const MiddlewareOutputCapabilities &caps) noexcept {
        if (const auto status = Access(); status != Status::Ok)
            return status;
        if (phase_ != Phase::Idle)
            return Status::Busy;
        const auto &scope = config_.scope;
        if (!scope.adapter.IsValid() || !scope.adapterGeneration || !scope.contentGeneration ||
            !MatchesAudioDeviceEpoch(scope.device, scope.device) || !config_.scene.IsValid() ||
            config_.scene.owner != scope.device.device.owner || !config_.limits.IsValid() || config_.limits.runtime != config_.scene.owner)
            return Status::Invalid;
        if (caps.adapter != scope.adapter || caps.generation != scope.adapterGeneration)
            return Status::Stale;
        if (!config_.exclusiveOutput || scope.model != Replacement || config_.limits.model != Replacement || !caps.normalizedEvents ||
            (config_.requiresNativeSubmix && !caps.nativeSubmix))
            return Status::Unsupported;
        const AdapterCall call(calling_);
        phase_ = Phase::Initializing;
        if (!adapter_.Initialize(config_, stats_))
            return Fail();
        phase_ = Phase::Active;
        return Status::Ok;
    }

    /** @copydoc AudioMiddlewareOutput::Submit */
    MiddlewareOutputStatus AudioMiddlewareOutput::Submit(const AudioFrontendFrame &frame) noexcept {
        if (const auto status = Access(); status != Status::Ok)
            return status;
        if (phase_ != Phase::Active)
            return Status::Busy;
        if (!ValidateAudioFrontendFrame(frame, Replacement) || frame.instance.slot > config_.limits.instances)
            return Status::Invalid;
        if (frame.epoch != config_.scope.device || frame.scene != config_.scene ||
            frame.contentGeneration != config_.scope.contentGeneration || frame.requestId <= lastRequest_)
            return Status::Stale;
        const AdapterCall call(calling_);
        lastRequest_ = frame.requestId;
        switch (adapter_.Submit(frame)) {
            case MiddlewareSubmission::Accepted:
                return Status::Ok;
            case MiddlewareSubmission::Rejected:
                return Status::Rejected;
            default:
                return Fail();
        }
    }

    /** @copydoc AudioMiddlewareOutput::Observe */
    MiddlewareOutputStatus AudioMiddlewareOutput::Observe(const DeviceLost &loss) noexcept {
        if (const auto status = Access(); status != Status::Ok)
            return status;
        if (loss.epoch != config_.scope.device)
            return Status::Stale;
        if (phase_ != Phase::Active && phase_ != Phase::Interrupted && phase_ != Phase::AwaitingResume)
            return Status::Busy;
        // An unknown cause is an adapter fault. Keep output fenced until the host confirms detachment.
        if (loss.cause > DeviceLossCause::BackendFailure)
            return Fail();
        phase_ = Phase::Lost;
        return Status::HostPolicyRequired;
    }

    /** @copydoc AudioMiddlewareOutput::Focus */
    MiddlewareOutputStatus AudioMiddlewareOutput::Focus(bool focused) noexcept {
        const AdapterCall call(calling_);
        if (!adapter_.SetFocus(focused))
            return Fail();
        phase_ = focused ? Phase::Active : Phase::Interrupted;
        return Status::Ok;
    }

    /** @copydoc AudioMiddlewareOutput::Observe */
    MiddlewareOutputStatus AudioMiddlewareOutput::Observe(const DeviceInterruption &edge) noexcept {
        if (const auto status = Access(); status != Status::Ok)
            return status;
        if (edge.epoch != config_.scope.device)
            return Status::Stale;
        if (edge.state == InterruptionState::Began) {
            if (phase_ == Phase::Active)
                return Focus(false);
            if (phase_ != Phase::AwaitingResume)
                return Status::Busy;
            phase_ = Phase::Interrupted;
            return Status::Ok;
        }
        if (edge.state != InterruptionState::Ended)
            return Status::Invalid;
        if (phase_ != Phase::Interrupted)
            return Status::Busy;
        phase_ = Phase::AwaitingResume;
        return Status::Ok;
    }

    /** @copydoc AudioMiddlewareOutput::Resume */
    MiddlewareOutputStatus AudioMiddlewareOutput::Resume() noexcept {
        if (const auto status = Access(); status != Status::Ok)
            return status;
        return phase_ == Phase::AwaitingResume ? Focus(true) : Status::Busy;
    }

    /** @copydoc AudioMiddlewareOutput::Close */
    MiddlewareOutputStatus AudioMiddlewareOutput::Close() noexcept {
        if (const auto status = Access(); status != Status::Ok)
            return status;
        if (phase_ != Phase::Closed && phase_ != Phase::Idle) {
            phase_ = Phase::Closing;
            const AdapterCall call(calling_);
            if (!adapter_.Shutdown())
                return Status::AwaitingDetach;
        }
        phase_ = Phase::Closed;
        return Status::Ok;
    }
}  // namespace Horo::Audio::Backend
