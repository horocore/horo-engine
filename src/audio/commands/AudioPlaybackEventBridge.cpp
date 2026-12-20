#include "Horo/Audio/AudioPlaybackEventBridge.h"

#include <algorithm>

namespace Horo::Audio {
    namespace {
        using Status = AudioPlaybackEventStatus;
        using Phase = AudioPlaybackEventPhase;

        /** @brief A valid pause or retry fences earlier observations independently of the last scheduled target. */
        AudioClockMappingResult ObserveClock(const AudioClockCorrelationSnapshot &correlation, const AudioClockExpectation &expected,
                                             const std::uint64_t timestamp, std::uint64_t &observedFrame) noexcept {
            using enum AudioClockMappingStatus;
            const auto mapped = MapAudioProducerTimeToSampleFrame(correlation, expected, timestamp);
            // An expired or overflowing producer timestamp still carries a validated clock observation.
            if (mapped.status != InvalidSnapshot && mapped.status != StaleClock) {
                if (correlation.clock.sampleFrame < observedFrame)
                    return {StaleClock};
                observedFrame = correlation.clock.sampleFrame;
            }
            return mapped;
        }

        /** @brief Accept only the expected typed evidence for the producer kind. */
        bool ValidProducer(const AudioCommittedPlaybackEvent &event) noexcept {
            if (const auto *player = std::get_if<AudioAnimationPlayer>(&event.source.producer))
                return player->runtime && player->component && player->generation && event.traversal && event.traversal->clip.IsValid() &&
                       event.traversal->clipGeneration && event.traversal->direction <= AudioNotifyDirection::Reverse;
            const auto &producer = std::get<AudioGameplayProducer>(event.source.producer);
            return producer.id && producer.generation && !event.traversal;
        }

        /** @brief Preserve the producer's actual window ownership, including transition and cancellation closures. */
        bool ValidEvent(const AudioCommittedPlaybackEvent &event) noexcept {
            if (!event.source.mappingRevision || !event.serial || !event.tick || !event.eventId || !event.voice.IsValid() ||
                event.voice.owner != event.source.scope.owner || !ValidProducer(event))
                return false;
            switch (event.phase) {
                case Phase::Point:
                    return !event.beginSerial;
                case Phase::Begin:
                    return event.beginSerial == event.serial;
                case Phase::End:
                    return event.beginSerial && event.beginSerial < event.serial;
            }
            return false;
        }

        /** @brief A transition may close a held or reversed duration without repeating its opening direction. */
        bool SameWindow(const AudioCommittedPlaybackEvent &begin, const AudioCommittedPlaybackEvent &end) noexcept {
            return begin.eventId == end.eventId && begin.voice == end.voice &&
                   (!begin.traversal ||
                    (begin.traversal->clip == end.traversal->clip && begin.traversal->clipGeneration == end.traversal->clipGeneration));
        }

        /** @brief Resolve storage for an opening or closing interval without mutating it before queue admission. */
        Status ResolveWindow(const std::span<AudioCommittedPlaybackEvent> windows, const AudioCommittedPlaybackEvent &event,
                             AudioCommittedPlaybackEvent *&slot) noexcept {
            if (event.phase == Phase::End) {
                const auto found = std::ranges::find(windows, event.beginSerial, &AudioCommittedPlaybackEvent::serial);
                if (found == windows.end() || !SameWindow(*found, event))
                    return Status::Stale;
                slot = &*found;
            } else {
                if (std::ranges::find(windows, event.voice, &AudioCommittedPlaybackEvent::voice) != windows.end())
                    return Status::Conflict;
                if (event.phase == Phase::Begin) {
                    const auto free = std::ranges::find(windows, 0U, &AudioCommittedPlaybackEvent::serial);
                    if (free == windows.end())
                        return Status::Capacity;
                    slot = &*free;
                }
            }
            return Status::Scheduled;
        }
    }  // namespace

    /** @copydoc AudioPlaybackEventBridge::AudioPlaybackEventBridge */
    AudioPlaybackEventBridge::AudioPlaybackEventBridge(const AudioPlaybackEventSource &source, const AudioClockExpectation &clock,
                                                       AudioCommandStaging &staging, const AudioPlaybackLatePolicy late) noexcept
        : source_(source), clock_(clock), staging_(staging), late_(late) {}

    /** @copydoc AudioPlaybackEventBridge::Schedule */
    AudioPlaybackEventResult AudioPlaybackEventBridge::Schedule(const AudioCommittedPlaybackEvent &event,
                                                                const AudioClockCorrelationSnapshot &correlation,
                                                                const AudioMemoryHandle &storage,
                                                                ScheduledAudioCommandBatch &retained) noexcept {
        if (closed_)
            return {Status::Closed};
        if (event.source != source_)
            return {Status::Stale};
        if (!ValidEvent(event) || clock_.owner != source_.scope.owner || clock_.epoch != source_.scope.epoch ||
            late_ > AudioPlaybackLatePolicy::NextBuffer || correlation.clock.state > AudioSampleClockState::Paused)
            return {};
        const auto mapped = ObserveClock(correlation, clock_, event.producerNanoseconds, observedFrame_);
        if (last_) {
            if (event.serial == last_->serial)
                return {event == *last_ ? Status::Duplicate : Status::Conflict};
            if (event.serial < last_->serial || event.tick < last_->tick || event.producerNanoseconds < last_->producerNanoseconds)
                return {Status::Stale};
        }
        AudioCommittedPlaybackEvent *window{};
        if (const auto status = ResolveWindow(windows_, event, window); status != Status::Scheduled)
            return {status};
        if (mapped.status != AudioClockMappingStatus::Mapped)
            return {Status::Unmapped, mapped.status};
        const bool late = mapped.sampleFrame < correlation.clock.sampleFrame;
        if (late && late_ == AudioPlaybackLatePolicy::Reject)
            return {Status::Late, mapped.status};
        const auto frame = late ? correlation.clock.sampleFrame : mapped.sampleFrame;
        if (frame < lastFrame_)
            return {Status::Stale, mapped.status};
        ScheduledAudioCommandBatch batch;
        if (!late)
            batch.target = {AudioCommandTargetKind::ExactSampleFrame, frame, clock_.clockGeneration, clock_.discontinuityRevision};
        batch.commandCount = 1;
        auto &command = batch.commands.front();
        command.scope = source_.scope;
        if (event.phase == Phase::End)
            command.payload = AudioStopVoiceCommand{event.voice};
        else
            command.payload = AudioStartVoiceCommand{event.voice};
        AudioCommand reference;
        if (MakeScheduledAudioBatchCommand(batch, storage, reference) != ScheduledAudioCommandBatchStatus::Ok)
            return {Status::Invalid, mapped.status};
        const auto admission = staging_.Submit(reference);
        if (admission.status != AudioCommandStagingStatus::Ok)
            return {Status::StagingRejected, mapped.status, admission};
        // The same control owner pumps staging only after the referenced slot is fully populated.
        retained = batch;
        if (window)
            *window = event.phase == Phase::Begin ? event : AudioCommittedPlaybackEvent{};
        last_ = event;
        lastFrame_ = frame;
        return {late ? Status::ScheduledLate : Status::Scheduled, mapped.status, admission};
    }

    /** @copydoc AudioPlaybackEventBridge::Unload */
    AudioCommandAdmission AudioPlaybackEventBridge::Unload(const AudioCommandScope &scope) noexcept {
        if (scope != source_.scope || scope.owner != clock_.owner || scope.epoch != clock_.epoch)
            return {AudioCommandStagingStatus::InvalidScene};
        const auto admission = staging_.StageScopedSceneUnload(scope);
        using enum AudioCommandStagingStatus;
        if (admission.status == Ok || admission.status == AlreadyStaged || admission.status == CriticalRetry)
            closed_ = true;
        return admission;
    }
}  // namespace Horo::Audio
