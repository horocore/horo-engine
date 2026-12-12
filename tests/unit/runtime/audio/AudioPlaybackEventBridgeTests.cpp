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
            auto result = AudioCommandStaging::Create({{owner, AudioMemoryPoolId::Create(21).Value(), 5, 4, 2, 4096},
                                                       AudioMemoryPoolId::Create(22).Value(), 4, 2, 4, 4096});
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
                                                       13, 2, 2'000'000'000, 1'000'000'000, 4'000'000'000};
            AudioCommandStaging staging{EventStaging(owner)};
            AudioCommittedPlaybackEvent event{source, 11, 1, 100, 2'250'000'000,
                                               AudioNotifyTraversal{NotifyClip(), 3, 0, AudioNotifyDirection::Forward},
                                               Phase::Point, 0, {owner, 2, 1}};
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
    }  // namespace
}  // namespace Horo::Audio
