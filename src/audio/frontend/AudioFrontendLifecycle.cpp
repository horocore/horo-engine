#include "AudioFrontendState.h"

namespace Horo::Audio {
    namespace {
        /** @brief Preserves stable Audio failure identity at the lifecycle boundary. */
        Result<void> Failure(const ErrorCodeDescriptor &code) {
            return Result<void>::Failure(MakeError(code));
        }

        /** @brief Poll only missing evidence or a previous estimate from this backend. */
        bool CanRefreshLatency(const AudioDurationObservation &current) noexcept {
            using enum AudioObservationQuality;
            return current.quality == Unknown || current.quality == Unavailable ||
                   (current.quality == Estimated && current.source == AudioObservationSource::BackendApi);
        }

        /** @brief A replacement must belong to this timing snapshot and advance the last observation. */
        bool FreshLatency(const Backend::PlaybackLatencyEstimate &estimate, const AudioDeviceTimingReport &report) noexcept {
            const auto &latency = estimate.latency;
            if (!MatchesAudioDeviceEpoch(report.epoch, estimate.epoch) || latency.quality != AudioObservationQuality::Estimated ||
                latency.source != AudioObservationSource::BackendApi || !ValidateAudioDurationObservation(latency))
                return false;
            const auto observed = *latency.observedAt;
            const auto &previous = report.endToEndLatency.observedAt;
            return observed.clockDomain == report.capturedAt.clockDomain && observed.nanoseconds >= report.capturedAt.nanoseconds &&
                   (!previous || observed.nanoseconds > previous->nanoseconds);
        }
    }  // namespace

    /** @copydoc AudioFrontend::State::Begin */
    Result<void> AudioFrontend::State::Begin(const Operation next, const Backend::Request &request,
                                             const AudioMonotonicTimestamp deadline) {
        if (deadline.clockDomain != output->clockDomain)
            return Failure(AudioErrors::IdentityInvalid);
        auto admitted = output->backend->Begin(request, deadline);
        if (admitted.HasError())
            return Result<void>::Failure(admitted.ErrorValue());
        pending = admitted.Value();
        operation = next;
        return Result<void>::Success();
    }

    /** @copydoc AudioFrontend::State::AdmitOpened */
    Result<void> AudioFrontend::State::AdmitOpened(const Backend::Opened &value) {
        opened = true;
        if (const auto &request = output->open;
            ValidateAudioDeviceNegotiation(request.format, output->devices, value.format).status !=
                AudioDeviceNegotiationStatus::Accepted ||
            value.access != request.access || value.timing.capturedAt.clockDomain != output->clockDomain ||
            !ValidateAudioDeviceTimingReport(value.timing, request.plannedEpoch, output->backend->Kind()) ||
            value.format.formatRevision != request.plannedEpoch.formatRevision ||
            value.format.effective.sampleRate != request.format.preferred.sampleRate ||
            value.format.effective.layout != request.format.preferred.layout || value.format.callbackFrames > maximumFrames)
            return Failure(AudioErrors::DeviceFormatUnsupported);
        outputTiming.emplace(value.timing, value.format.effective.sampleRate, value.format.callbackFrames,
                             value.format.nativeSignal.sampleRate, value.format.nativePeriodFrames, value.format.deviations.callbackPeriod);
        return Result<void>::Success();
    }

    /** @copydoc AudioFrontend::State::Poll */
    Result<void> AudioFrontend::State::Poll() {
        if (!pending.has_value())
            return Result<void>::Success();
        auto result = output->backend->Poll(*pending);
        if (result.HasError())
            return Result<void>::Failure(result.ErrorValue());
        if (!result.Value().has_value())
            return Result<void>::Success();
        const auto &completion = *result.Value();
        if (completion.operation != *pending)
            return Failure(AudioErrors::EventQueueInvalid);
        const auto outcome = ApplyCompletion(completion);
        if (const auto acknowledged = output->backend->AcknowledgeCompletion(*pending); acknowledged.HasError()) {
            phase = AudioFrontendPhase::Retained;
            return acknowledged;
        }
        pending.reset();
        return outcome;
    }

    /** @copydoc AudioFrontend::State::InvalidCompletion */
    Result<void> AudioFrontend::State::InvalidCompletion() {
        phase = AudioFrontendPhase::Retained;
        return Failure(AudioErrors::EventQueueInvalid);
    }

    /** @copydoc AudioFrontend::State::ApplyFailure */
    Result<void> AudioFrontend::State::ApplyFailure(const Backend::Failed &failed) {
        if (!failure.has_value())
            failure = failed.error;
        closing = true;
        switch (failed.resources) {
            case Backend::ResourceDisposition::Retained:
                phase = AudioFrontendPhase::Retained;
                break;
            case Backend::ResourceDisposition::Closed:
                opened = false;
                started = false;
                detached = true;
                break;
            case Backend::ResourceDisposition::CallbackDetached:
                started = false;
                detached = true;
                break;
            case Backend::ResourceDisposition::Unchanged:
                break;
            default:
                return InvalidCompletion();
        }
        return Result<void>::Failure(failed.error);
    }

    /** @copydoc AudioFrontend::State::ApplyCompletion */
    Result<void> AudioFrontend::State::ApplyCompletion(const Backend::Completion &completion) {
        if (const auto *failed = std::get_if<Backend::Failed>(&completion.outcome))
            return ApplyFailure(*failed);
        switch (operation) {
            case Operation::Open:
                if (const auto *value = std::get_if<Backend::Opened>(&completion.outcome))
                    return AdmitOpened(*value);
                return InvalidCompletion();
            case Operation::Start:
            case Operation::Quiesce:
            case Operation::Stop:
                return ApplyPlaybackCompletion(completion);
            case Operation::Close:
                if (std::holds_alternative<Backend::Closed>(completion.outcome)) {
                    opened = false;
                    return Result<void>::Success();
                }
                return InvalidCompletion();
        }
        return InvalidCompletion();
    }

    /** @copydoc AudioFrontend::State::ApplyPlaybackCompletion */
    Result<void> AudioFrontend::State::ApplyPlaybackCompletion(const Backend::Completion &completion) {
        switch (operation) {
            case Operation::Start:
                if (const auto *value = std::get_if<Backend::Started>(&completion.outcome);
                    value != nullptr && value->epoch == output->open.plannedEpoch) {
                    started = true;
                    detached = false;
                    return Result<void>::Success();
                }
                return InvalidCompletion();
            case Operation::Quiesce:
                if (const auto *value = std::get_if<Backend::Quiesced>(&completion.outcome);
                    value != nullptr && value->epoch == output->open.plannedEpoch) {
                    quiesced = true;
                    return Result<void>::Success();
                }
                return InvalidCompletion();
            case Operation::Stop:
                if (const auto *value = std::get_if<Backend::Stopped>(&completion.outcome);
                    value != nullptr && value->epoch == output->open.plannedEpoch) {
                    detached = true;
                    started = false;
                    return Result<void>::Success();
                }
                return InvalidCompletion();
            default:
                return InvalidCompletion();
        }
    }

    /** @copydoc AudioFrontend::State::Observe */
    Result<void> AudioFrontend::State::Observe(const Backend::Event &event) {
        if (event.owner != resources->scope.owner)
            return Failure(AudioErrors::HandleOwnerMismatch);
        if (const auto *callback = std::get_if<AudioCallbackEvent>(&event.fact)) {
            if (!ValidateAudioCallbackEvent(*callback, output->open.plannedEpoch, output->clockDomain))
                return Failure(AudioErrors::EventQueueInvalid);
            if (std::holds_alternative<AudioCallbackReady>(callback->fact))
                ready = true;  // Ready may arrive before Start's retained terminal is polled.
            else if (std::holds_alternative<AudioCallbackFault>(callback->fact))
                return Failure(AudioErrors::CallbackFault);
        } else if (const auto *lost = std::get_if<Backend::DeviceLost>(&event.fact);
                   lost != nullptr && MatchesAudioDeviceEpoch(output->open.plannedEpoch, lost->epoch)) {
            return Failure(AudioErrors::DeviceLost);
        } else if (const auto *interruption = std::get_if<Backend::DeviceInterruption>(&event.fact);
                   interruption != nullptr && MatchesAudioDeviceEpoch(output->open.plannedEpoch, interruption->epoch) &&
                   interruption->state == Backend::InterruptionState::Began) {
            return Failure(AudioErrors::DeviceUnavailable);
        }
        return Result<void>::Success();
    }

    /** @copydoc AudioFrontend::State::Drain */
    Result<void> AudioFrontend::State::Drain() {
        std::array<Backend::Event, 64> events;
        const auto count = output->backend->DrainEvents(events);
        if (count > events.size())
            return Failure(AudioErrors::EventQueueInvalid);
        for (std::size_t index = 0; index < count; ++index)
            if (const auto observed = Observe(events[index]); observed.HasError())
                return observed;
        if (ready && started && !rendering && !closing) {
            if (const auto committed = output->backend->CommitRendering(output->open.plannedEpoch); committed.HasError())
                return committed;
            rendering = true;
            phase = AudioFrontendPhase::Active;
        }
        ObservePlaybackLatency();
        return Result<void>::Success();
    }

    /** @copydoc AudioFrontend::State::ObservePlaybackLatency */
    void AudioFrontend::State::ObservePlaybackLatency() noexcept {
        if (!rendering || closing || !outputTiming || output->backend->Kind() == AudioBackendKind::NullAudio)
            return;
        auto &report = outputTiming->observations;
        if (!CanRefreshLatency(report.endToEndLatency))
            return;
        const auto estimate = output->backend->ReadPlaybackLatency(report.epoch);
        if (!estimate || !FreshLatency(*estimate, report))
            return;
        report.capturedAt = *estimate->latency.observedAt;
        report.endToEndLatency = estimate->latency;
    }

    /** @copydoc AudioFrontend::State::Release */
    Result<void> AudioFrontend::State::Release() {
        auto &owned = *resources;
        owned.voice->Close();
        owned.mixer->Close();
        if (!detached || !owned.voice->CompleteShutdown(true) ||
            owned.mixer->CompleteShutdown(owned.scope, true) != MixerRenderStatus::Quiesced)
            return Failure(AudioErrors::RuntimeInactive);
        if (const auto drained = DrainCancelled(); drained.HasError())
            return drained;
        if (owned.streams) {
            if (const auto stopped = owned.streams->Stop(owned.stream); stopped.HasError())
                return stopped;
            if (const auto retired = owned.streams->Retire(owned.stream); retired.HasError())
                return retired;
            owned.streams.reset();
        }
        terminalVoice = owned.voice->TerminalSnapshot();
        owned.voice.reset();
        owned.mixer.reset();
        owned.hostLease.reset();
        phase = AudioFrontendPhase::Closed;
        return Result<void>::Success();
    }

    /** @copydoc AudioFrontend::State::DrainCancelled */
    Result<void> AudioFrontend::State::DrainCancelled() {
        auto &owned = *resources;
        // Stop proved that this lane is the sole consumer. Cancelled FIFO records no longer borrow owners.
        (void)owned.staging.Close();
        AudioCommandRecord cancelled;
        for (std::size_t count = 0; count <= MaximumAudioCommandSlots; ++count) {
            (void)owned.staging.Pump(64);
            while (owned.staging.TryConsume(cancelled)) {
                // Native detachment permits dropping cancelled records without dispatch or resource borrows.
            }
            if (owned.staging.IsDrained())
                break;
        }
        if (!owned.staging.IsDrained())
            return Failure(AudioErrors::RuntimeInactive);
        for (auto &receipt : receipts)
            if (receipt.sequence.load() != 0 && receipt.status.load() == OperationStatus::Pending)
                receipt.status.store(OperationStatus::Cancelled);  // Native Stop proved the callback cannot still publish this result.
        return Result<void>::Success();
    }

    /** @copydoc AudioFrontend::State::AdvanceClose */
    Result<void> AudioFrontend::State::AdvanceClose(const AudioMonotonicTimestamp deadline) {
        if (pending.has_value() || phase == AudioFrontendPhase::Retained)
            return Result<void>::Success();
        if (started) {
            if (!quiesced)
                return Begin(Operation::Quiesce, Backend::Quiesce{output->open.plannedEpoch}, deadline);
            return Begin(Operation::Stop, Backend::Stop{output->open.plannedEpoch}, deadline);
        }
        if (opened)
            return Begin(Operation::Close, Backend::Close{}, deadline);
        return Release();
    }

}  // namespace Horo::Audio
