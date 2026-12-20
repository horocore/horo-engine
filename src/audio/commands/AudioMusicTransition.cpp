#include "Horo/Audio/AudioMusicTransition.h"

#include "AudioMusicValidation.h"

#include <algorithm>
#include <ranges>

namespace Horo::Audio {
    namespace {
        using Status = AudioMusicTransitionStatus;

        /** @brief Retain the latest valid frame even while paused so a stale running snapshot cannot rewind the transport. */
        Status ObserveClock(const AudioMusicTimeline &timeline, const AudioSampleClock &clock, std::uint64_t &lastFrame) noexcept {
            using enum AudioMusicClockStatus;
            switch (const auto status = Detail::CheckMusicClock(timeline, clock, lastFrame)) {
                case Mapped:
                case Paused:
                    lastFrame = clock.sampleFrame;
                    return status == Paused ? Status::Paused : Status::Scheduled;
                case StaleClock:
                    return Status::Stale;
                default:
                    return Status::Invalid;
            }
        }

        /** @brief Choose the first eligible point, measuring lead by subtraction even at the last representable sample. */
        AudioMusicTransitionResult Resolve(const std::uint64_t now, const AudioMusicTransitionRequest &request,
                                           const std::span<const AudioMusicBoundary> boundaries) noexcept {
            if (!Detail::ValidMusicTarget(request.target) || request.fallback > AudioMusicFallback::NextBoundary ||
                boundaries.size() > MaximumAudioMusicBoundaries ||
                !std::ranges::is_sorted(boundaries, {}, &AudioMusicBoundary::sampleFrame) ||
                !std::ranges::all_of(boundaries, Detail::ValidMusicTarget, &AudioMusicBoundary::target))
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
        // A retry or competing request still observes the clock for the pending handoff.
        const auto clockStatus = ObserveClock(timeline_, clock, lastFrame_);
        if (request.id.sequence == sequence_)
            return {Status::Duplicate};
        if (state_ == Status::Scheduled)
            return {Status::Busy};
        if (clockStatus != Status::Scheduled)
            return {clockStatus};
        const auto result = Resolve(clock.sampleFrame, request, boundaries);
        if (result.status != Status::Scheduled && result.status != Status::DeferredLate && result.status != Status::DeferredPrefetch)
            return result;
        ScheduledAudioCommandBatch batch{.target = {AudioCommandTargetKind::ExactSampleFrame, result.sampleFrame, timeline_.clockGeneration,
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
        if (const auto status = ObserveClock(timeline_, clock, lastFrame_); status != Status::Scheduled)
            return status;
        if (clock.sampleFrame > pending_.target.sampleFrame)
            return Status::Late;
        output = pending_;
        state_ = Status::HandedOff;
        return state_;
    }
}  // namespace Horo::Audio
