#pragma once

/** @file AudioMusicValidation.h
 * @brief Shared clock and target checks for score mapping and transport admission.
 */

#include "Horo/Audio/AudioMusicClock.h"

namespace Horo::Audio::Detail {
    /** @brief Match the complete transport identity before interpreting any frame number. */
    inline AudioMusicClockStatus CheckMusicClock(const AudioMusicTimeline &timeline, const AudioSampleClock &clock,
                                                 const std::uint64_t lastFrame) noexcept {
        const auto &scope = timeline.scope;
        if (!timeline.transport.IsValid() || timeline.transport.owner != scope.owner || !scope.scene.IsValid() ||
            scope.scene.owner != scope.owner || !timeline.definitionRevision || !scope.epoch || !timeline.clockGeneration ||
            !timeline.discontinuityRevision || !timeline.sampleRate || timeline.sampleRate > MaximumAudioSampleRate ||
            !clock.observedAt.clockDomain || clock.state > AudioSampleClockState::Paused)
            return AudioMusicClockStatus::InvalidClock;
        if (clock.owner != scope.owner || clock.epoch != scope.epoch || clock.generation != timeline.clockGeneration ||
            clock.discontinuityRevision != timeline.discontinuityRevision || clock.sampleRate != timeline.sampleRate ||
            clock.sampleFrame < lastFrame)
            return AudioMusicClockStatus::StaleClock;
        return clock.state == AudioSampleClockState::Paused ? AudioMusicClockStatus::Paused : AudioMusicClockStatus::Mapped;
    }

    /** @brief Unknown targets or ambiguous marker identities cannot enter a prepared window. */
    inline bool ValidMusicTarget(const AudioMusicTarget &target) noexcept {
        return target.quantization <= AudioMusicQuantization::Marker && target.segment <= AudioMusicSegment::Transition &&
               (target.quantization == AudioMusicQuantization::Marker) == (target.marker != 0);
    }
}  // namespace Horo::Audio::Detail
