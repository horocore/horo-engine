#include "AudioFrontendState.h"

#include <cmath>
#include <limits>

namespace Horo::Audio {
    namespace {
        using Intent = AudioCinematicIntent;

        /** @brief Require a complete resolved media identity, independent of physical voice slots. */
        bool ValidLane(const AudioCinematicLane &lane) noexcept {
            return lane.session && lane.player && lane.track && lane.cue && lane.revision && lane.kind <= AudioCinematicKind::Stem;
        }

        bool ValidClip(const AudioCinematicClip &clip) noexcept {
            return ValidLane(clip.lane) && clip.key && clip.durationNanoseconds && std::isfinite(clip.gain) && clip.gain >= 0 &&
                   clip.gain <= 16 && std::isfinite(clip.pitch) && clip.pitch >= 0.125F && clip.pitch <= 8;
        }

        /** @brief Both discontinuities discard crossed events and establish a new held baseline. */
        bool Hold(const Intent intent) noexcept {
            return intent == Intent::Scrub || intent == Intent::Seek;
        }

        /** @brief Map media-relative offsets with the same checked integer conversion as producer clocks. */
        bool Position(AudioClockCorrelationSnapshot source, const AudioClockExpectation &expected, const std::uint32_t rate,
                      const std::uint64_t nanoseconds, std::uint32_t &position) noexcept {
            source.clock.sampleRate = rate;
            source.clock.sampleFrame = 0;
            source.producerNanoseconds = source.validFromNanoseconds = 0;
            source.validThroughNanoseconds = nanoseconds;
            const auto mapped = MapAudioProducerTimeToSampleFrame(source, expected, nanoseconds);
            if (mapped.status != AudioClockMappingStatus::Mapped || mapped.sampleFrame > std::numeric_limits<std::uint32_t>::max())
                return false;
            position = static_cast<std::uint32_t>(mapped.sampleFrame);
            return true;
        }

        /** @brief Translate intent only inside Audio, keeping the prepared voice identity out of application requests. */
        AudioVoiceControlRequest Control(const AudioCinematicEvent &event, const AudioVoiceHandle voice) noexcept {
            using enum AudioVoiceControl;
            switch (event.request.intent) {
                case Intent::Play:
                    return {voice, Start};
                case Intent::Cut:
                    return {voice, Cancel};
                case Intent::Loop:
                    return {voice, SetLoop, 0, event.loop};
                case Intent::Preroll:
                    return {voice, Seek, event.sourceFrame};
                default:
                    return {voice, Pause};
            }
        }
    }  // namespace

    /** @copydoc Internal::AudioFrontendComposition::PrepareClip */
    Result<void> Internal::AudioFrontendComposition::PrepareClip(AudioFrontendResources &resources, const AudioCinematicClip &clip) {
        if (!ValidClip(clip) || resources.streams || !resources.voice)
            return Result<void>::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        AudioVoiceLoop loop{};
        if (clip.loop) {
            // Include the last sample whose start lies inside the half-open clip interval.
            constexpr std::uint64_t billion = 1'000'000'000;
            const auto rate = resources.voice->ResamplerLookAhead().sampleRate;
            if (!rate || clip.durationNanoseconds > std::numeric_limits<std::uint32_t>::max() * billion / rate)
                return Result<void>::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
            loop = {true, 0, static_cast<std::uint32_t>((clip.durationNanoseconds * rate + billion - 1) / billion)};
        }
        if (auto prepared = resources.voice->PrepareResidentLoop(loop); prepared.HasError())
            return prepared;
        auto &settings = resources.initialVoice.source.playback;
        settings.gain = clip.gain;
        settings.pitch = clip.pitch;
        settings.loop = clip.loop;
        settings.playOnStart = false;
        resources.clip = clip;
        return Result<void>::Success();
    }

    /** @copydoc AudioFrontend::PrerollClip */
    Result<AudioCommandAdmission> AudioFrontend::PrerollClip(const AudioCinematicClip &clip, std::uint64_t timelineNanoseconds,
                                                             std::uint64_t occurrence, const AudioClockCorrelationSnapshot &correlation) {
        using Return = Result<AudioCommandAdmission>;
        if (!state_->resources || state_->resources->clip != clip || !ValidClip(clip) || timelineNanoseconds < clip.startNanoseconds)
            return Return::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        const double scaled = static_cast<double>(timelineNanoseconds - clip.startNanoseconds) * clip.pitch;
        if (scaled >= 0x1p64)
            return Return::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        auto offset = static_cast<std::uint64_t>(scaled);
        if (clip.loop)
            offset %= clip.durationNanoseconds;
        else if (offset >= clip.durationNanoseconds)
            return Return::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        return ScheduleCinematic({clip.lane, clip.key, correlation.producerGeneration, occurrence, Intent::Preroll,
                                  correlation.producerNanoseconds, offset},
                                 correlation);
    }

    /** @copydoc AudioFrontend::BindCinematic */
    Result<void> AudioFrontend::BindCinematic(const AudioCinematicLane &lane, const AudioClockExpectation &clock) {
        auto &c = state_->cinematic;
        if (state_->phase != AudioFrontendPhase::Prepared || state_->resources->streams || c.lane.session)
            return Result<void>::Failure(MakeError(AudioErrors::OperationUnsupported));
        if (state_->resources->clip && state_->resources->clip->lane != lane)
            return Result<void>::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        if (!ValidLane(lane) || clock.owner != state_->voiceIdentity.owner ||
            clock.epoch != state_->output->open.plannedEpoch.callbackEpoch || !clock.clockGeneration || !clock.discontinuityRevision ||
            !clock.producerClockDomain || !clock.producerGeneration)
            return Result<void>::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        c.clock = clock;
        c.lane = lane;
        c.generation.store(clock.producerGeneration);
        return Result<void>::Success();
    }

    /** @copydoc AudioFrontend::PrepareCinematicEvent */
    Result<AudioCinematicEvent> AudioFrontend::PrepareCinematicEvent(const AudioCinematicRequest &request,
                                                                     const AudioClockCorrelationSnapshot &correlation,
                                                                     const AudioClockExpectation &expected,
                                                                     const std::uint32_t sourceRate) {
        using Output = Result<AudioCinematicEvent>;
        const bool loop = request.intent == Intent::Loop;
        if (!ValidLane(request.lane) || !request.key || !request.occurrence || request.intent > Intent::Cut ||
            sourceRate < MinimumAudioSampleRate || sourceRate > MaximumAudioSampleRate ||
            (!loop && (request.loopEndNanoseconds || (request.intent != Intent::Preroll && request.positionNanoseconds))))
            return Output::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        const auto mapped = MapAudioProducerTimeToSampleFrame(correlation, expected, request.sequenceNanoseconds);
        if (request.generation != expected.producerGeneration || mapped.status != AudioClockMappingStatus::Mapped ||
            mapped.sampleFrame < correlation.clock.sampleFrame)
            return Output::Failure(MakeError(AudioErrors::ConcurrencyTimelineStale));
        AudioCinematicEvent event{request, expected, mapped.sampleFrame};
        if (!Position(correlation, expected, sourceRate, request.positionNanoseconds, event.sourceFrame))
            return Output::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        if (loop && (request.positionNanoseconds || request.loopEndNanoseconds)) {
            event.loop = {true, event.sourceFrame, 0};
            if (!Position(correlation, expected, sourceRate, request.loopEndNanoseconds, event.loop.end) ||
                event.loop.begin >= event.loop.end)
                return Output::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        }
        return Output::Success(event);
    }

    /** @copydoc AudioFrontend::ScheduleCinematic */
    Result<AudioCommandAdmission> AudioFrontend::ScheduleCinematic(const AudioCinematicRequest &request,
                                                                   const AudioClockCorrelationSnapshot &correlation) {
        using Output = Result<AudioCommandAdmission>;
        auto &c = state_->cinematic;
        const bool hold = Hold(request.intent);
        if (state_->phase != AudioFrontendPhase::Active || state_->closing || c.cut || !c.lane.session)
            return Output::Failure(MakeError(AudioErrors::RuntimeInactive));
        const bool sameGeneration = request.generation == c.clock.producerGeneration;
        const bool retry = sameGeneration && c.needsHold && !c.barrier;
        if (c.lane != request.lane || correlation.clock.sampleFrame < c.observedFrame ||
            correlation.clock.sampleRate != state_->outputTiming->processingSampleRate ||
            (hold ? request.generation <= c.clock.producerGeneration && !retry : !sameGeneration || request.occurrence <= c.occurrence))
            return Output::Failure(MakeError(AudioErrors::ConcurrencyTimelineStale));
        if (!hold && (c.needsHold || c.barrier || (c.needsPreroll && request.intent != Intent::Preroll && request.intent != Intent::Cut)))
            return Output::Failure(MakeError(AudioErrors::VoiceInvalidTransition));
        auto clock = c.clock;
        clock.producerGeneration = request.generation;
        auto event = PrepareCinematicEvent(request, correlation, clock, state_->resamplerLookAhead.sampleRate);
        if (event.HasError())
            return Output::Failure(event.ErrorValue());
        const auto frame = event.Value().sampleFrame;
        if (hold ? frame != correlation.clock.sampleFrame : frame < c.target)
            return Output::Failure(MakeError(AudioErrors::ConcurrencyTimelineStale));
        if (frame % state_->outputTiming->processingCallbackFrames != 0)
            return Output::Failure(MakeError(AudioErrors::OperationUnsupported));
        c.observedFrame = correlation.clock.sampleFrame;
        if (hold) {
            // Invalidate the previous generation even if the FIFO is full. Only a hold retry can open this generation.
            c.clock = clock;
            c.needsHold = true;
            c.barrier = 0;
            c.generation.store(request.generation, std::memory_order_release);  // NOSONAR - Cancels published and deferred FIFO heads.
        }
        const auto result = state_->Stage(Control(event.Value(), state_->voiceIdentity), {request.generation, frame, request.intent});
        if (result.HasValue() && result.Value().status == AudioCommandStagingStatus::Ok) {
            c.occurrence = request.occurrence;
            c.target = frame;
            if (hold || request.intent == Intent::Preroll || request.intent == Intent::Cut)
                c.barrier = result.Value().sequence;
            if (hold || request.intent == Intent::Preroll)
                c.needsPreroll = true;
        }
        return result;
    }

    /** @copydoc AudioFrontend::State::ReconcileCinematic */
    void AudioFrontend::State::ReconcileCinematic(const std::uint64_t sequence, const Intent intent,
                                                  const OperationStatus status) noexcept {
        if (sequence != cinematic.barrier)
            return;
        cinematic.barrier = 0;
        if (status != OperationStatus::Applied)
            return;
        if (Hold(intent))
            cinematic.needsHold = false;
        if (intent == Intent::Preroll)
            cinematic.needsPreroll = false;
        if (intent == Intent::Cut)
            cinematic.cut = true;
    }

    /** @copydoc AudioFrontend::State::Dispatch */
    bool AudioFrontend::State::Dispatch(AudioCommandRecord &record, const std::uint64_t frame, const ErrorCodeDescriptor *&error) noexcept {
        if (cinematic.lane.session && std::holds_alternative<AudioVoiceControlRequest>(record.command.payload)) {
            for (const auto &receipt : receipts) {
                if (receipt.sequence.load(std::memory_order_acquire) != record.sequence)  // NOSONAR - Acquires immutable timing.
                    continue;
                const auto timing = receipt.timing;
                if (timing.generation != cinematic.generation.load(std::memory_order_acquire)) {  // NOSONAR - Dispatch linearization point.
                    error = &AudioErrors::OperationCancelled;
                } else if (frame < timing.target) {
                    playback.deferred = record;
                    return false;
                } else if (frame > timing.target && !Hold(timing.intent)) {
                    error = &AudioErrors::ConcurrencyTimelineStale;
                } else {
                    error = ApplyCinematic(record, timing.intent);
                }
                return true;
            }
            error = &AudioErrors::CommandBufferInvalid;
        } else {
            error = resources->voice->Apply(record);
        }
        return true;
    }

    /** @copydoc AudioFrontend::State::ApplyCinematic */
    const ErrorCodeDescriptor *AudioFrontend::State::ApplyCinematic(AudioCommandRecord &record, const Intent intent) noexcept {
        if (Hold(intent) && (!playback.started || playback.paused))
            return nullptr;
        if (intent == Intent::Preroll && playback.started && !playback.paused)
            return &AudioErrors::VoiceInvalidTransition;
        if (intent == Intent::Play && playback.paused)
            std::get<AudioVoiceControlRequest>(record.command.payload).control = AudioVoiceControl::Resume;
        if (const auto *error = resources->voice->Apply(record))
            return error;
        if (intent == Intent::Play) {
            playback.started = true;
            playback.paused = false;
        } else if (intent == Intent::Pause || Hold(intent)) {
            playback.paused = true;
        }
        return nullptr;
    }
}  // namespace Horo::Audio
