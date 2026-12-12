#include "Horo/Audio/AudioMusicTransition.h"

#include <algorithm>
#include <ranges>

namespace Horo::Audio {
    namespace {
        using Status = AudioMusicTransitionStatus;

        /** @brief Match the complete transport identity before interpreting any frame number. */
        Status CheckClock(const AudioMusicTimeline &timeline, const AudioSampleClock &clock, const std::uint64_t lastFrame) noexcept {
            const auto &scope = timeline.scope;
            if (!timeline.transport.IsValid() || timeline.transport.owner != scope.owner || !scope.scene.IsValid() ||
                scope.scene.owner != scope.owner || !timeline.definitionRevision || !scope.epoch || !timeline.clockGeneration ||
                !timeline.discontinuityRevision || !timeline.sampleRate || timeline.sampleRate > MaximumAudioSampleRate ||
                !clock.observedAt.clockDomain || clock.state > AudioSampleClockState::Paused)
                return Status::Invalid;
            if (clock.owner != scope.owner || clock.epoch != scope.epoch || clock.generation != timeline.clockGeneration ||
                clock.discontinuityRevision != timeline.discontinuityRevision || clock.sampleRate != timeline.sampleRate ||
                clock.sampleFrame < lastFrame)
                return Status::Stale;
            return clock.state == AudioSampleClockState::Paused ? Status::Paused : Status::Scheduled;
        }

        /** @brief Unknown targets or ambiguous marker identities cannot enter a prepared window. */
        bool ValidTarget(const AudioMusicTarget &target) noexcept {
            return target.quantization <= AudioMusicQuantization::Marker && target.segment <= AudioMusicSegment::Transition &&
                   (target.quantization == AudioMusicQuantization::Marker) == (target.marker != 0);
        }

        /** @brief Choose the first eligible point, measuring lead by subtraction even at the last representable sample. */
        AudioMusicTransitionResult Resolve(const std::uint64_t now, const AudioMusicTransitionRequest &request,
                                           const std::span<const AudioMusicBoundary> boundaries) noexcept {
            if (!ValidTarget(request.target) || request.fallback > AudioMusicFallback::NextBoundary ||
                boundaries.size() > MaximumAudioMusicBoundaries ||
                !std::ranges::is_sorted(boundaries, {}, &AudioMusicBoundary::sampleFrame) ||
                !std::ranges::all_of(boundaries, ValidTarget, &AudioMusicBoundary::target))
                return {};
            auto miss = Status::NoBoundary;
            for (const auto &point : boundaries) {
                if (point.sampleFrame < request.fromFrame || point.target != request.target)
                    continue;
                if (point.sampleFrame >= now && point.sampleFrame - now >= request.prefetchFrames) {
                    if (miss == Status::NoBoundary)
                        return {Status::Scheduled, point.sampleFrame};
                    return {miss == Status::Late ? Status::DeferredLate : Status::DeferredPrefetch, point.sampleFrame};
                }
                if (miss == Status::NoBoundary)
                    miss = point.sampleFrame < now ? Status::Late : Status::InsufficientPrefetch;
                if (request.fallback == AudioMusicFallback::Reject)
                    break;
            }
            return {miss};
        }

        /** @brief Keep lifecycle barriers, storage operations and independently timed commands out of a segment. */
        bool SegmentCommand(const AudioCommand &command) noexcept {
            return std::holds_alternative<AudioStartVoiceCommand>(command.payload) ||
                   std::holds_alternative<AudioStopVoiceCommand>(command.payload) ||
                   std::holds_alternative<AudioSetParameterCommand>(command.payload);
        }
    }  // namespace

    /** @copydoc AudioMusicTransitionScheduler::Schedule */
    AudioMusicTransitionResult AudioMusicTransitionScheduler::Schedule(const AudioSampleClock &clock,
                                                                       const AudioMusicTransitionRequest &request,
                                                                       const std::span<const AudioMusicBoundary> boundaries,
                                                                       const std::span<const AudioCommand> commands) noexcept {
        if (!request.id.sequence || commands.empty() || commands.size() > MaximumScheduledAudioCommands ||
            commands.front().scope != timeline_.scope || !std::ranges::all_of(commands, SegmentCommand))
            return {};
        if (request.id.timeline != timeline_ || request.id.sequence < sequence_)
            return {Status::Stale};
        if (request.id.sequence == sequence_)
            return {Status::Duplicate};
        if (state_ == Status::Scheduled)
            return {Status::Busy};
        if (const auto status = CheckClock(timeline_, clock, lastFrame_); status != Status::Scheduled)
            return {status};
        lastFrame_ = clock.sampleFrame;
        const auto result = Resolve(clock.sampleFrame, request, boundaries);
        if (result.status != Status::Scheduled && result.status != Status::DeferredLate && result.status != Status::DeferredPrefetch)
            return result;
        ScheduledAudioCommandBatch batch{
            .target = {AudioCommandTargetKind::ExactSampleFrame, result.sampleFrame, timeline_.clockGeneration,
                       timeline_.discontinuityRevision},
            .commandCount = static_cast<std::uint32_t>(commands.size())};
        std::ranges::copy(commands, batch.commands.begin());
        if (NormalizeScheduledAudioCommandBatch(batch, pending_) != ScheduledAudioCommandBatchStatus::Ok)
            return {};
        sequence_ = request.id.sequence;
        state_ = Status::Scheduled;
        return result;
    }

    /** @copydoc AudioMusicTransitionScheduler::Cancel */
    AudioMusicTransitionStatus AudioMusicTransitionScheduler::Cancel(const AudioMusicTransitionId &id) noexcept {
        if (id.timeline != timeline_ || id.sequence != sequence_)
            return Status::Stale;
        if (state_ == Status::Scheduled)
            state_ = Status::Cancelled;
        return state_;
    }

    /** @copydoc AudioMusicTransitionScheduler::Handoff */
    AudioMusicTransitionStatus AudioMusicTransitionScheduler::Handoff(const AudioMusicTransitionId &id, const AudioSampleClock &clock,
                                                                     ScheduledAudioCommandBatch &output) noexcept {
        if (id.timeline != timeline_ || id.sequence != sequence_)
            return Status::Stale;
        if (state_ != Status::Scheduled)
            return state_ == Status::HandedOff ? Status::Duplicate : state_;
        if (const auto status = CheckClock(timeline_, clock, lastFrame_); status != Status::Scheduled)
            return status;
        lastFrame_ = clock.sampleFrame;
        if (clock.sampleFrame > pending_.target.sampleFrame)
            return Status::Late;
        output = pending_;
        state_ = Status::HandedOff;
        return state_;
    }
}  // namespace Horo::Audio
