#include "Horo/Audio/AudioSaveState.h"

#include <algorithm>
#include <cmath>

namespace Horo::Audio {
    namespace {
        using Status = AudioRestoreStatus;

        /** @brief Check the archive shape independently of any currently installed definition. */
        bool ValidCheckpoint(const AdaptiveMusicCheckpoint &music) noexcept {
            const auto &binding = music.binding;
            if (!music.definition.IsValid() || !binding.definitionRevision || !binding.contentRevision || !binding.state.IsValid() ||
                !binding.segment.IsValid() || music.valueCount > music.values.size() ||
                music.policy > AdaptiveMusicResumePolicy::AllowSegmentRestart)
                return false;
            AudioParameterId previous;
            for (const auto &value : std::span{music.values}.first(music.valueCount)) {
                if (!value.id.IsValid() || value.id <= previous || !std::isfinite(value.value))
                    return false;
                previous = value.id;
            }
            return true;
        }

        /** @brief Accept repeated sounds on distinct emitters, but never duplicate a saved identity. */
        bool Unique(const auto rows, const auto key) noexcept {
            for (const auto &row : rows)
                if (&*std::ranges::find(rows, row.*key, key) != &row)
                    return false;
            return true;
        }

        /** @brief Use the checkpoint owner's exact migration and fallback policy. */
        bool ResolveMusic(const AdaptiveMusicCheckpoint &saved, const AudioRestoreMusic &music, AdaptiveMusicResume &resume) noexcept {
            using enum AdaptiveMusicCheckpointStatus;
            const auto status = RestoreAdaptiveMusic(music.definition, saved, music.context, resume);
            return status == Restored || status == Migrated || status == Restarted;
        }
    }  // namespace

    /** @copydoc ValidateAudioSaveState */
    AudioRestoreStatus ValidateAudioSaveState(const AudioSaveState &state) noexcept {
        if (state.version != AudioSaveVersion)
            return Status::UnsupportedVersion;
        if (state.ambienceCount > state.ambience.size() || state.snapshotCount > state.snapshots.size())
            return Status::Capacity;
        if (state.music && !ValidCheckpoint(*state.music))
            return Status::Invalid;
        if (state.dialogue && (!state.dialogue->cue.IsValid() || !state.dialogue->revision))
            return Status::Invalid;
        const auto ambience = std::span{state.ambience}.first(state.ambienceCount);
        const auto snapshots = std::span{state.snapshots}.first(state.snapshotCount);
        if (!Unique(ambience, &SavedAudioAmbience::emitter) || !Unique(snapshots, &SavedMixerSnapshot::preset))
            return Status::Invalid;
        for (const auto &item : ambience)
            if (!item.emitter.IsValid() || !item.sound.IsValid() || !item.contentRevision)
                return Status::Invalid;
        for (const auto &item : snapshots)
            if (!item.preset.IsValid() || !item.mixer.IsValid() || !item.revision)
                return Status::Invalid;
        return Status::Ready;
    }

    /** @copydoc AudioRestoreSession::Prepare */
    AudioRestoreStatus AudioRestoreSession::Prepare(const AudioSaveState &state, const AudioRestoreMusic *music) noexcept {
        if (prepared_)
            return Status::Duplicate;
        if (const auto status = ValidateAudioSaveState(state); status != Status::Ready)
            return status;
        if (state.music.has_value() != (music != nullptr))
            return state.music ? Status::Waiting : Status::Incompatible;
        if (music) {
            AdaptiveMusicResume candidate;
            if (!ResolveMusic(*state.music, *music, candidate))
                return Status::MusicRejected;
            music_ = candidate;
        }
        state_ = state;
        prepared_ = true;
        return Status::Prepared;
    }

    /** @copydoc AudioRestoreSession::Check */
    AudioRestoreStatus AudioRestoreSession::Check(const AudioRestoreReadiness &evidence) const noexcept {
        if (!prepared_ || evidence.applied.size() < state_.snapshotCount || (music_ && !evidence.positioned))
            return Status::Waiting;
        const auto &epoch = evidence.device;
        if ((state_.ambienceCount || state_.snapshotCount || music_) &&
            (!epoch.device.IsValid() || !epoch.formatRevision || !epoch.callbackEpoch))
            return Status::Waiting;
        if (!std::ranges::equal(evidence.applied, std::span{state_.snapshots}.first(state_.snapshotCount)) ||
            music_.has_value() != evidence.positioned.has_value())
            return Status::Incompatible;
        if (music_) {
            const auto &actual = *evidence.positioned;
            const auto &expected = music_->progress;
            if (actual.timeline != music_->timeline || actual.timeline.scope.owner != epoch.device.owner ||
                actual.timeline.scope.epoch != epoch.callbackEpoch || actual.binding != expected.binding ||
                actual.loopOrdinal != expected.loopOrdinal || actual.frame != expected.frame)
                return Status::Incompatible;
        }
        return Status::Ready;
    }

    /** @copydoc AudioRestoreSession::SubmitAmbience */
    AudioRestoreSubmission AudioRestoreSession::SubmitAmbience(AudioFrontend &frontend, const AudioAmbienceBinding &binding,
                                                               const AudioRestoreReadiness &evidence) {
        if (const auto status = Check(evidence); status != Status::Ready)
            return {status};
        const auto ambience = std::span{state_.ambience}.first(state_.ambienceCount);
        const auto found = std::ranges::find(ambience, binding.resolved);
        if (found == ambience.end())
            return {Status::Incompatible};
        auto &accepted = submitted_[static_cast<std::size_t>(found - ambience.begin())];
        const auto voice = binding.voice.voice;
        const auto live = frontend.Snapshot();
        if (voice != live.voice || live.device != evidence.device)
            return {Status::Incompatible};
        if (accepted.IsValid())
            return {accepted == voice ? Status::Duplicate : Status::Incompatible};
        if (std::ranges::find(submitted_, voice) != submitted_.end())
            return {Status::Incompatible};
        if (live.phase != AudioFrontendPhase::Active || live.failure || live.terminalVoice || live.pendingOperations ||
            binding.voice.state != AudioVoiceState::Ready || binding.voice.terminalReason)
            return {Status::Waiting};
        const auto result = frontend.Transport({voice, AudioVoiceControl::Start});
        if (!result.HasValue())
            return {Status::Rejected};
        if (result.Value().status != AudioCommandStagingStatus::Ok)
            return {Status::Rejected, result.Value()};
        accepted = voice;
        return {Status::Submitted, result.Value()};
    }
}  // namespace Horo::Audio
