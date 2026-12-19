#include "AudioRepeatedPlaybackTestFixture.h"
#include "AudioVoiceRenderTestFixture.h"
#include "Horo/Audio/AudioDialogue.h"
#include "Horo/Audio/AudioLocalizedVoiceTiming.h"

namespace Horo::Tests::VoiceRenderFixture {
    namespace {
        using Action = AudioDialogueAction;

        /** @brief Two real prepared voices share one generation-checked registry and a single physical reservation. */
        struct DialogueRig final {
            Rig rig;
            AudioDialogueContext context{Scope, IdOf<AudioBusId>(5), 17, 3, 5, 1, 2, 48'000};
            AudioDialogueLane lane{context};
            AudioSampleClock clock{Owner, Scope.epoch, 1, 2, 100, 48'000, {1, 0}};
            AudioVoiceAdmissionRequest admission{Owner, 1, AudioConcurrencyMode::StealLowestPriority, {2, 100}};
            AudioDialogueLine first{{17, 1}, RepeatedPlaybackTest::Clip(1), 3, 5, rig.voice->Voice(), 100};
            AudioDialogueLine second{{17, 2}, RepeatedPlaybackTest::Clip(2), 3, 5, {}, 150, AudioDialoguePolicy::InterruptLowerPriority};
            AudioVoiceAdmissionCandidate reservation;

            DialogueRig() {
                auto voice = rig.registry->CreateVoice();
                REQUIRE(voice.HasValue());
                second.voice = voice.Value();
                REQUIRE(rig.registry->Transition(second.voice, AudioVoiceState::Ready).HasValue());
            }

            /** @brief Publish the actual voice route, dispatch Start, and project the canonical reservation. */
            std::uint32_t StartFirst() {
                const auto decision = lane.Submit(first, *rig.registry, admission);
                REQUIRE(decision.HasValue());
                REQUIRE(decision.Value().action == Action::Start);
                const auto &route = *decision.Value().route;
                CHECK(route.bus == context.voiceBus);
                CHECK(route.source.playback.priority == first.priority);
                CHECK(std::get<AudioClipId>(route.source.sound.target) == first.clip);
                REQUIRE(rig.voice->Apply(rig.Publish(route)) == nullptr);
                rig.Apply(decision.Value().command->payload);
                const auto rendered = rig.voice->Render(16);
                REQUIRE(rendered.error == nullptr);
                CHECK(rendered.input.busIndex == *rig.plan->ResolveBus(context.voiceBus));
                CHECK(rendered.input.samples.planes[0][8] > 0.0F);
                const auto frames = rendered.input.samples.validFrames;
                rig.voice->EndBlock();
                REQUIRE(rig.voice->Reconcile().applied);
                reservation = {.snapshot = rig.registry->Snapshot(first.voice).Value(), .priority = first.priority, .physical = true};
                admission.voices = {&reservation, 1};
                return frames;
            }
        };

        TEST_CASE("Dialogue routes a resolved line to Voice and emits exact start and phoneme evidence", "[audio][dialogue]") {
            DialogueRig test;
            test.StartFirst();
            const auto &snapshot = test.reservation.snapshot;
            CHECK_FALSE(test.lane.Observe(snapshot, test.clock, AudioDialoguePhoneme{1, 21}));
            const auto start = test.lane.Observe(snapshot, test.clock);
            REQUIRE(start.has_value());
            CHECK(start->kind == AudioDialogueTimingKind::Started);
            CHECK(start->cue == test.first.cue);
            CHECK(start->voice == test.first.voice);
            CHECK(start->clock.sampleFrame == 100);
            CHECK_FALSE(test.lane.Observe(snapshot, test.clock));
            test.clock.sampleFrame = 107;
            ++test.clock.discontinuityRevision;
            CHECK_FALSE(test.lane.Observe(snapshot, test.clock, AudioDialoguePhoneme{1, 21}));
            --test.clock.discontinuityRevision;
            const auto phoneme = test.lane.Observe(snapshot, test.clock, AudioDialoguePhoneme{1, 21});
            REQUIRE(phoneme.has_value());
            CHECK(phoneme->kind == AudioDialogueTimingKind::Phoneme);
            CHECK(phoneme->phoneme->id == 21);
            CHECK(phoneme->clock.sampleFrame == 107);
            CHECK_FALSE(test.lane.Observe(snapshot, test.clock, AudioDialoguePhoneme{1, 21}));
            test.clock.sampleFrame = 106;
            CHECK_FALSE(test.lane.Observe(snapshot, test.clock, AudioDialoguePhoneme{2, 32}));
        }

        TEST_CASE("Priority interruption waits for terminal acknowledgement and physical retirement", "[audio][dialogue]") {
            DialogueRig test;
            test.StartFirst();
            REQUIRE(test.lane.Observe(test.reservation.snapshot, test.clock).has_value());
            auto &registry = *test.rig.registry;
            auto &lane = test.lane;
            test.second.priority = test.first.priority;
            CHECK(lane.Submit(test.second, registry, test.admission).Value().action == Action::PriorityRejected);
            ++test.second.priority;
            test.reservation.stealable = false;
            CHECK(lane.Submit(test.second, registry, test.admission).Value().action == Action::ConcurrencyRejected);
            test.reservation.stealable = true;
            const auto decision = lane.Submit(test.second, registry, test.admission);
            REQUIRE(decision.Value().action == Action::Interrupt);
            CHECK(decision.Value().admission == AudioVoiceAdmissionReason::StopLowestPriority);
            CHECK(std::get<AudioStopVoiceCommand>(decision.Value().command->payload).voice == test.first.voice);
            CHECK(lane.Promote(registry, test.admission).Value().action == Action::Busy);
            test.rig.Apply(decision.Value().command->payload);
            REQUIRE(test.rig.voice->Render(16).terminal);
            test.rig.voice->EndBlock();
            test.reservation.snapshot = registry.Snapshot(test.first.voice).Value();
            test.clock.sampleFrame = test.admission.time.sampleFrame = 116;
            const auto stopped = lane.Observe(test.reservation.snapshot, test.clock);
            REQUIRE(stopped.has_value());
            CHECK(stopped->terminal == AudioVoiceTerminalReason::Stopped);
            CHECK_FALSE(lane.Observe(test.reservation.snapshot, test.clock));
            CHECK(lane.Promote(registry, test.admission).Value().action == Action::ConcurrencyRejected);
            test.rig.voice->Close();
            REQUIRE(test.rig.voice->CompleteShutdown(true));
            test.admission.voices = {};
            const auto promoted = lane.Promote(registry, test.admission);
            REQUIRE(promoted.Value().action == Action::Start);
            CHECK(std::get<AudioStartVoiceCommand>(promoted.Value().command->payload).voice == test.second.voice);
            CHECK(lane.Submit(test.first, registry, test.admission).Value().action == Action::Stale);
        }

        TEST_CASE("Dialogue reconciles pre-start cancellation while paused and fences recycled queued voices", "[audio][dialogue]") {
            DialogueRig test;
            auto &registry = *test.rig.registry;
            REQUIRE(test.lane.Submit(test.first, registry, test.admission).Value().action == Action::Start);
            test.second.policy = AudioDialoguePolicy::Queue;
            REQUIRE(test.lane.Submit(test.second, registry, test.admission).Value().action == Action::Queued);
            REQUIRE(registry.Cancel(test.first.voice).HasValue());
            test.clock.state = AudioSampleClockState::Paused;
            const auto terminal = test.lane.Observe(registry.Snapshot(test.first.voice).Value(), test.clock);
            REQUIRE(terminal.has_value());
            CHECK(terminal->kind == AudioDialogueTimingKind::Terminal);
            CHECK(terminal->terminal == AudioVoiceTerminalReason::Cancelled);
            REQUIRE(registry.Cancel(test.second.voice).HasValue());
            REQUIRE(registry.Release(test.second.voice).HasValue());
            const auto fresh = registry.CreateVoice();
            REQUIRE(fresh.HasValue());
            REQUIRE(fresh.Value().slot == test.second.voice.slot);
            CHECK(test.lane.Promote(registry, test.admission).HasError());
            CHECK(registry.State(fresh.Value()).Value() == AudioVoiceState::Created);
        }

        TEST_CASE("A queued dialogue line cannot be promoted by a backdated terminal observation", "[audio][dialogue]") {
            DialogueRig test;
            auto &registry = *test.rig.registry;
            REQUIRE(test.lane.Submit(test.first, registry, test.admission).Value().action == Action::Start);
            test.second.policy = AudioDialoguePolicy::Queue;
            test.admission.time.sampleFrame = 116;
            REQUIRE(test.lane.Submit(test.second, registry, test.admission).Value().action == Action::Queued);
            REQUIRE(registry.Cancel(test.first.voice).HasValue());
            const auto terminal = registry.Snapshot(test.first.voice).Value();
            test.clock.state = AudioSampleClockState::Paused;
            test.clock.sampleFrame = 115;
            CHECK_FALSE(test.lane.Observe(terminal, test.clock));
            CHECK(test.lane.Promote(registry, test.admission).Value().action == Action::Busy);
            test.clock.sampleFrame = 116;
            REQUIRE(test.lane.Observe(terminal, test.clock).has_value());
            test.rig.voice->Close();
            REQUIRE(test.rig.voice->CompleteShutdown(true));
            const auto promoted = test.lane.Promote(registry, test.admission);
            REQUIRE(promoted.Value().action == Action::Start);
            CHECK(std::get<AudioStartVoiceCommand>(promoted.Value().command->payload).voice == test.second.voice);
        }

        TEST_CASE("Queued dialogue rejects stale media and cancels only the named cue", "[audio][dialogue]") {
            DialogueRig test;
            test.first.interruptible = false;
            test.StartFirst();
            auto &registry = *test.rig.registry;
            CHECK(test.lane.Submit(test.second, registry, test.admission).Value().action == Action::PriorityRejected);
            test.second.policy = AudioDialoguePolicy::Queue;
            ++test.second.localeRevision;
            CHECK(test.lane.Submit(test.second, registry, test.admission).Value().action == Action::Stale);
            --test.second.localeRevision;
            ++test.second.contentRevision;
            CHECK(test.lane.Submit(test.second, registry, test.admission).Value().action == Action::Stale);
            --test.second.contentRevision;
            CHECK(test.lane.Submit(test.second, registry, test.admission).Value().action == Action::Queued);
            CHECK_FALSE(test.lane.CancelQueued({18, 2}));
            const auto cancelled = test.lane.CancelQueued(test.second.cue);
            REQUIRE(cancelled.has_value());
            const auto &control = std::get<AudioVoiceControlRequest>(cancelled->payload);
            CHECK(control.voice == test.second.voice);
            CHECK(control.control == AudioVoiceControl::Cancel);
            CHECK_FALSE(test.lane.CancelQueued(test.second.cue));
            CHECK(registry.State(test.first.voice).Value() == AudioVoiceState::Playing);
            CHECK(test.lane.Submit(test.second, registry, test.admission).Value().action == Action::Stale);
        }

        TEST_CASE("Pausing dialogue fences delayed phonemes without losing localized cues on resume", "[audio][transport-integration]") {
            DialogueRig test;
            AudioLocalizedVoiceTiming timing;
            const std::array<AudioLocalizedCueMarker, 2> markers{{{test.first.cue, 0}, {{17, 3}, 1, true, 12}}};
            REQUIRE(timing.Prepare(test.context, test.first, {test.first.clip.Asset(), 3, 5, markers}) ==
                    AudioLocalizedTimingStatus::Prepared);
            test.StartFirst();
            const auto &snapshot = test.reservation.snapshot;
            const auto started = test.lane.Observe(snapshot, test.clock);
            REQUIRE(started.has_value());
            REQUIRE(timing.Observe(*started, 10).captionCount == 1);

            test.clock.state = AudioSampleClockState::Paused;
            test.clock.sampleFrame = 108;
            CHECK_FALSE(test.lane.Observe(snapshot, test.clock));
            const AudioDialoguePhoneme phoneme{1, 9};
            test.clock.state = AudioSampleClockState::Running;
            test.clock.sampleFrame = 107;
            CHECK_FALSE(test.lane.Observe(snapshot, test.clock, phoneme));

            test.clock.sampleFrame = 108;
            const auto resumed = test.lane.Observe(snapshot, test.clock, phoneme);
            REQUIRE(resumed.has_value());
            const auto cues = timing.Observe(*resumed, 11);
            REQUIRE(cues.captionCount == 1);
            REQUIRE(cues.visualCount == 1);
            CHECK(cues.captions[0].id == markers[1].cue);
            CHECK(cues.visuals[0].visualCue == markers[1].visualCue);
            CHECK_FALSE(test.lane.Observe(snapshot, test.clock, phoneme));
        }

        TEST_CASE("Interrupting a rendered line retires pending localized cues at the next block", "[audio][transport-integration]") {
            DialogueRig test;
            using Timing = AudioLocalizedTimingStatus;
            AudioLocalizedVoiceTiming outgoing;
            AudioLocalizedVoiceTiming incoming;
            const std::array<AudioLocalizedCueMarker, 2> markers{{{test.first.cue, 0}, {{17, 3}, 1, true, 12}}};
            const std::array replacement{AudioLocalizedCueMarker{test.second.cue, 0}};
            REQUIRE(outgoing.Prepare(test.context, test.first, {test.first.clip.Asset(), 3, 5, markers}) == Timing::Prepared);
            REQUIRE(incoming.Prepare(test.context, test.second, {test.second.clip.Asset(), 3, 5, replacement}) == Timing::Prepared);
            const auto frames = test.StartFirst();
            const auto started = test.lane.Observe(test.reservation.snapshot, test.clock);
            REQUIRE(started.has_value());
            REQUIRE(outgoing.Observe(*started, 10).captionCount == 1);
            CHECK(incoming.Observe(*started, 10).status == Timing::Stale);

            auto &registry = *test.rig.registry;
            const auto interrupted = test.lane.Submit(test.second, registry, test.admission);
            REQUIRE(interrupted.HasValue());
            REQUIRE(interrupted.Value().action == Action::Interrupt);
            test.rig.Apply(interrupted.Value().command->payload);
            REQUIRE(test.rig.voice->Render(16).terminal);
            test.rig.voice->EndBlock();
            test.clock.sampleFrame += frames;
            const auto stopped = test.lane.Observe(registry.Snapshot(test.first.voice).Value(), test.clock);
            REQUIRE(stopped.has_value());
            CHECK(stopped->clock.sampleFrame == started->clock.sampleFrame + 16);
            CHECK(incoming.Observe(*stopped, 11).status == Timing::Stale);
            const auto retired = outgoing.Observe(*stopped, 11);
            CHECK(retired.status == Timing::Closed);
            CHECK(retired.missed == 1);
            CHECK(retired.captionCount == 0);
            CHECK(retired.visualCount == 0);
            CHECK(outgoing.Observe(*stopped, 12).missed == 0);
        }
    }  // namespace
}  // namespace Horo::Tests::VoiceRenderFixture
