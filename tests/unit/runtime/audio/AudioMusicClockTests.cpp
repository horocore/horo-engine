#include "Horo/Audio/AudioMusicClock.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Audio {
    namespace {
        using Status = AudioMusicClockStatus;
        constexpr AudioMusicTarget Beat{AudioMusicQuantization::Beat, AudioMusicSegment::Intro};
        constexpr AudioMusicTarget Bar{AudioMusicQuantization::Bar, AudioMusicSegment::Exit};
        constexpr AudioMusicTarget Marker{AudioMusicQuantization::Marker, AudioMusicSegment::Transition, 77};

        /** @brief Step tempo on beat two, then change meter from 4/4 to 3/8 at the next bar. */
        struct Score final {
            AudioRuntimeId owner{AudioRuntimeId::Create(8).Value()};
            AudioCommandScope scope{owner, 3, {owner, 7, 1}};
            AudioMusicTimeline timeline{{owner, 1, 4}, 2, scope, 5, 6, 44'100};
            AudioSampleClock clock{owner, 3, 5, 6, 0, 44'100, {9, 0}};
            std::array<AudioMusicTempo, 3> tempos{{{{}, 500'011}, {{0, 1}, 400'017}, {{1}, 333'333, 3, 8}}};
            std::array<AudioMusicPoint, 6> points{
                {{{}, Beat}, {{0, 1}, Beat}, {{1}, Bar}, {{1, 0, 240}, Marker}, {{1, 1}, Beat}, {{2}, Bar}}};
            std::array<AudioMusicBoundary, 6> output{};

            /** @brief Resolve the complete prepared window at a fixed origin of 17. */
            Status Map() {
                return MapAudioMusicBoundaries({timeline, 17, tempos}, clock, points, output);
            }
        };

        TEST_CASE("Mapped beats bars and markers preserve fractional tempo phase across render jitter", "[audio][commands][music]") {
            Score score;
            // Each value floors the full rational duration once, including all earlier tempo remainders.
            constexpr std::array expected{17ULL, 22'067ULL, 74'989ULL, 78'664ULL, 82'339ULL, 97'039ULL};
            for (const auto observed : {0U, 31U, 127U, 128U, 3901U, 74000U}) {
                score.clock.sampleFrame = observed;
                score.clock.observedAt.nanoseconds += 13'549;
                REQUIRE(score.Map() == Status::Mapped);
                for (std::size_t i = 0; i < expected.size(); ++i) {
                    CHECK(score.output[i].sampleFrame == expected[i]);
                    CHECK(score.output[i].target == score.points[i].target);
                }
                AudioMusicTransitionScheduler scheduler{score.timeline};
                const AudioMusicTransitionRequest request{{score.timeline, 1}, Bar, 1, 128};
                const std::array commands{AudioCommand{score.scope, AudioStopVoiceCommand{{score.owner, 2, 1}}}};
                const auto decision = scheduler.Schedule(score.clock, request, score.output, commands);
                REQUIRE(decision.status == AudioMusicTransitionStatus::Scheduled);
                CHECK(decision.sampleFrame == 74'989);
            }
        }

        TEST_CASE("Music clock handles long scores and rejects overflowing windows atomically", "[audio][commands][music]") {
            Score score;
            const auto oneTempo = std::span{score.tempos}.first(1);
            const std::array positions{AudioMusicPoint{{}, Beat}, AudioMusicPoint{{3'000'000'000U}, Bar}};
            REQUIRE(MapAudioMusicBoundaries({score.timeline, 17, oneTempo}, score.clock, positions, score.output) == Status::Mapped);
            CHECK(score.output[1].sampleFrame == 264'605'821'200'017ULL);
            const auto last = std::numeric_limits<std::uint64_t>::max();
            CHECK(MapAudioMusicBoundaries({score.timeline, last, oneTempo}, score.clock, positions, score.output) == Status::Overflow);
            CHECK(score.output[0].sampleFrame == 17);
            score.timeline.sampleRate = score.clock.sampleRate = MaximumAudioSampleRate;
            score.tempos[0] = {{}, 0xFF'FFFF, 255, 1};
            CHECK(MapAudioMusicBoundaries({score.timeline, 0, oneTempo}, score.clock, positions, score.output) == Status::Overflow);
            CHECK(score.output[0].sampleFrame == 17);
        }

        TEST_CASE("Music clock rejects discontinuities and reanchors only on an explicit new timeline", "[audio][commands][music]") {
            Score score;
            score.clock.state = AudioSampleClockState::Paused;
            CHECK(score.Map() == Status::Paused);
            score.clock.state = AudioSampleClockState::Running;
            ++score.clock.discontinuityRevision;
            CHECK(score.Map() == Status::StaleClock);
            score.timeline.discontinuityRevision = score.clock.discontinuityRevision;
            ++score.clock.generation;
            CHECK(score.Map() == Status::StaleClock);
            score.timeline.clockGeneration = score.clock.generation;
            const AudioMusicTempoMap reanchored{score.timeline, 8000, score.tempos};
            REQUIRE(MapAudioMusicBoundaries(reanchored, score.clock, score.points, score.output) == Status::Mapped);
            CHECK(score.output[0].sampleFrame == 8000);
            CHECK(score.output[1].sampleFrame == 30'050);
        }

        TEST_CASE("Invalid meter and off-grid musical points leave the whole destination unchanged", "[audio][commands][music]") {
            Score score;
            score.output.front().sampleFrame = 999;
            SECTION("tempo at a fractional beat") {
                score.tempos[1].position.tick = 1;
                CHECK(score.Map() == Status::InvalidTempoMap);
            }
            SECTION("meter change inside a bar") {
                score.tempos[1].beatsPerBar = 3;
                CHECK(score.Map() == Status::InvalidTempoMap);
            }
            SECTION("unsupported beat unit") {
                score.tempos[2].beatUnit = 3;
                CHECK(score.Map() == Status::InvalidTempoMap);
            }
            SECTION("non-increasing tempo map") {
                score.tempos[1].position = {};
                CHECK(score.Map() == Status::InvalidTempoMap);
            }
            SECTION("out-of-meter beat") {
                score.points[4].position.beat = 3;
                CHECK(score.Map() == Status::InvalidPosition);
            }
            SECTION("a marker cannot run into the next beat") {
                score.points[3].position.tick = 480;
                CHECK(score.Map() == Status::InvalidPosition);
            }
            SECTION("a bar cannot start in the middle of a beat") {
                score.points.back().position.tick = 1;
                CHECK(score.Map() == Status::InvalidPosition);
            }
            SECTION("output capacity") {
                const AudioMusicTempoMap map{score.timeline, 0, score.tempos};
                CHECK(MapAudioMusicBoundaries(map, score.clock, score.points, std::span{score.output}.first(5)) == Status::Capacity);
            }
            CHECK(score.output.front().sampleFrame == 999);
        }
    }  // namespace
}  // namespace Horo::Audio
