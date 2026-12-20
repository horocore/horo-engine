#include "Horo/Audio/AudioDialogue.h"

#include "Horo/Audio/AudioErrors.h"

#include <algorithm>

namespace Horo::Audio {
    namespace {
        using Action = AudioDialogueAction;
        using Decision = Result<AudioDialogueDecision>;

        /** @brief Validate immutable session and prepared media identities before inspecting any reservations. */
        bool ValidLine(const AudioDialogueContext &context, const AudioDialogueLine &line) noexcept {
            const auto &scope = context.scope;
            return scope.scene.IsValid() && scope.scene.owner == scope.owner && scope.epoch && context.voiceBus.IsValid() &&
                   context.clockGeneration && context.discontinuityRevision && context.sampleRate >= MinimumAudioSampleRate &&
                   context.sampleRate <= MaximumAudioSampleRate && context.session && context.localeRevision && context.contentRevision &&
                   line.clip.IsValid() && line.voice.IsValid() && line.voice.owner == scope.owner && line.cue.sequence &&
                   line.priority <= MaximumAudioPriority && line.policy <= AudioDialoguePolicy::InterruptLowerPriority;
        }

        /** @brief Only the exact live, interruptible dialogue reservation may be selected for replacement. */
        bool CanInterrupt(const AudioDialogueLine &current, const AudioVoiceStateMachine &registry,
                          const AudioVoiceAdmissionRequest &request, const AudioVoiceAdmissionDecision &decision) noexcept {
            using enum AudioVoiceState;
            if (decision.action != AudioVoiceAdmissionAction::AdmitPhysical && decision.victim != current.voice)
                return false;
            const auto candidate = std::ranges::find_if(request.voices, [&](const auto &voice) {
                return voice.snapshot.voice == current.voice;
            });
            if (candidate == request.voices.end() || !candidate->stealable || candidate->priority != current.priority)
                return false;
            const auto snapshot = registry.Snapshot(current.voice);
            if (snapshot.HasError() || snapshot.Value() != candidate->snapshot)
                return false;
            const auto state = candidate->snapshot.state;
            return state == Playing || state == Paused || state == Virtual;
        }

        /** @brief Prepare ordinary two-dimensional voice routing. Ducking remains a property of the compiled mixer graph. */
        AudioVoiceRenderRequest Route(const AudioDialogueContext &context, const AudioDialogueLine &line) {
            AudioVoiceRenderRequest route;
            route.bus = context.voiceBus;
            route.source.identity = {context.scope.scene, line.voice.slot, line.voice.generation};
            route.source.sound = {AudioSoundReferenceKind::Clip, line.clip};
            route.source.playback.bus = context.voiceBus;
            route.source.playback.spatialMode = AudioSpatialMode::TwoD;
            route.source.playback.priority = line.priority;
            return route;
        }
    }  // namespace

    /** @copydoc AudioDialogueLane::Submit */
    Result<AudioDialogueDecision> AudioDialogueLane::Submit(const AudioDialogueLine &line, const AudioVoiceStateMachine &registry,
                                                            const AudioVoiceAdmissionRequest &admission) {
        if (!ValidLine(context_, line))
            return Decision::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        if (line.cue.session != context_.session || line.cue.sequence <= lastSequence_ || line.localeRevision != context_.localeRevision ||
            line.contentRevision != context_.contentRevision)
            return Decision::Success({Action::Stale});
        if (queued_ || (active_ && line.policy == AudioDialoguePolicy::RejectBusy))
            return Decision::Success({Action::Busy});
        if (active_ && line.policy == AudioDialoguePolicy::InterruptLowerPriority &&
            (!active_->interruptible || line.priority <= active_->priority))
            return Decision::Success({Action::PriorityRejected});
        return Admit(line, registry, admission);
    }

    /** @copydoc AudioDialogueLane::Promote */
    Result<AudioDialogueDecision> AudioDialogueLane::Promote(const AudioVoiceStateMachine &registry,
                                                             const AudioVoiceAdmissionRequest &admission) {
        if (active_)
            return Decision::Success({Action::Busy});
        if (!queued_)
            return Decision::Success({Action::Stale});
        const auto line = *queued_;
        return Admit(line, registry, admission);
    }

    /** @copydoc AudioDialogueLane::Admit */
    Result<AudioDialogueDecision> AudioDialogueLane::Admit(const AudioDialogueLine &line, const AudioVoiceStateMachine &registry,
                                                           const AudioVoiceAdmissionRequest &admission) {
        if (admission.runtime != context_.scope.owner || admission.time.timelineGeneration != context_.discontinuityRevision ||
            admission.time.sampleFrame < lastFrame_)
            return Decision::Success({Action::Stale});
        const auto incoming = registry.Snapshot(line.voice);
        if (incoming.HasError())
            return Decision::Failure(incoming.ErrorValue());
        if (incoming.Value().state != AudioVoiceState::Ready || (active_ && active_->voice == line.voice))
            return Decision::Failure(MakeError(AudioErrors::VoiceInvalidTransition));
        if (active_ && line.policy == AudioDialoguePolicy::Queue) {
            queued_ = line;
            lastFrame_ = admission.time.sampleFrame;
            lastSequence_ = line.cue.sequence;
            return Decision::Success({Action::Queued});
        }
        const auto evaluated = EvaluateAudioVoiceAdmission(admission);
        if (evaluated.HasError())
            return Decision::Failure(evaluated.ErrorValue());
        const auto &decision = evaluated.Value();
        AudioDialogueDecision result{.action = Action::ConcurrencyRejected, .admission = decision.reason};
        if (active_) {
            if (!CanInterrupt(*active_, registry, admission, decision))
                return Decision::Success(result);
            result.action = Action::Interrupt;
            result.command = AudioCommand{context_.scope, AudioStopVoiceCommand{active_->voice}};
            queued_ = line;
        } else {
            if (decision.action != AudioVoiceAdmissionAction::AdmitPhysical)
                return Decision::Success(result);
            result.action = Action::Start;
            result.route = Route(context_, line);
            result.command = AudioCommand{context_.scope, AudioStartVoiceCommand{line.voice}};
            active_ = line;
            queued_.reset();
            lastPhoneme_ = 0;
            started_ = false;
        }
        lastFrame_ = admission.time.sampleFrame;
        lastSequence_ = line.cue.sequence;
        return Decision::Success(result);
    }

    /** @copydoc AudioDialogueLane::CancelQueued */
    std::optional<AudioCommand> AudioDialogueLane::CancelQueued(const Accessibility::CaptionCueId cue) noexcept {
        if (!queued_ || queued_->cue != cue)
            return std::nullopt;
        const AudioCommand command{context_.scope, AudioVoiceControlRequest{queued_->voice, AudioVoiceControl::Cancel}};
        queued_.reset();
        return command;
    }

    /** @copydoc AudioDialogueLane::Observe */
    std::optional<AudioDialogueTiming> AudioDialogueLane::Observe(const AudioVoiceSnapshot &snapshot, const AudioSampleClock &clock,
                                                                  const std::optional<AudioDialoguePhoneme> phoneme) noexcept {
        if (!active_ || active_->voice != snapshot.voice || snapshot.terminalReason != AudioVoiceTerminalReasonForState(snapshot.state) ||
            clock.owner != context_.scope.owner || clock.epoch != context_.scope.epoch || clock.generation != context_.clockGeneration ||
            clock.discontinuityRevision != context_.discontinuityRevision || clock.sampleRate != context_.sampleRate ||
            clock.sampleFrame < lastFrame_ || !clock.observedAt.clockDomain || clock.state > AudioSampleClockState::Paused)
            return std::nullopt;
        using enum AudioDialogueTimingKind;
        AudioDialogueTiming timing{Started, active_->cue, active_->clip, active_->voice, clock, phoneme, snapshot.terminalReason};
        if (snapshot.terminalReason && !phoneme) {
            timing.kind = Terminal;
            active_.reset();
        } else if (clock.state == AudioSampleClockState::Paused) {
            // Fence delayed running observations without consuming the pending phoneme.
            lastFrame_ = clock.sampleFrame;
            return std::nullopt;
        } else if (snapshot.state != AudioVoiceState::Playing) {
            return std::nullopt;
        } else if (phoneme && started_ && phoneme->id && phoneme->sequence > lastPhoneme_) {
            timing.kind = Phoneme;
            lastPhoneme_ = phoneme->sequence;
        } else if (!phoneme && !started_ && ObserveAudioCueStart(active_->cue, context_.session, clock)) {
            started_ = true;
        } else {
            return std::nullopt;
        }
        lastFrame_ = clock.sampleFrame;
        return timing;
    }
}  // namespace Horo::Audio
