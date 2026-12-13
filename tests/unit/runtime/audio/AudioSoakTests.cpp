#include "AudioStreamingTestFixture.h"
#include "AudioVoiceRenderTestFixture.h"
#include "Horo/Audio/AudioErrors.h"

#include <charconv>
#include <cstdlib>
#include <ctime>
#include <string_view>

namespace Horo::Tests::VoiceRenderFixture {
    namespace {
        namespace Backend = Audio::Backend;
        namespace Streams = Audio::StreamingTests;
        constexpr std::uint32_t FramesPerBlock = 16;
        constexpr std::uint32_t BlocksPerEpoch = 48'000 / FramesPerBlock / 2;
        constexpr std::uint32_t StopBlocks = 3;
        constexpr std::uint32_t GraphBlocks = (BlocksPerEpoch - StopBlocks) / 3;
        static_assert(3 * GraphBlocks + StopBlocks == BlocksPerEpoch);

        /** @brief Simulate one second by default. Longer runs use audio time, independent of host scheduling. */
        std::uint32_t SoakSeconds() {
            const auto *configured = std::getenv("HORO_AUDIO_SOAK_SECONDS");
            if (!configured)
                return 1;
            const std::string_view text{configured};
            std::uint32_t seconds{};
            const auto end = text.data() + text.size();
            const auto parsed = std::from_chars(text.data(), end, seconds);
            REQUIRE(parsed.ec == std::errc{});
            REQUIRE(parsed.ptr == end);
            REQUIRE(seconds > 0);
            REQUIRE(seconds <= 86'400);
            return seconds;
        }

        /** @brief Advance a continuous render segment without Catch assertions inside the allocator measurement. */
        void RenderBlocks(Backend::NullAudioBackend &backend, const std::uint32_t blocks) {
            const auto start = backend.SampleFrame();
            const auto allocations = AllocationProbe::Count();
            const auto frees = AllocationProbe::FreeCount();
            std::uint32_t completed{};
            while (completed < blocks && backend.AdvanceCallback().HasValue())
                ++completed;
            const auto allocated = AllocationProbe::Count() - allocations;
            const auto freed = AllocationProbe::FreeCount() - frees;
            REQUIRE(completed == blocks);
            REQUIRE(allocated == 0);
            REQUIRE(freed == 0);
            REQUIRE(backend.SampleFrame() == start + blocks * FramesPerBlock);
        }

        /** @brief Execute half a second of real Null callbacks, alternating graph publications and detaching at device loss. */
        void RunEpoch(const std::uint64_t serial) {
            MixerFixture::Probe probe;
            MixerFixture::Factory factory{probe};
            Rig rig;
            auto profile = MixerFixture::Profile();
            profile.meter = MixerMeterTap{IdOf<AudioBusId>(2), MixerSendTap::PostFader};
            auto mixer = Runtime(profile);
            NullVoicePort port{*rig.voice, *mixer, rig.staging};
            const AudioDeviceEpoch epoch{{Owner, 1, 1}, 1, serial};
            auto created = Backend::CreateNullAudioBackend({Owner, 1, serial, 1});
            REQUIRE(created.HasValue());
            auto backend = std::move(created).Value();
            StartStereo(*backend, epoch, port);

            const auto handle = rig.voice->Voice();
            for (std::uint64_t generation = 1; generation <= 3; ++generation) {
                CAPTURE(serial, generation);
                rig.plan = Plan(Asset(generation == 2), generation, &factory, profile);
                REQUIRE(rig.voice->Publish(Request(), *rig.plan, rig.staging).Value().status == AudioCommandStagingStatus::Ok);
                REQUIRE(mixer->Publish(rig.plan, Identity(generation), rig.staging).status == AudioCommandStagingStatus::Ok);
                if (generation == 1)
                    REQUIRE(rig.staging.Submit({Scope, AudioStartVoiceCommand{handle}}).status == AudioCommandStagingStatus::Ok);
                REQUIRE(rig.staging.Pump(4).published == (generation == 1 ? 3 : 2));
                RenderBlocks(*backend, GraphBlocks);
                REQUIRE(rig.voice->Reconcile().applied);
                REQUIRE(mixer->Reconcile().generation == generation);
                const auto expected = std::sqrt(0.5F) * (generation == 2 ? 2.0F : 1.0F);
                REQUIRE(std::abs(port.firstSample - expected) < 2e-6F);
                REQUIRE(port.terminals == 0);
                REQUIRE(port.meterWindows == generation);  // One complete 100 ms window in each graph's lifetime.
            }
            REQUIRE(probe.destroyed.load() == 1);
            REQUIRE(rig.staging.Submit({Scope, AudioStopVoiceCommand{handle}}).status == AudioCommandStagingStatus::Ok);
            REQUIRE(rig.staging.Pump(1).published == 1);
            RenderBlocks(*backend, StopBlocks);
            REQUIRE(port.terminals == 1);
            REQUIRE(port.firstSample == 0.0F);
            REQUIRE(rig.staging.Close() == AudioCommandStagingStatus::Ok);
            REQUIRE(rig.staging.IsDrained());

            REQUIRE(backend->InjectDeviceLoss(Backend::DeviceLossCause::Disconnected).HasValue());
            std::array<Backend::Event, 4> events;
            REQUIRE(backend->DrainEvents(events) == 2);
            REQUIRE(std::get<Backend::DeviceLost>(events[1].fact).epoch == epoch);
            StopStereo(*backend, epoch);
            REQUIRE(backend->AdvanceCallback().HasError());
            REQUIRE(port.callbacks == BlocksPerEpoch + 2);  // Prime and quiesce surround the rendered blocks.
            rig.voice->Close();
            REQUIRE(rig.voice->CompleteShutdown(true));
            REQUIRE(rig.registry->State(handle).HasError());
            const auto terminal = rig.voice->TerminalSnapshot();
            REQUIRE(terminal.has_value());
            REQUIRE(terminal->voice == handle);
            REQUIRE(terminal->state == AudioVoiceState::Stopped);
            mixer->Close();
            REQUIRE(mixer->CompleteShutdown(Scope, true) == MixerRenderStatus::Quiesced);
        }

        /** @brief Recycle a failed worker slot, consume both ring fills and verify all provider and byte reservations retire. */
        void RunStreamCycle() {
            JobSystem jobs({.workerCount = 1});
            Streams::PackageFixture package;
            auto service = Streams::Service(jobs, package);
            package.decodeFailure = true;
            const auto failed = service->Admit(Streams::Request());
            REQUIRE(failed.HasValue());
            REQUIRE(Streams::PumpUntilFailure(*service, failed.Value()));
            REQUIRE(service->Retire(failed.Value()).HasValue());
            package.decodeFailure = false;
            const auto admitted = service->Admit(Streams::Request());
            REQUIRE(admitted.HasValue());
            const auto stream = admitted.Value();
            REQUIRE(service->Snapshot(failed.Value()).HasError());
            {
                auto acquired = service->RenderPort(stream);
                REQUIRE(acquired.HasValue());
                auto port = std::move(acquired).Value();
                Streams::CallbackBlock output;
                for (std::uint32_t fill = 0; fill < 2; ++fill) {
                    REQUIRE(Streams::PumpUntil(*service, stream, 4));
                    REQUIRE(output.Render(port, 4).availableFrames == 4);
                    REQUIRE(output.left.front() == static_cast<float>(fill * 4 + 1));
                }
            }
            REQUIRE(service->Snapshot(stream).Value().underrunFrames == 0);
            REQUIRE(service->Retire(stream).HasValue());
            REQUIRE(service->Snapshot().activeStreams == 0);
            REQUIRE(service->Snapshot().reservedBytes == 0);
            REQUIRE(service->Shutdown().HasValue());
            REQUIRE(package.opens.load() == 2);
            REQUIRE(package.releases.load() == package.opens.load());
        }

        TEST_CASE("Null backend allocations honor one-shot failure and recover on the next epoch", "[audio][headless][allocation]") {
            const auto failed = [] {
                AllocationProbe::ScopedFailure failNext;
                return Backend::CreateNullAudioBackend({Owner, 1, 1, 1});
            }();
            REQUIRE(failed.HasError());
            CHECK(failed.ErrorValue().code.Value() == Audio::AudioErrors::MemoryAllocationFailed.code.Value());

            const auto allocations = AllocationProbe::Count();
            const auto frees = AllocationProbe::FreeCount();
            {
                auto retry = Backend::CreateNullAudioBackend({Owner, 1, 2, 1});
                if (retry.HasError())
                    FAIL("Backend construction did not recover");
            }
            const auto requests = AllocationProbe::Count() - allocations;
            const auto releases = AllocationProbe::FreeCount() - frees;
            CHECK(requests != 0);
            CHECK(requests == releases);
        }

        TEST_CASE("Headless audio soak retires callbacks graphs voices and stream workers", "[audio][soak][headless]") {
            const auto duration = SoakSeconds();
            double initialCpu{}, lastCpu{};
            for (std::uint32_t second = 0; second < duration; ++second) {
                CAPTURE(second);
                const auto started = std::clock();
                RunEpoch(second * 2 + 1);
                RunStreamCycle();
                RunEpoch(second * 2 + 2);
                lastCpu = (static_cast<double>(std::clock()) - static_cast<double>(started)) / CLOCKS_PER_SEC;
                if (second == 0)
                    initialCpu = lastCpu;
            }
            // Report process CPU drift for longer opt-in runs without imposing a platform deadline.
            SUCCEED("Simulated seconds " << duration << ", first and last CPU seconds " << initialCpu << ", " << lastCpu);
        }
    }  // namespace
}  // namespace Horo::Tests::VoiceRenderFixture
