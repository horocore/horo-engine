#include "AllocationProbe.h"
#include "AudioStreamingTestFixture.h"
#include "Horo/Audio/AudioMusicStemGroup.h"

#include <limits>

namespace Horo::Audio {
    namespace {
        using Status = AudioMusicPlaybackStatus;
        using Playback = AudioMusicPlaybackState;
        using enum AudioMusicOperation;

        /** @brief Two independently buffered stereo streams with numbered source samples and different trim offsets. */
        struct StemRig final {
            JobSystem jobs{{.workerCount = 1}};
            StreamingTests::PackageFixture package;
            std::shared_ptr<AudioStreamingService> service{StreamingTests::Service(jobs, package)};
            AudioRuntimeId owner{AudioRuntimeId::Create(29).Value()};
            AudioMusicTimeline timeline{{owner, 1, 1}, 4, {owner, 1, {owner, 2, 1}}, 1, 1, 48'000};
            std::array<AudioMusicStem, 2> stems{{{{}, 1, 4, 1.0F}, {{}, 4, 7, 0.5F}}};
            std::array<std::uint32_t, 2> capacities;

            explicit StemRig(const std::array<std::uint32_t, 2> frames = {8, 4}) : capacities(frames) {
                for (std::size_t index = 0; index < stems.size(); ++index) {
                    auto request = StreamingTests::Request(static_cast<std::uint8_t>(index + 1));
                    request.decoder.seekable = true;
                    request.ringFrames = capacities[index];
                    request.lookaheadFrames = capacities[index];
                    auto stream = service->Admit(request);
                    REQUIRE(stream.HasValue());
                    stems[index].stream = stream.Value();
                }
            }

            /** @brief Preload the full common loop windows with ordinary service jobs. */
            void Fill() {
                for (std::size_t index = 0; index < stems.size(); ++index)
                    REQUIRE(StreamingTests::PumpUntil(*service, stems[index].stream, capacities[index]));
            }

            /** @brief Retain both sources and schedule their initial worker positions. */
            AudioMusicStemGroup Prepare() {
                auto group = AudioMusicStemGroup::Create(service, timeline, stems);
                REQUIRE(group.HasValue());
                return std::move(group).Value();
            }

            /** @brief Verify per-stem retirement after detached destruction. */
            void Retire() {
                for (const auto &stem : stems)
                    REQUIRE(service->Retire(stem.stream).HasValue());
                CHECK(package.releases.load() == package.opens.load());
                CHECK(service->Snapshot().reservedBytes == 0);
            }
        };

        TEST_CASE("Stem playback holds every layer at the common readable prefix across pause and starvation", "[audio][music][stems]") {
            StemRig rig;
            {
                auto group = rig.Prepare();
                REQUIRE(group.Apply(rig.timeline, Start) == Status::Ok);
                CHECK(group.Render(2).status == Status::Waiting);
                rig.Fill();
                // Worker completion may release job storage concurrently. Observe only the render owner.
                AudioMusicRenderResult first;
                std::size_t allocations{};
                {
                    Tests::AllocationProbe::ScopedMeasurement measurement;
                    first = group.Render(6);
                    allocations = measurement.Snapshot().requests;
                }
                CHECK(allocations == 0);
                REQUIRE(first.status == Status::Waiting);
                CHECK(first.produced == 4);
                CHECK(first.cursor.frame == 4);
                REQUIRE(ValidateAudioPlanarBlock(first.output, StreamingTests::Request().decoder.outputFormat));
                constexpr std::array expected{4.5F, 6.0F, 7.5F, 4.5F, 0.0F, 0.0F};
                for (const auto *plane : first.output.planes)
                    CHECK(std::ranges::equal(std::span(plane, 6), expected));
                CHECK(group.Render(1).produced == 0);
                CHECK(rig.service->Snapshot(rig.stems[0].stream).Value().bufferedFrames == 4);
                CHECK(rig.service->Snapshot(rig.stems[1].stream).Value().underrunFrames == 0);
                REQUIRE(group.Apply(rig.timeline, Pause) == Status::Ok);
                rig.Fill();
                const auto paused = group.Render(3);
                CHECK(paused.cursor.frame == 4);
                CHECK(paused.output.planes[1][1] == 0.0F);
                REQUIRE(group.Apply(rig.timeline, Resume) == Status::Ok);
                const auto resumed = group.Render(2);
                REQUIRE(resumed.status == Status::Ok);
                CHECK(resumed.output.planes[0][0] == 6.0F);
                CHECK(resumed.output.planes[1][1] == 7.5F);
                CHECK(resumed.cursor.frame == 6);
                CHECK(group.Apply(rig.timeline, Stop) == Status::Ok);
                CHECK(group.Render(2).terminal);
                CHECK_FALSE(group.Render(2).terminal);
                CHECK(group.Apply(rig.timeline, Start) == Status::Invalid);
                CHECK(rig.service->Retire(rig.stems[0].stream).HasError());
            }
            rig.Retire();
        }

        TEST_CASE("Virtual stems realize at the current loop phase without consuming another layer early", "[audio][music][stems]") {
            StemRig rig;
            auto group = rig.Prepare();
            const auto one = rig.stems[0].stream;
            const auto two = rig.stems[1].stream;
            REQUIRE(group.Apply(rig.timeline, Start) == Status::Ok);
            CHECK(group.SetStem(rig.timeline, two, 0.0F, true) == Status::Busy);
            rig.Fill();
            REQUIRE(group.SetStem(rig.timeline, two, 0.5F, true) == Status::Ok);
            const auto solo = group.Render(5);
            REQUIRE(solo.produced == 5);
            CHECK(solo.output.planes[0][4] == 3.0F);
            REQUIRE(group.SetStem(rig.timeline, two, 1.0F, false) == Status::Ok);
            CHECK(group.Render(1).status == Status::Waiting);
            CHECK(rig.service->Snapshot(one).Value().bufferedFrames == 3);
            rig.Fill();
            const auto realized = group.Render(2);
            REQUIRE(realized.status == Status::Ok);
            CHECK(realized.output.planes[0][0] == 11.0F);
            CHECK(realized.output.planes[1][1] == 7.0F);
            CHECK(realized.cursor.frame == 7);
            REQUIRE(group.SetStem(rig.timeline, one, 1.0F, true) == Status::Ok);
            REQUIRE(group.SetStem(rig.timeline, two, 1.0F, true) == Status::Ok);
            const auto silent = group.Render(257);
            CHECK(silent.cursor.frame == 264);
            CHECK(silent.output.planes[0][256] == 0.0F);
            REQUIRE(group.SetStem(rig.timeline, one, 1.0F, false) == Status::Ok);
            REQUIRE(group.SetStem(rig.timeline, two, 0.5F, false) == Status::Ok);
            rig.Fill();
            CHECK(group.Render(1).output.planes[0][0] == 4.5F);
        }

        /** @brief Release the worker even if a paused-seek assertion exits the test. */
        struct ReleaseDecode final {
            StreamingTests::PackageFixture &package;

            ~ReleaseDecode() {
                package.holdFinalDecode.store(false);
            }
        };

        TEST_CASE("An in-flight stem fill cannot acknowledge realization after a paused group seek", "[audio][music][stems]") {
            StemRig rig({4, 4});
            auto &second = rig.stems[1];
            second.begin = 5;
            second.end = 8;
            {
                auto group = rig.Prepare();
                REQUIRE(group.Apply(rig.timeline, Start) == Status::Ok);
                {
                    // Only the second stem reaches decoder EOF. Hold its old loop's final frame after the initial seek.
                    const ReleaseDecode release{rig.package};
                    rig.package.holdFinalDecode.store(true);
                    REQUIRE(StreamingTests::Until([&] {
                        rig.service->Pump();
                        return rig.package.finalDecodeEntered.load();
                    }));
                    REQUIRE(rig.service->Snapshot(second.stream).Value().bufferedFrames == 2);
                    REQUIRE(group.SetStem(rig.timeline, second.stream, second.gain, true) == Status::Ok);
                    REQUIRE(group.Apply(rig.timeline, Pause) == Status::Ok);
                    REQUIRE(group.Apply(rig.timeline, Seek, 1) == Status::Ok);
                    REQUIRE(group.SetStem(rig.timeline, second.stream, second.gain, false) == Status::Ok);
                    REQUIRE(group.Apply(rig.timeline, Resume) == Status::Ok);
                }

                // Wait for that exact stale publication without pumping either replacement fill.
                REQUIRE(StreamingTests::Until([&] {
                    const auto jobs = rig.jobs.SnapshotIfChanged(0);
                    return jobs && std::ranges::all_of(jobs->jobs, [](const auto &job) {
                        return job.state == JobState::Succeeded;
                    });
                }));
                CHECK(rig.service->Snapshot(second.stream).Value().bufferedFrames == 0);
                const auto waiting = group.Render(2);
                REQUIRE(waiting.status == Status::Waiting);
                CHECK(waiting.produced == 0);
                CHECK(waiting.cursor.frame == 1);
                rig.Fill();
                const auto resumed = group.Render(3);
                REQUIRE(resumed.status == Status::Ok);
                CHECK(resumed.cursor.frame == 4);
                constexpr std::array expected{6.5F, 8.0F, 5.0F};
                for (const auto *plane : resumed.output.planes)
                    CHECK(std::ranges::equal(std::span(plane, 3), expected));
                REQUIRE(group.Apply(rig.timeline, Stop) == Status::Ok);
                CHECK(group.Render(1).terminal);
                CHECK_FALSE(group.Render(1).terminal);
            }
            rig.Retire();
        }

        TEST_CASE("Stem gains and seeks preserve all layers through mute and paused worker positioning", "[audio][music][stems]") {
            StemRig rig;
            auto group = rig.Prepare();
            rig.Fill();
            REQUIRE(group.Apply(rig.timeline, Start) == Status::Ok);
            REQUIRE(group.Apply(rig.timeline, Pause) == Status::Ok);
            REQUIRE(group.Apply(rig.timeline, Seek, 2) == Status::Ok);
            CHECK(group.Apply(rig.timeline, Seek, 1) == Status::Busy);
            rig.Fill();
            CHECK(group.Render(1).state == Playback::Paused);
            REQUIRE(group.Apply(rig.timeline, Resume) == Status::Ok);
            const auto stream = rig.stems[1].stream;
            REQUIRE(group.SetStem(rig.timeline, stream, 0.0F, false) == Status::Ok);
            CHECK(group.Render(1).output.planes[0][0] == 4.0F);
            REQUIRE(group.SetStem(rig.timeline, stream, 1.0F, false) == Status::Ok);
            auto stale = rig.timeline;
            ++stale.clockGeneration;
            CHECK(group.Apply(stale, Stop) == Status::Stale);
            CHECK(group.SetStem(stale, stream, 0.0F, true) == Status::Stale);
            auto staleStream = stream;
            ++staleStream.generation;
            CHECK(group.SetStem(rig.timeline, staleStream, 0.0F, true) == Status::Stale);
            CHECK(group.SetStem(rig.timeline, stream, std::numeric_limits<float>::quiet_NaN(), true) == Status::Invalid);
            CHECK(group.Apply(rig.timeline, Seek, 3) == Status::Invalid);
            CHECK(group.Render(MaximumAudioCallbackFrames + 1).status == Status::Invalid);
            CHECK(group.Render(1).output.planes[0][0] == 7.0F);
            REQUIRE(rig.service->Stop(stream).HasValue());
            const auto lost = group.Render(2);
            CHECK(lost.status == Status::Cancelled);
            CHECK(lost.state == Playback::Cancelled);
            CHECK(lost.terminal);
            CHECK(lost.produced == 0);
            CHECK(lost.output.planes[0][0] == 0.0F);
            CHECK_FALSE(group.Render(1).terminal);
        }

        TEST_CASE("A stopped required stem cancels the group before a competing control", "[audio][music][stems]") {
            StemRig rig;
            {
                auto group = rig.Prepare();
                const auto revoked = rig.stems[1].stream;
                SECTION("pending positioning on an earlier layer cannot hide cancellation") {
                    REQUIRE(rig.service->Stop(revoked).HasValue());
                    CHECK(group.Apply(rig.timeline, Seek, 1) == Status::Cancelled);
                }
                SECTION("a virtual layer remains required during a pause") {
                    rig.Fill();
                    REQUIRE(group.Apply(rig.timeline, Start) == Status::Ok);
                    REQUIRE(group.Apply(rig.timeline, Pause) == Status::Ok);
                    REQUIRE(group.SetStem(rig.timeline, revoked, 0.0F, true) == Status::Ok);
                    REQUIRE(rig.service->Stop(revoked).HasValue());
                    auto stale = rig.timeline;
                    ++stale.clockGeneration;
                    CHECK(group.Apply(stale, Stop) == Status::Stale);
                    SECTION("resume") {
                        CHECK(group.Apply(rig.timeline, Resume) == Status::Cancelled);
                    }
                    SECTION("stop") {
                        CHECK(group.Apply(rig.timeline, Stop) == Status::Cancelled);
                    }
                    SECTION("a surviving layer cannot change gain or mode") {
                        const auto survivor = rig.stems.front().stream;
                        CHECK(group.SetStem(stale, survivor, 0.5F, true) == Status::Stale);
                        CHECK(group.SetStem(rig.timeline, survivor, 0.5F, true) == Status::Cancelled);
                    }
                }
                const auto terminal = group.Render(2);
                CHECK(terminal.terminal);
                CHECK(terminal.state == Playback::Cancelled);
                CHECK(terminal.cursor.frame == 0);
                CHECK(terminal.produced == 0);
                CHECK(terminal.output.planes[0][0] == 0.0F);
                CHECK_FALSE(group.Render(1).terminal);
            }
            rig.Retire();
        }

        TEST_CASE("Stem alignment is independent of loop, scratch and callback block boundaries", "[audio][music][stems]") {
            StemRig rig({512, 512});
            auto group = rig.Prepare();
            REQUIRE(group.Apply(rig.timeline, Start) == Status::Ok);
            rig.Fill();
            constexpr std::array expected{4.5F, 6.0F, 7.5F};
            std::uint32_t cursor{};
            for (const auto frames : {1U, 257U, 254U}) {
                const auto result = group.Render(frames);
                REQUIRE(result.produced == frames);
                for (std::uint32_t frame = 0; frame < frames; ++frame, ++cursor) {
                    REQUIRE(result.output.planes[0][frame] == expected[cursor % expected.size()]);
                    REQUIRE(result.output.planes[1][frame] == expected[cursor % expected.size()]);
                }
                CHECK(result.cursor.frame == cursor);
            }
        }

        TEST_CASE("Missing and incompatible stems reject preparation without moving any admitted source", "[audio][music][stems]") {
            StemRig rig;
            auto invalid = rig.stems;
            SECTION("missing generation") {
                ++invalid[1].stream.generation;
            }
            SECTION("duplicate consumer") {
                invalid[1].stream = invalid[0].stream;
            }
            SECTION("unequal loop periods") {
                --invalid[1].end;
            }
            SECTION("loop extends beyond decoded data") {
                invalid[1].begin = 6;
                invalid[1].end = 9;
            }
            SECTION("nonfinite gain") {
                invalid[1].gain = std::numeric_limits<float>::infinity();
            }
            REQUIRE(AudioMusicStemGroup::Create(rig.service, rig.timeline, invalid).HasError());
            {
                auto probe = rig.service->RetainedRenderPort(rig.stems[0].stream);
                REQUIRE(probe.HasValue());
                CHECK(probe.Value().PositionReady());
            }
            rig.Retire();
        }
    }  // namespace
}  // namespace Horo::Audio
