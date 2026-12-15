#include "AllocationProbe.h"
#include "AudioStreamingTestFixture.h"
#include "Horo/Audio/AudioMusicClock.h"
#include "Horo/Audio/AudioMusicPlaylist.h"

namespace Horo::Audio {
    namespace {
        using Status = AudioMusicPlaybackStatus;
        using Playback = AudioMusicPlaybackState;
        using enum AudioMusicOperation;
        using enum AudioMusicSectionKind;

        /** @brief The real stream worker decodes numbered stereo frames. Each section owns a separate retained port. */
        struct PlaylistRig final {
            JobSystem jobs{{.workerCount = 1}};
            StreamingTests::PackageFixture package;
            std::shared_ptr<AudioStreamingService> service{StreamingTests::Service(jobs, package, {3, 1, 1U << 20U})};
            AudioRuntimeId owner{AudioRuntimeId::Create(29).Value()};
            AudioMusicTimeline timeline{{owner, 1, 1}, 4, {owner, 1, {owner, 2, 1}}, 1, 1, 48000};
            std::array<AudioMusicSection, 3> sections{{{{}, Intro, 1, 4}, {{}, Loop, 3, 5, 2}, {{}, Outro, 5, 8}}};

            PlaylistRig() {
                std::uint8_t asset = 1;
                for (auto &section : sections) {
                    auto request = StreamingTests::Request(asset++);
                    request.decoder.seekable = true;
                    auto stream = service->Admit(request);
                    REQUIRE(stream.HasValue());
                    section.stream = stream.Value();
                }
            }

            /** @brief Retain all three ports with an optional loop-to-outro overlap. */
            AudioMusicPlaylist Prepare(const std::uint32_t fade = 0) {
                sections[1].crossfadeFrames = fade;
                auto playlist = AudioMusicPlaylist::Create(service, timeline, sections);
                REQUIRE(playlist.HasValue());
                return std::move(playlist).Value();
            }

            /** @brief Fill each ring to its configured lookahead or its actual decoded end. */
            void Fill(const std::size_t first = 0) {
                REQUIRE(StreamingTests::Until([&] {
                    service->Pump();
                    for (std::size_t index = first; index < sections.size(); ++index) {
                        const auto snapshot = service->Snapshot(sections[index].stream);
                        if (!snapshot.HasValue() || (snapshot.Value().bufferedFrames < 4 && !snapshot.Value().sourceEnded))
                            return false;
                    }
                    return true;
                }));
            }

            /** @brief Control retirement after playlist destruction releases every acquired decoder exactly once. */
            void Retire() {
                for (const auto &section : sections)
                    REQUIRE(service->Retire(section.stream).HasValue());
                REQUIRE(service->Shutdown().HasValue());
                CHECK(package.releases.load() == package.opens.load());
            }
        };

        TEST_CASE("Stream playlist preserves half-open trim and loop metadata across a single block", "[audio][music][playlist]") {
            PlaylistRig rig;
            {
                auto playlist = rig.Prepare();
                REQUIRE(playlist.Apply(rig.timeline, Start) == Status::Ok);
                const auto waiting = playlist.Render(8);
                CHECK(waiting.status == Status::Waiting);
                CHECK(waiting.produced == 0);
                CHECK(waiting.cursor == AudioMusicCursor{});
                rig.Fill();
                CHECK(rig.service->Retire(rig.sections[0].stream).HasError());
                const auto allocations = Tests::AllocationProbe::Count();
                const auto frees = Tests::AllocationProbe::FreeCount();
                const auto rendered = playlist.Render(12);
                const auto allocationEnd = Tests::AllocationProbe::Count();
                const auto freeEnd = Tests::AllocationProbe::FreeCount();
                CHECK(allocationEnd == allocations);
                CHECK(freeEnd == frees);
                REQUIRE(rendered.status == Status::Ok);
                CHECK(rendered.produced == 10);
                CHECK(rendered.state == Playback::Finished);
                CHECK(rendered.terminal);
                CHECK(rendered.cursor == AudioMusicCursor{2, 3});
                REQUIRE(ValidateAudioPlanarBlock(rendered.output, StreamingTests::Request().decoder.outputFormat));
                constexpr std::array<float, 12> expected{2, 3, 4, 4, 5, 4, 5, 6, 7, 8, 0, 0};
                for (const auto *plane : rendered.output.planes)
                    CHECK(std::ranges::equal(expected, std::span{plane, expected.size()}));
                CHECK_FALSE(playlist.Render(1).terminal);
                CHECK(playlist.Apply(rig.timeline, Start) == Status::Invalid);
            }
            rig.Retire();
        }

        TEST_CASE("Playlist crossfade phase and final position are invariant to callback partitioning", "[audio][music][playlist]") {
            for (const auto quantum : {1U, 2U, 3U, 8U}) {
                CAPTURE(quantum);
                PlaylistRig rig;
                auto playlist = rig.Prepare(2);
                rig.Fill();
                REQUIRE(playlist.Apply(rig.timeline, Start) == Status::Ok);
                constexpr std::array<float, 8> expected{2, 3, 4, 4, 5, 5, 7, 8};
                std::uint32_t offset{};
                while (offset < expected.size()) {
                    const auto block = playlist.Render(quantum);
                    REQUIRE(block.status == Status::Ok);
                    REQUIRE(block.produced > 0);
                    REQUIRE(offset + block.produced <= expected.size());
                    for (const auto *plane : block.output.planes)
                        CHECK(std::ranges::equal(std::span{plane, block.produced}, std::span{expected}.subspan(offset, block.produced)));
                    offset += block.produced;
                    CHECK(block.terminal == (offset == expected.size()));
                }
                CHECK(playlist.Render(1).cursor == AudioMusicCursor{2, 3});
            }
        }

        TEST_CASE("Playlist waits without consuming either side of an underprepared overlap", "[audio][music][playlist]") {
            PlaylistRig rig;
            rig.sections[0].end = 3;
            rig.sections[0].crossfadeFrames = 2;
            auto playlist = rig.Prepare();
            REQUIRE(playlist.Apply(rig.timeline, Start) == Status::Ok);
            rig.service->Pump();  // A single worker admission prepares only the first stream.
            const auto first = rig.sections.front().stream;
            REQUIRE(StreamingTests::Until([&] {
                return rig.service->Snapshot(first).Value().bufferedFrames == 2;
            }));
            const auto waiting = playlist.Render(2);
            CHECK(waiting.status == Status::Waiting);
            CHECK(waiting.cursor == AudioMusicCursor{});
            CHECK(waiting.produced == 0);
            CHECK(rig.service->Snapshot(first).Value().bufferedFrames == 2);
            rig.Fill();
            const auto ready = playlist.Render(2);
            REQUIRE(ready.status == Status::Ok);
            CHECK(ready.cursor == AudioMusicCursor{1, 2});
            CHECK(ready.output.planes[0][0] == 3.0F);
            CHECK(ready.output.planes[0][1] == 5.0F);
        }

        TEST_CASE("Paused playlist seek positions both sides of a fade and rejects stale epochs", "[audio][music][playlist]") {
            PlaylistRig rig;
            auto playlist = rig.Prepare(2);
            REQUIRE(playlist.Apply(rig.timeline, Start) == Status::Ok);
            CHECK(playlist.Apply(rig.timeline, Seek, {1, 1}) == Status::Busy);
            rig.Fill();
            REQUIRE(playlist.Render(2).produced == 2);
            REQUIRE(playlist.Apply(rig.timeline, Pause) == Status::Ok);
            const auto paused = playlist.Render(2);
            CHECK(paused.cursor == AudioMusicCursor{0, 2});
            CHECK(paused.produced == 0);
            CHECK(paused.output.planes[0][0] == 0.0F);
            auto stale = rig.timeline;
            ++stale.discontinuityRevision;
            CHECK(playlist.Apply(stale, Resume) == Status::Stale);
            CHECK(playlist.Apply(rig.timeline, Seek, {1, 4}) == Status::Invalid);
            REQUIRE(playlist.Apply(rig.timeline, Seek, {1, 3}) == Status::Ok);
            rig.Fill(1);
            const auto positioned = playlist.Render(2);
            CHECK(positioned.state == Playback::Paused);
            CHECK(positioned.cursor == AudioMusicCursor{1, 3});
            REQUIRE(playlist.Apply(rig.timeline, Resume) == Status::Ok);
            const auto overlap = playlist.Render(1);
            CHECK(overlap.cursor == AudioMusicCursor{2, 2});
            CHECK(overlap.output.planes[0][0] == 7.0F);
            REQUIRE(playlist.Apply(rig.timeline, Seek, {0, 0}) == Status::Ok);
            rig.Fill();
            CHECK(playlist.Render(1).output.planes[0][0] == 2.0F);
            REQUIRE(playlist.Apply(rig.timeline, Stop) == Status::Ok);
            CHECK(playlist.Render(1).terminal);
            CHECK_FALSE(playlist.Render(1).terminal);
        }

        TEST_CASE("Playlist rejects malformed sections and observes stopped streams during pause", "[audio][music][playlist]") {
            PlaylistRig rig;
            auto malformed = rig.sections;
            malformed[0].crossfadeFrames = 3;
            malformed[1].crossfadeFrames = 2;
            CHECK(AudioMusicPlaylist::Create(rig.service, rig.timeline, malformed).HasError());
            malformed = rig.sections;
            malformed.back().end = 9;
            CHECK(AudioMusicPlaylist::Create(rig.service, rig.timeline, malformed).HasError());
            malformed = rig.sections;
            malformed[1].stream = malformed.front().stream;
            CHECK(AudioMusicPlaylist::Create(rig.service, rig.timeline, malformed).HasError());
            auto playlist = rig.Prepare();
            REQUIRE(playlist.Apply(rig.timeline, Start) == Status::Ok);
            CHECK(playlist.Render(MaximumAudioCallbackFrames + 1).status == Status::Invalid);
            CHECK(playlist.Render(0).status == Status::Invalid);
            REQUIRE(playlist.Apply(rig.timeline, Pause) == Status::Ok);
            REQUIRE(rig.service->Stop(rig.sections[0].stream).HasValue());
            const auto stopped = playlist.Render(1);
            CHECK(stopped.status == Status::Cancelled);
            CHECK(stopped.terminal);
            CHECK(stopped.state == Playback::Cancelled);
            CHECK(stopped.produced == 0);
            CHECK_FALSE(playlist.Render(1).terminal);
        }

        TEST_CASE("Cancelling a retained outro terminates the playlist before further consumption", "[audio][music][playlist]") {
            PlaylistRig rig;
            auto playlist = rig.Prepare(2);
            REQUIRE(playlist.Apply(rig.timeline, Start) == Status::Ok);
            const auto outro = rig.sections.back().stream;
            AudioMusicCursor expected{};
            SECTION("a pending intro position cannot mask cancellation during seek") {
                REQUIRE(rig.service->Stop(outro).HasValue());
                CHECK(playlist.Apply(rig.timeline, Seek, {1, 0}) == Status::Cancelled);
            }
            SECTION("a paused overlap retains both streams") {
                rig.Fill();
                REQUIRE(playlist.Render(6).produced == 6);
                expected = {1, 3};
                REQUIRE(playlist.Apply(rig.timeline, Pause) == Status::Ok);
                REQUIRE(rig.service->Stop(outro).HasValue());
                SECTION("resume cannot reactivate a cancelled overlap") {
                    CHECK(playlist.Apply(rig.timeline, Resume) == Status::Cancelled);
                }
                SECTION("a competing stop cannot overwrite the cancellation") {
                    CHECK(playlist.Apply(rig.timeline, Stop) == Status::Cancelled);
                }
                SECTION("a stale stop leaves cancellation for the next render") {
                    auto stale = rig.timeline;
                    ++stale.clockGeneration;
                    CHECK(playlist.Apply(stale, Stop) == Status::Stale);
                }
            }
            SECTION("a prepared intro cannot advance after cancellation") {
                rig.Fill();
                REQUIRE(rig.service->Stop(outro).HasValue());
            }
            const auto result = playlist.Render(3);
            CHECK(result.state == Playback::Cancelled);
            CHECK(result.terminal);
            CHECK(result.cursor == expected);
            CHECK(result.produced == 0);
            for (const auto *plane : result.output.planes)
                CHECK(std::ranges::all_of(std::span{plane, 3}, [](const auto value) {
                    return value == 0.0F;
                }));
            CHECK_FALSE(playlist.Render(1).terminal);
        }

        TEST_CASE("A reanchored score marker locates the first outro sample after a paused loop seek", "[audio][transport-integration]") {
            PlaylistRig rig;
            auto playlist = rig.Prepare();
            REQUIRE(playlist.Apply(rig.timeline, Start) == Status::Ok);
            rig.Fill();
            REQUIRE(playlist.Render(1).produced == 1);
            REQUIRE(playlist.Apply(rig.timeline, Pause) == Status::Ok);
            REQUIRE(playlist.Apply(rig.timeline, Seek, {1, 1}) == Status::Ok);
            rig.Fill(1);
            AudioSampleClock clock{rig.owner, 1, 1, 1, 2'001, 48'000, {1, 0}, AudioSampleClockState::Paused};
            // At 48 kHz this fixture's score advances exactly one sample per tick.
            const std::array tempos{AudioMusicTempo{{}, 20'000}};
            const AudioMusicTempoMap map{rig.timeline, clock.sampleFrame, tempos};
            const AudioMusicTarget exit{AudioMusicQuantization::Marker, AudioMusicSegment::Exit, 9};
            const std::array points{AudioMusicPoint{{0, 0, 3}, exit}};
            std::array<AudioMusicBoundary, 1> markers{};
            CHECK(MapAudioMusicBoundaries(map, clock, points, markers) == AudioMusicClockStatus::Paused);
            for (const auto block : {3U, 8U, 2U}) {
                const auto held = playlist.Render(block);
                CHECK(held.produced == 0);
                CHECK(held.cursor == AudioMusicCursor{1, 1});
            }
            REQUIRE(playlist.Apply(rig.timeline, Resume) == Status::Ok);
            clock.state = AudioSampleClockState::Running;
            REQUIRE(MapAudioMusicBoundaries(map, clock, points, markers) == AudioMusicClockStatus::Mapped);
            const auto first = playlist.Render(2);
            REQUIRE(first.produced == 2);
            CHECK(first.output.planes[0][0] == 5.0F);
            CHECK(first.output.planes[0][1] == 4.0F);
            clock.sampleFrame += first.produced;
            REQUIRE(MapAudioMusicBoundaries(map, clock, points, markers) == AudioMusicClockStatus::Mapped);
            const auto crossing = playlist.Render(3);
            REQUIRE(crossing.produced == 3);
            REQUIRE(markers[0].sampleFrame == clock.sampleFrame + 1);
            const auto offset = markers[0].sampleFrame - clock.sampleFrame;
            CHECK(crossing.output.planes[0][offset - 1] == 5.0F);
            CHECK(crossing.output.planes[0][offset] == 6.0F);
            CHECK(crossing.output.planes[0][offset + 1] == 7.0F);
            CHECK(crossing.cursor == AudioMusicCursor{2, 2});
        }
    }  // namespace
}  // namespace Horo::Audio
