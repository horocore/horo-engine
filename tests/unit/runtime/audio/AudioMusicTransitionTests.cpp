#include "Horo/Audio/AudioMusicTransition.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Audio {
    namespace {
        using Status = AudioMusicTransitionStatus;
        constexpr AudioMusicTarget Intro{AudioMusicQuantization::Beat, AudioMusicSegment::Intro};
        constexpr AudioMusicTarget Exit{AudioMusicQuantization::Bar, AudioMusicSegment::Exit};
        constexpr AudioMusicTarget Bridge{AudioMusicQuantization::Marker, AudioMusicSegment::Transition, 17};

        /** @brief A prepared segment change on a window with coincident targets and nonuniform beat lengths. */
        struct MusicRig final {
            AudioRuntimeId owner{AudioRuntimeId::Create(42).Value()};
            AudioCommandScope scope{owner, 7, {owner, 1, 3}};
            AudioMusicTimeline timeline{{owner, 2, 4}, 12, scope, 8, 6, 48000};
            AudioSampleClock clock{owner, 7, 8, 6, 100, 48000, {1, 0}};
            AudioMusicTransitionScheduler scheduler{timeline};
            AudioMusicTransitionRequest request{{timeline, 1}, Intro, 100, 10};
            std::array<AudioMusicBoundary, 6> boundaries{
                {{110, Intro}, {110, Exit}, {120, Bridge}, {160, Intro}, {210, Bridge}, {230, Exit}}};
            std::array<AudioCommand, 2> commands{AudioCommand{scope, AudioStopVoiceCommand{{owner, 1, 2}}},
                                                 AudioCommand{scope, AudioStartVoiceCommand{{owner, 2, 1}}}};

            /** @brief Submit exactly the current inputs. */
            AudioMusicTransitionResult Schedule() {
                return scheduler.Schedule(clock, request, boundaries, commands);
            }
        };

        TEST_CASE("Music transition owns one exact ordered batch across coincident boundaries", "[audio][commands][music]") {
            MusicRig rig;
            const auto admitted = rig.Schedule();
            REQUIRE(admitted.status == Status::Scheduled);
            CHECK(admitted.sampleFrame == 110);
            rig.commands[0].payload = AudioSceneUnloadCommand{};
            rig.boundaries[0].sampleFrame = 0;
            rig.clock.sampleFrame = 110;
            ScheduledAudioCommandBatch batch;
            REQUIRE(rig.scheduler.Handoff(rig.request.id, rig.clock, batch) == Status::HandedOff);
            CHECK(batch.target.kind == AudioCommandTargetKind::ExactSampleFrame);
            CHECK(batch.target.sampleFrame == 110);
            CHECK(batch.target.clockGeneration == 8);
            CHECK(batch.target.discontinuityRevision == 6);
            REQUIRE(batch.commandCount == 2);
            CHECK(std::holds_alternative<AudioStopVoiceCommand>(batch.commands[0].payload));
            CHECK(std::holds_alternative<AudioStartVoiceCommand>(batch.commands[1].payload));
            AudioCommand published;
            const AudioMemoryHandle storage{rig.owner, AudioMemoryPoolId::Create(3).Value(), 1, 1};
            REQUIRE(MakeScheduledAudioBatchCommand(batch, storage, published) == ScheduledAudioCommandBatchStatus::Ok);
            CHECK(ClassifyAudioCommand(published) == AudioCommandClass::Critical);
            batch.commandCount = 0;
            CHECK(rig.scheduler.Handoff(rig.request.id, rig.clock, batch) == Status::Duplicate);
            CHECK(batch.commandCount == 0);
            CHECK(rig.scheduler.Cancel(rig.request.id) == Status::HandedOff);
        }

        TEST_CASE("Musical fallback keeps the selected segment and reports prefetch or lateness", "[audio][commands][music]") {
            MusicRig rig;
            SECTION("late bar never becomes an earlier beat or marker") {
                rig.request.target = Exit;
                rig.clock.sampleFrame = 111;
                CHECK(rig.Schedule().status == Status::Late);
                rig.request.fallback = AudioMusicFallback::NextBoundary;
                const auto decision = rig.Schedule();
                CHECK(decision.status == Status::DeferredLate);
                CHECK(decision.sampleFrame == 230);
            }
            SECTION("marker requires exact identity and lead") {
                rig.request.target = Bridge;
                ++rig.request.target.marker;
                CHECK(rig.Schedule().status == Status::NoBoundary);
                rig.request.target = Bridge;
                rig.request.prefetchFrames = 21;
                CHECK(rig.Schedule().status == Status::InsufficientPrefetch);
                rig.request.fallback = AudioMusicFallback::NextBoundary;
                const auto decision = rig.Schedule();
                CHECK(decision.status == Status::DeferredPrefetch);
                CHECK(decision.sampleFrame == 210);
            }
            SECTION("lead cannot wrap at the end of the clock") {
                constexpr auto last = std::numeric_limits<std::uint64_t>::max();
                rig.clock.sampleFrame = rig.request.fromFrame = last - 1;
                rig.request.target = Exit;
                rig.boundaries.back().sampleFrame = last;
                rig.request.fallback = AudioMusicFallback::NextBoundary;
                CHECK(rig.Schedule().status == Status::InsufficientPrefetch);
                rig.request.prefetchFrames = 1;
                CHECK(rig.Schedule().sampleFrame == last);
            }
        }

        TEST_CASE("Music cancellation fences retries and stale transport generations", "[audio][commands][music]") {
            MusicRig rig;
            REQUIRE(rig.Schedule().status == Status::Scheduled);
            CHECK(rig.Schedule().status == Status::Duplicate);
            const auto first = rig.request.id;
            ++rig.request.id.sequence;
            CHECK(rig.Schedule().status == Status::Busy);
            auto foreign = first;
            ++foreign.timeline.transport.generation;
            CHECK(rig.scheduler.Cancel(foreign) == Status::Stale);
            CHECK(rig.scheduler.Cancel(first) == Status::Cancelled);
            ScheduledAudioCommandBatch output;
            CHECK(rig.scheduler.Handoff(first, rig.clock, output) == Status::Cancelled);
            REQUIRE(rig.Schedule().status == Status::Scheduled);
            CHECK(rig.scheduler.Cancel(first) == Status::Stale);
            ++rig.clock.discontinuityRevision;
            CHECK(rig.scheduler.Handoff(rig.request.id, rig.clock, output) == Status::Stale);
            --rig.clock.discontinuityRevision;
            rig.clock.sampleFrame = 111;
            CHECK(rig.scheduler.Handoff(rig.request.id, rig.clock, output) == Status::Late);
            rig.clock.sampleFrame = 110;
            CHECK(rig.scheduler.Handoff(rig.request.id, rig.clock, output) == Status::Stale);
            CHECK(output.commandCount == 0);
            CHECK(rig.scheduler.Cancel(rig.request.id) == Status::Cancelled);
        }

        TEST_CASE("Repeated and competing requests cannot rewind a missed music handoff", "[audio][commands][music]") {
            MusicRig rig;
            const auto first = rig.request.id;
            const auto pending = rig.Schedule();
            REQUIRE(pending.status == Status::Scheduled);
            rig.clock.sampleFrame = 120;
            SECTION("a duplicate observes pause") {
                rig.clock.state = AudioSampleClockState::Paused;
                CHECK(rig.Schedule().status == Status::Duplicate);
                rig.clock.state = AudioSampleClockState::Running;
            }
            SECTION("a competing transition observes the running clock") {
                ++rig.request.id.sequence;
                CHECK(rig.Schedule().status == Status::Busy);
            }

            ScheduledAudioCommandBatch output;
            rig.clock.sampleFrame = pending.sampleFrame;
            CHECK(rig.scheduler.Handoff(first, rig.clock, output) == Status::Stale);
            rig.clock.sampleFrame = 120;
            CHECK(rig.scheduler.Handoff(first, rig.clock, output) == Status::Late);
            CHECK(output.commandCount == 0);
            CHECK(rig.scheduler.Cancel(first) == Status::Cancelled);
        }

        TEST_CASE("A paused music clock fences older running observations in the same epoch", "[audio][commands][music]") {
            MusicRig rig;
            auto paused = rig.clock;
            paused.state = AudioSampleClockState::Paused;
            paused.sampleFrame = 111;
            ScheduledAudioCommandBatch output;
            SECTION("a retry cannot reserve a boundary already missed before the pause") {
                REQUIRE(rig.scheduler.Schedule(paused, rig.request, rig.boundaries, rig.commands).status == Status::Paused);
                REQUIRE(rig.Schedule().status == Status::Stale);
                rig.clock.sampleFrame = paused.sampleFrame;
                CHECK(rig.Schedule().status == Status::Late);
                rig.request.fallback = AudioMusicFallback::NextBoundary;
                CHECK(rig.Schedule().sampleFrame == 160);
            }
            SECTION("a missed handoff remains cancellable without publishing") {
                REQUIRE(rig.Schedule().status == Status::Scheduled);
                REQUIRE(rig.scheduler.Handoff(rig.request.id, paused, output) == Status::Paused);
                rig.clock.sampleFrame = 110;
                REQUIRE(rig.scheduler.Handoff(rig.request.id, rig.clock, output) == Status::Stale);
                rig.clock.sampleFrame = paused.sampleFrame;
                CHECK(rig.scheduler.Handoff(rig.request.id, rig.clock, output) == Status::Late);
                CHECK(output.commandCount == 0);
                CHECK(rig.scheduler.Cancel(rig.request.id) == Status::Cancelled);
            }
            SECTION("resume on the exact boundary is still eligible") {
                REQUIRE(rig.Schedule().status == Status::Scheduled);
                paused.sampleFrame = 110;
                REQUIRE(rig.scheduler.Handoff(rig.request.id, paused, output) == Status::Paused);
                rig.clock.sampleFrame = paused.sampleFrame;
                CHECK(rig.scheduler.Handoff(rig.request.id, rig.clock, output) == Status::HandedOff);
                CHECK(output.target.sampleFrame == 110);
            }
        }

        TEST_CASE("Malformed musical windows and mixed commands cannot partially replace a batch", "[audio][commands][music]") {
            MusicRig rig;
            rig.clock.state = AudioSampleClockState::Paused;
            CHECK(rig.Schedule().status == Status::Paused);
            rig.clock.state = AudioSampleClockState::Running;
            ++rig.request.id.timeline.definitionRevision;
            CHECK(rig.Schedule().status == Status::Stale);
            --rig.request.id.timeline.definitionRevision;
            rig.boundaries.back().sampleFrame = 109;
            CHECK(rig.Schedule().status == Status::Invalid);
            rig.boundaries.back().sampleFrame = 230;
            rig.boundaries.back().target.marker = 1;
            CHECK(rig.Schedule().status == Status::Invalid);
            rig.boundaries.back().target.marker = 0;
            ++rig.commands[1].scope.scene.generation;
            CHECK(rig.Schedule().status == Status::Invalid);
            --rig.commands[1].scope.scene.generation;
            const auto original = rig.commands[1];
            rig.commands[1].payload = AudioSceneUnloadCommand{};
            CHECK(rig.Schedule().status == Status::Invalid);
            rig.commands[1] = original;
            std::array<AudioMusicBoundary, MaximumAudioMusicBoundaries + 1> oversized{};
            CHECK(rig.scheduler.Schedule(rig.clock, rig.request, oversized, rig.commands).status == Status::Invalid);
            CHECK(rig.Schedule().status == Status::Scheduled);
        }
    }  // namespace
}  // namespace Horo::Audio
