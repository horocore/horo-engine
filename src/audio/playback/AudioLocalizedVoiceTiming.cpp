#include "Horo/Audio/AudioLocalizedVoiceTiming.h"

#include <algorithm>

namespace Horo::Audio {
    namespace {
        using Status = AudioLocalizedTimingStatus;

        /** @brief Reject ambiguous triggers and duplicate semantic identities before copying the bounded track. */
        bool ValidMarkers(const std::span<const AudioLocalizedCueMarker> markers, const std::uint64_t session) noexcept {
            for (std::size_t index = 0; index < markers.size(); ++index) {
                const auto &marker = markers[index];
                if (marker.cue.session != session || !marker.cue.sequence || (!marker.captionTiming && !marker.visualCue))
                    return false;
                if (index != 0) {
                    const auto &previous = markers[index - 1];
                    if (marker.phonemeSequence < previous.phonemeSequence ||
                        (marker.phonemeSequence == previous.phonemeSequence && marker.cue < previous.cue))
                        return false;
                }
                const auto prior = markers.first(index);
                if (std::ranges::find(prior, marker.cue, &AudioLocalizedCueMarker::cue) != prior.end())
                    return false;
            }
            return true;
        }

        /** @brief Clock changes require a newly resolved generation. A paused voice may still be cancelled. */
        bool MatchesClock(const AudioDialogueContext &context, const AudioSampleClock &clock,
                          const AudioMonotonicTimestamp previous) noexcept {
            if (previous.clockDomain &&
                (clock.observedAt.clockDomain != previous.clockDomain || clock.observedAt.nanoseconds < previous.nanoseconds))
                return false;
            return clock.owner == context.scope.owner && clock.epoch == context.scope.epoch &&
                   clock.generation == context.clockGeneration && clock.discontinuityRevision == context.discontinuityRevision &&
                   clock.sampleRate == context.sampleRate && clock.observedAt.clockDomain != 0 &&
                   clock.state <= AudioSampleClockState::Paused;
        }

        /** @brief Validate the tagged observation before advancing either transport cursor. */
        bool ValidEvent(const AudioDialogueTiming &event) noexcept {
            using enum AudioDialogueTimingKind;
            if (event.kind == Terminal)
                return event.terminal && *event.terminal <= AudioVoiceTerminalReason::Failed && !event.phoneme;
            if (event.terminal || event.clock.state != AudioSampleClockState::Running)
                return false;
            if (event.kind == Started)
                return !event.phoneme;
            return event.kind == Phoneme && event.phoneme && event.phoneme->sequence && event.phoneme->id;
        }
    }  // namespace

    /** @copydoc AudioLocalizedVoiceTiming::Prepare */
    AudioLocalizedTimingStatus AudioLocalizedVoiceTiming::Prepare(const AudioDialogueContext &context, const AudioDialogueLine &line,
                                                                  const AudioResolvedTimingTrack &track) noexcept {
        if (state_ != Status::Invalid)
            return Status::Stale;
        if (track.markers.size() > markers_.size())
            return Status::Capacity;
        if (!track.asset.IsValid() || !line.clip.IsValid() || !line.voice.IsValid() || !line.cue.sequence || !context.session ||
            !context.scope.scene.IsValid() || context.scope.scene.owner != context.scope.owner || !context.localeRevision ||
            !context.contentRevision || !context.scope.epoch || !context.clockGeneration || !context.discontinuityRevision ||
            context.sampleRate < MinimumAudioSampleRate || context.sampleRate > MaximumAudioSampleRate ||
            !ValidMarkers(track.markers, context.session))
            return Status::Invalid;
        if (line.voice.owner != context.scope.owner || line.cue.session != context.session || track.asset != line.clip.Asset() ||
            track.localeRevision != context.localeRevision || track.contentRevision != context.contentRevision ||
            line.localeRevision != track.localeRevision || line.contentRevision != track.contentRevision)
            return Status::Stale;
        context_ = context;
        line_ = line;
        std::ranges::copy(track.markers, markers_.begin());
        count_ = track.markers.size();
        state_ = Status::Prepared;
        return state_;
    }

    /** @copydoc AudioLocalizedVoiceTiming::Observe */
    AudioLocalizedCueBatch AudioLocalizedVoiceTiming::Observe(const AudioDialogueTiming &event, const std::uint64_t observedTick) noexcept {
        if (state_ == Status::Closed || state_ == Status::Invalid)
            return {.status = state_};
        if (!ValidEvent(event))
            return {};
        if (event.cue != line_.cue || event.clip != line_.clip || event.voice != line_.voice ||
            !MatchesClock(context_, event.clock, lastObservation_) || event.clock.sampleFrame < lastFrame_ || observedTick < lastTick_)
            return {.status = Status::Stale};
        if (event.terminal) {
            state_ = Status::Closed;
            return {.status = state_, .missed = count_ - next_};
        }
        const auto trigger = event.phoneme ? event.phoneme->sequence : 0U;
        const bool firstStart = !event.phoneme && state_ == Status::Prepared;
        const bool nextPhoneme = state_ == Status::Observed && trigger > lastPhoneme_;
        if (!firstStart && !nextPhoneme)
            return {.status = Status::Stale};
        state_ = Status::Observed;
        lastObservation_ = event.clock.observedAt;
        lastFrame_ = event.clock.sampleFrame;
        lastTick_ = observedTick;
        lastPhoneme_ = trigger;
        AudioLocalizedCueBatch batch{.status = state_};
        while (next_ < count_ && markers_[next_].phonemeSequence <= trigger) {
            const auto &marker = markers_[next_++];
            if (marker.phonemeSequence != trigger) {
                ++batch.missed;
                continue;
            }
            if (marker.captionTiming)
                batch.captions[batch.captionCount++] = {marker.cue, observedTick};
            if (marker.visualCue)
                batch.visuals[batch.visualCount++] = {marker.cue, marker.visualCue, observedTick};
        }
        return batch;
    }
}  // namespace Horo::Audio
