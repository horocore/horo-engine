#include "AudioRepeatedPlaybackTestFixture.h"
#include "AudioVoiceRenderTestFixture.h"
#include "Horo/Audio/AudioDialogue.h"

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
            void StartFirst() {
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
                rig.voice->EndBlock();
                REQUIRE(rig.voice->Reconcile().applied);
                reservation = {.snapshot = rig.registry->Snapshot(first.voice).Value(), .priority = first.priority, .physical = true};
                admission.voices = {&reservation, 1};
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
    }  // namespace
}  // namespace Horo::Tests::VoiceRenderFixture
