#include "Horo/Audio/AudioMusicClock.h"
#include "Horo/Audio/AudioPlaybackEventBridge.h"

#include <catch2/catch_test_macros.hpp>

namespace Horo::Audio {
    namespace {
        using Status = AudioPlaybackEventStatus;
        using Phase = AudioPlaybackEventPhase;

        /** @brief Stable resolved animation clip identity for a committed notification. */
        Assets::AssetId NotifyClip() {
            std::array<std::uint8_t, 16> bytes{};
            bytes.back() = 4;
            return Assets::AssetId::FromBytes(bytes);
        }

        /** @brief Real ingress and callback FIFO with two ordinary slots plus two reserved critical slots. */
        AudioCommandStaging EventStaging(const AudioRuntimeId owner) {
            auto result = AudioCommandStaging::Create(
                {{owner, AudioMemoryPoolId::Create(21).Value(), 5, 4, 2, 4096}, AudioMemoryPoolId::Create(22).Value(), 4, 2, 4, 4096});
            REQUIRE(result.HasValue());
            return std::move(result).Value();
        }

        /** @brief Serial order belongs to one exact animation player or committed gameplay source. */
        struct EventRig final {
            AudioRuntimeId owner{AudioRuntimeId::Create(17).Value()};
            AudioCommandScope scope{owner, 5, {owner, 1, 1}};
            AudioPlaybackEventSource source{scope, AudioAnimationPlayer{2, 3, 0, 4, 0}, 7};
            AudioClockExpectation expected{owner, 5, 3, 7, 13, 2};
            AudioClockCorrelationSnapshot correlation{{owner, 5, 3, 7, 96'000, 48'000, {1, 0}},
                                                      13,
                                                      2,
                                                      2'000'000'000,
                                                      1'000'000'000,
                                                      4'000'000'000};
            AudioCommandStaging staging{EventStaging(owner)};
            AudioCommittedPlaybackEvent event{source,
                                              11,
                                              1,
                                              100,
                                              2'250'000'000,
                                              AudioNotifyTraversal{NotifyClip(), 3, 0, AudioNotifyDirection::Forward},
                                              Phase::Point,
                                              0,
                                              {owner, 2, 1}};
            std::array<ScheduledAudioCommandBatch, 5> slots{};

            EventRig() {
                REQUIRE(staging.RegisterScene(scope.scene) == AudioCommandStagingStatus::Ok);
            }

            /** @brief Reserve a specific retained batch independent of command ingress storage. */
            AudioPlaybackEventResult Submit(AudioPlaybackEventBridge &bridge, const std::uint32_t slot = 1) {
                const AudioMemoryHandle storage{owner, AudioMemoryPoolId::Create(31).Value(), slot, 1};
                return bridge.Schedule(event, correlation, storage, slots[slot - 1]);
            }

            /** @brief Drain one already admitted command without executing any playback in the producer. */
            AudioCommandRecord Read() {
                REQUIRE(staging.Pump(1).published == 1);
                AudioCommandRecord record;
                REQUIRE(staging.TryConsume(record));
                return record;
            }
        };

        TEST_CASE("Committed animation crossings map once per serial without synthesizing skipped frames", "[audio][event-bridge]") {
            EventRig rig;
            AudioPlaybackEventBridge bridge{rig.source, rig.expected, rig.staging};
            const auto admitted = rig.Submit(bridge);
            REQUIRE(admitted.status == Status::Scheduled);
            CHECK(admitted.admission.sequence == 1);
            CHECK(rig.Submit(bridge, 2).status == Status::Duplicate);
            rig.event.traversal->direction = AudioNotifyDirection::Reverse;
            CHECK(rig.Submit(bridge, 2).status == Status::Conflict);
            rig.event.traversal->loopOrdinal = -3;
            rig.event.tick += 90;
            rig.event.serial = 9;
            ++rig.event.voice.slot;
            rig.event.producerNanoseconds += 1'000'000;
            REQUIRE(rig.Submit(bridge, 2).status == Status::Scheduled);
            const auto first = rig.Read();
            const auto second = rig.Read();
            const auto &reference = std::get<AudioScheduledBatchCommand>(first.command.payload);
            CHECK(reference.storage.slot == 1);
            CHECK(reference.target.kind == AudioCommandTargetKind::ExactSampleFrame);
            CHECK(reference.target.sampleFrame == 108'000);
            CHECK(reference.target.clockGeneration == 3);
            CHECK(reference.target.discontinuityRevision == 7);
            CHECK(std::get<AudioScheduledBatchCommand>(second.command.payload).target.sampleFrame == 108'048);
            CHECK(std::get<AudioStartVoiceCommand>(rig.slots[1].commands[0].payload).voice == rig.event.voice);
            CHECK(rig.staging.Pump(4).published == 0);
            rig.event.serial = 1;
            CHECK(rig.Submit(bridge, 3).status == Status::Stale);
        }

        TEST_CASE("A transition closes the original notification window and cannot stop a recycled voice", "[audio][event-bridge]") {
            EventRig rig;
            AudioPlaybackEventBridge bridge{rig.source, rig.expected, rig.staging};
            rig.event.phase = Phase::Begin;
            rig.event.beginSerial = rig.event.serial;
            REQUIRE(rig.Submit(bridge).status == Status::Scheduled);
            rig.event.serial = 2;
            rig.event.phase = Phase::End;
            rig.event.traversal->direction = AudioNotifyDirection::Held;
            ++rig.event.voice.generation;
            CHECK(rig.Submit(bridge, 2).status == Status::Stale);
            --rig.event.voice.generation;
            ++rig.event.traversal->clipGeneration;
            CHECK(rig.Submit(bridge, 2).status == Status::Stale);
            --rig.event.traversal->clipGeneration;
            REQUIRE(rig.Submit(bridge, 2).status == Status::Scheduled);
            CHECK(ClassifyAudioCommand(rig.Read().command) == AudioCommandClass::Ordinary);
            CHECK(ClassifyAudioCommand(rig.Read().command) == AudioCommandClass::Critical);
            CHECK(std::get<AudioStopVoiceCommand>(rig.slots[1].commands[0].payload).voice == rig.event.voice);
            ++rig.event.serial;
            CHECK(rig.Submit(bridge, 3).status == Status::Stale);
        }

        TEST_CASE("Gameplay events require a committed mapping and explicit late policy", "[audio][event-bridge]") {
            EventRig rig;
            rig.source.producer = AudioGameplayProducer{77, 3};
            rig.event.source = rig.source;
            AudioPlaybackEventBridge bridge{rig.source, rig.expected, rig.staging};
            CHECK(rig.Submit(bridge).status == Status::Invalid);
            rig.event.traversal.reset();
            ++rig.event.source.mappingRevision;
            CHECK(rig.Submit(bridge).status == Status::Stale);
            --rig.event.source.mappingRevision;
            ++rig.correlation.producerGeneration;
            CHECK(rig.Submit(bridge).mapping == AudioClockMappingStatus::StaleClock);
            --rig.correlation.producerGeneration;
            rig.correlation.clock.state = static_cast<AudioSampleClockState>(99);
            CHECK(rig.Submit(bridge).status == Status::Invalid);
            rig.correlation.clock.state = AudioSampleClockState::Paused;
            CHECK(rig.Submit(bridge).mapping == AudioClockMappingStatus::Paused);
            rig.correlation.clock.state = AudioSampleClockState::Running;
            rig.event.producerNanoseconds = 1'750'000'000;
            CHECK(rig.Submit(bridge).status == Status::Late);
            AudioPlaybackEventBridge fallback{rig.source, rig.expected, rig.staging, AudioPlaybackLatePolicy::NextBuffer};
            REQUIRE(rig.Submit(fallback).status == Status::ScheduledLate);
            CHECK(rig.slots[0].target.kind == AudioCommandTargetKind::NextBufferBoundary);
            CHECK(rig.Read().sequence == 1);
        }

        TEST_CASE("An older running clock cannot replay a paused animation crossing into the past", "[audio][event-bridge]") {
            for (const auto policy : {AudioPlaybackLatePolicy::Reject, AudioPlaybackLatePolicy::NextBuffer}) {
                EventRig rig;
                AudioPlaybackEventBridge bridge{rig.source, rig.expected, rig.staging, policy};
                const auto earlier = rig.correlation;
                rig.correlation.clock.sampleFrame = 120'000;
                rig.correlation.producerNanoseconds = 2'500'000'000;
                rig.correlation.clock.state = AudioSampleClockState::Paused;
                CHECK(rig.Submit(bridge).mapping == AudioClockMappingStatus::Paused);
                const auto paused = rig.correlation;
                rig.correlation = earlier;
                const auto stale = rig.Submit(bridge);
                CHECK(stale.status == Status::Unmapped);
                CHECK(stale.mapping == AudioClockMappingStatus::StaleClock);
                CHECK(rig.slots[0].commandCount == 0);
                CHECK(rig.staging.Pump(1).published == 0);

                rig.correlation = paused;
                rig.correlation.clock.state = AudioSampleClockState::Running;
                if (policy == AudioPlaybackLatePolicy::Reject) {
                    CHECK(rig.Submit(bridge, 2).status == Status::Late);
                    CHECK(rig.staging.Pump(1).published == 0);
                } else {
                    REQUIRE(rig.Submit(bridge, 2).status == Status::ScheduledLate);
                    CHECK(rig.slots[1].target.kind == AudioCommandTargetKind::NextBufferBoundary);
                    CHECK(rig.Submit(bridge, 3).status == Status::Duplicate);
                    CHECK(rig.Read().sequence == 1);
                }
            }
        }

        TEST_CASE("An expired notify cannot retry against a clock older than the observed pause", "[audio][event-bridge]") {
            EventRig rig;
            AudioPlaybackEventBridge bridge{rig.source, rig.expected, rig.staging, AudioPlaybackLatePolicy::NextBuffer};
            const auto earlier = rig.correlation;
            rig.correlation.clock.state = AudioSampleClockState::Paused;
            rig.correlation.clock.sampleFrame = 120'000;
            rig.correlation.producerNanoseconds = 2'500'000'000;
            rig.correlation.validFromNanoseconds = 2'400'000'000;
            CHECK(rig.Submit(bridge).mapping == AudioClockMappingStatus::OutsideCorrelation);

            rig.correlation = earlier;
            const auto retry = rig.Submit(bridge);
            CHECK(retry.status == Status::Unmapped);
            CHECK(retry.mapping == AudioClockMappingStatus::StaleClock);
            CHECK(rig.slots[0].commandCount == 0);
            CHECK(rig.staging.Pump(1).published == 0);

            rig.correlation.clock.sampleFrame = 120'000;
            rig.correlation.producerNanoseconds = 2'500'000'000;
            REQUIRE(rig.Submit(bridge, 2).status == Status::ScheduledLate);
            CHECK(rig.slots[1].target.kind == AudioCommandTargetKind::NextBufferBoundary);
            CHECK(rig.Read().sequence == 1);
            CHECK(rig.Submit(bridge, 3).status == Status::Duplicate);
            CHECK(rig.staging.Pump(1).published == 0);
        }

        TEST_CASE("A duplicate notify still observes pause without consuming a later serial", "[audio][event-bridge]") {
            EventRig rig;
            AudioPlaybackEventBridge bridge{rig.source, rig.expected, rig.staging};
            REQUIRE(rig.Submit(bridge).status == Status::Scheduled);
            const auto earlier = rig.correlation;
            rig.correlation.clock.state = AudioSampleClockState::Paused;
            rig.correlation.clock.sampleFrame = 100'000;
            CHECK(rig.Submit(bridge, 2).status == Status::Duplicate);
            ++rig.event.serial;
            ++rig.event.voice.slot;
            rig.correlation = earlier;
            CHECK(rig.Submit(bridge, 2).mapping == AudioClockMappingStatus::StaleClock);
            rig.correlation.clock.sampleFrame = 100'000;
            REQUIRE(rig.Submit(bridge, 3).status == Status::Scheduled);
            CHECK(rig.Read().sequence == 1);
            CHECK(rig.Read().sequence == 2);
            CHECK(rig.slots[2].target.sampleFrame == 112'000);
        }

        TEST_CASE("A retired event bridge cannot unload the same scene handle in a new staging epoch", "[audio][event-bridge]") {
            EventRig rig;
            auto retired = rig.source;
            auto oldClock = rig.expected;
            --retired.scope.epoch;
            --oldClock.epoch;
            AudioPlaybackEventBridge stale{retired, oldClock, rig.staging};
            AudioPlaybackEventBridge current{rig.source, rig.expected, rig.staging};
            const auto rejected = stale.Unload(retired.scope);
            CHECK(rejected.status == AudioCommandStagingStatus::InvalidScene);
            CHECK(rejected.sequence == 0);
            REQUIRE(rig.Submit(current).status == Status::Scheduled);
            CHECK(rig.Read().sequence == 1);
            const auto barrier = current.Unload(rig.scope);
            REQUIRE(barrier.status == AudioCommandStagingStatus::Ok);
            CHECK(barrier.sequence == 2);
            CHECK(rig.Read().command.scope == rig.scope);
        }

        TEST_CASE("Queue pressure leaves notify retryable and unload closes only the bound generation", "[audio][event-bridge]") {
            EventRig rig;
            AudioPlaybackEventBridge bridge{rig.source, rig.expected, rig.staging};
            for (std::uint32_t index = 1; index <= 2; ++index) {
                rig.event.serial = index;
                rig.event.voice.slot = index;
                REQUIRE(rig.Submit(bridge, index).status == Status::Scheduled);
            }
            rig.event.serial = 3;
            rig.event.voice.slot = 3;
            const auto blocked = rig.Submit(bridge, 3);
            CHECK(blocked.status == Status::StagingRejected);
            CHECK(blocked.admission.status == AudioCommandStagingStatus::OrdinaryFull);
            CHECK(rig.slots[2].commandCount == 0);
            CHECK(rig.Read().sequence == 1);
            REQUIRE(rig.Submit(bridge, 3).status == Status::Scheduled);
            auto stale = rig.scope;
            ++stale.scene.generation;
            CHECK(bridge.Unload(stale).status == AudioCommandStagingStatus::InvalidScene);
            const auto barrier = bridge.Unload(rig.scope);
            REQUIRE(barrier.status == AudioCommandStagingStatus::Ok);
            CHECK(barrier.sequence == 4);
            ++rig.event.serial;
            CHECK(rig.Submit(bridge, 4).status == Status::Closed);
            CHECK(rig.Read().sequence == 2);
            CHECK(rig.Read().sequence == 3);
            CHECK(std::holds_alternative<AudioSceneUnloadCommand>(rig.Read().command.payload));
        }

        TEST_CASE("An exhausted notify lane still admits matching ends and recovers capacity", "[audio][event-bridge]") {
            EventRig rig;
            AudioPlaybackEventBridge bridge{rig.source, rig.expected, rig.staging};
            rig.event.phase = Phase::Begin;
            std::array<ScheduledAudioCommandBatch, MaximumAudioPlaybackWindows + 2> batches{};
            const auto open = [&](const std::uint32_t slot) {
                rig.event.serial = rig.event.beginSerial = slot;
                rig.event.voice.slot = slot;
                const AudioMemoryHandle storage{rig.owner, AudioMemoryPoolId::Create(31).Value(), slot, 1};
                return bridge.Schedule(rig.event, rig.correlation, storage, batches[slot - 1]).status;
            };
            for (std::uint32_t slot = 1; slot <= MaximumAudioPlaybackWindows; ++slot) {
                REQUIRE(open(slot) == Status::Scheduled);
                REQUIRE(rig.Read().sequence == slot);
            }
            CHECK(open(MaximumAudioPlaybackWindows + 1) == Status::Capacity);
            rig.event.phase = Phase::End;
            rig.event.voice.slot = 1;
            rig.event.beginSerial = 1;
            const AudioMemoryHandle storage{rig.owner, AudioMemoryPoolId::Create(31).Value(), MaximumAudioPlaybackWindows + 1, 1};
            REQUIRE(bridge.Schedule(rig.event, rig.correlation, storage, batches[MaximumAudioPlaybackWindows]).status == Status::Scheduled);
            rig.event.phase = Phase::Begin;
            CHECK(open(MaximumAudioPlaybackWindows + 2) == Status::Scheduled);
        }

        TEST_CASE("A full critical queue closes the lane before the retried unload barrier", "[audio][event-bridge]") {
            EventRig rig;
            AudioPlaybackEventBridge bridge{rig.source, rig.expected, rig.staging};
            for (std::uint32_t slot = 1; slot <= 4; ++slot) {
                rig.event.serial = slot;
                rig.event.phase = slot <= 2 ? Phase::Begin : Phase::End;
                rig.event.voice.slot = slot <= 2 ? slot : slot - 2;
                rig.event.beginSerial = rig.event.voice.slot;
                REQUIRE(rig.Submit(bridge, slot).status == Status::Scheduled);
            }
            REQUIRE(bridge.Unload(rig.scope).status == AudioCommandStagingStatus::CriticalRetry);
            CHECK(rig.Read().sequence == 1);
            ++rig.event.serial;
            CHECK(rig.Submit(bridge, 5).status == Status::Closed);
            CHECK(bridge.Unload(rig.scope).sequence == 5);
            CHECK(bridge.Unload(rig.scope).status == AudioCommandStagingStatus::AlreadyStaged);
        }

        TEST_CASE("Jittered animation and quantized music reach one sample through the shared FIFO", "[audio][transport-integration]") {
            for (const auto jitterMs : {0U, 1U, 73U, 246U, 249U}) {
                EventRig rig;
                auto &clock = rig.correlation.clock;
                clock.sampleFrame += 48 * jitterMs;
                rig.correlation.producerNanoseconds += 1'000'000 * jitterMs;
                const AudioMusicTimeline timeline{{rig.owner, 1, 1}, 2, rig.scope, 3, 7, 48'000};
                const std::array tempos{AudioMusicTempo{}};
                const AudioMusicTarget marker{AudioMusicQuantization::Marker, AudioMusicSegment::Transition, 25};
                const std::array points{AudioMusicPoint{{0, 0, 480}, marker}};
                std::array<AudioMusicBoundary, 1> boundaries{};
                REQUIRE(MapAudioMusicBoundaries({timeline, 96'000, tempos}, clock, points, boundaries) == AudioMusicClockStatus::Mapped);
                AudioMusicTransitionScheduler scheduler{timeline};
                const AudioMusicTransitionRequest request{{timeline, 1}, marker, 96'000, 48};
                const std::array commands{AudioCommand{rig.scope, AudioStartVoiceCommand{{rig.owner, 4, 1}}}};
                REQUIRE(scheduler.Schedule(clock, request, boundaries, commands).status == AudioMusicTransitionStatus::Scheduled);
                REQUIRE(scheduler.Handoff(request.id, clock, rig.slots[0]) == AudioMusicTransitionStatus::HandedOff);
                const AudioMemoryHandle storage{rig.owner, AudioMemoryPoolId::Create(31).Value(), 1, 1};
                AudioCommand reference;
                REQUIRE(MakeScheduledAudioBatchCommand(rig.slots[0], storage, reference) == ScheduledAudioCommandBatchStatus::Ok);
                REQUIRE(rig.staging.Submit(reference).sequence == 1);

                AudioPlaybackEventBridge bridge{rig.source, rig.expected, rig.staging};
                rig.event.serial = 39;
                rig.event.tick += 13;
                REQUIRE(rig.Submit(bridge, 2).admission.sequence == 2);
                CHECK(rig.Submit(bridge, 3).status == Status::Duplicate);
                REQUIRE(bridge.Unload(rig.scope).sequence == 3);
                for (std::uint32_t slot = 1; slot <= 2; ++slot) {
                    const auto record = rig.Read();
                    CHECK(record.command.scope == rig.scope);
                    const auto &batch = std::get<AudioScheduledBatchCommand>(record.command.payload);
                    CHECK(batch.storage.slot == slot);
                    CHECK(batch.target.sampleFrame == 108'000);
                    CHECK(batch.target.clockGeneration == timeline.clockGeneration);
                    CHECK(batch.target.discontinuityRevision == timeline.discontinuityRevision);
                }
                CHECK(std::holds_alternative<AudioSceneUnloadCommand>(rig.Read().command.payload));
                CHECK(rig.staging.Pump(4).published == 0);
            }
        }

        TEST_CASE("Device replacement fences pending music and skipped animation before scene retirement",
                  "[audio][transport-integration]") {
            EventRig rig;
            auto &clock = rig.correlation.clock;
            const AudioMusicTimeline timeline{{rig.owner, 1, 1}, 2, rig.scope, 3, 7, 48'000};
            AudioMusicTransitionScheduler music{timeline};
            const AudioMusicTarget beat{AudioMusicQuantization::Beat, AudioMusicSegment::Intro};
            const std::array boundaries{AudioMusicBoundary{108'000, beat}};
            const AudioMusicTransitionRequest request{{timeline, 1}, beat, 96'000, 48};
            const std::array commands{AudioCommand{rig.scope, AudioStartVoiceCommand{{rig.owner, 4, 1}}}};
            REQUIRE(music.Schedule(clock, request, boundaries, commands).status == AudioMusicTransitionStatus::Scheduled);
            AudioPlaybackEventBridge bridge{rig.source, rig.expected, rig.staging};
            ++clock.generation;
            clock.sampleFrame = 0;
            rig.event.serial = 12;
            CHECK(music.Handoff(request.id, clock, rig.slots[0]) == AudioMusicTransitionStatus::Stale);
            CHECK(music.Cancel(request.id) == AudioMusicTransitionStatus::Cancelled);
            CHECK(rig.Submit(bridge, 2).mapping == AudioClockMappingStatus::StaleClock);
            CHECK(rig.slots[0].commandCount == 0);
            CHECK(rig.slots[1].commandCount == 0);
            REQUIRE(bridge.Unload(rig.scope).sequence == 1);
            const auto barrier = rig.Read();
            REQUIRE(std::holds_alternative<AudioSceneUnloadCommand>(barrier.command.payload));
            REQUIRE(barrier.command.scope == rig.scope);
            // Simulate host execution acknowledgement. No batch reached this scene before the barrier.
            REQUIRE(rig.staging.AcknowledgeScene(rig.scope.scene, barrier.sequence) == AudioCommandStagingStatus::Ok);
            ++rig.source.scope.scene.generation;
            REQUIRE(rig.staging.RegisterScene(rig.source.scope.scene) == AudioCommandStagingStatus::Ok);
            ++rig.expected.clockGeneration;
            AudioPlaybackEventBridge replacement{rig.source, rig.expected, rig.staging};
            CHECK(rig.Submit(replacement).status == Status::Stale);
            rig.event.source = rig.source;
            ++rig.event.voice.generation;
            REQUIRE(rig.Submit(replacement).status == Status::Scheduled);
            const auto admitted = rig.Read();
            CHECK(admitted.command.scope == rig.source.scope);
            CHECK(std::get<AudioScheduledBatchCommand>(admitted.command.payload).target.sampleFrame == 12'000);
        }
    }  // namespace
}  // namespace Horo::Audio
