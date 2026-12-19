#include "AudioStreamingTestFixture.h"
#include "AudioVoiceRenderTestFixture.h"

#include <catch2/generators/catch_generators.hpp>

namespace Horo::Tests::VoiceRenderFixture {
    /** @brief Own the real stream's jobs/package/service in dependency order, sharing admission and detached cleanup assertions. */
    struct StreamRig final {
        JobSystem jobs{{.workerCount = 1}};
        Audio::StreamingTests::PackageFixture package;
        std::shared_ptr<AudioStreamingService> service{Audio::StreamingTests::Service(jobs, package)};
        AudioStreamHandle stream;

        explicit StreamRig(const bool seekable = false, AudioStreamRequest request = Audio::StreamingTests::Request()) {
            request.decoder.seekable = seekable;
            auto admitted = service->Admit(request);
            REQUIRE(admitted.HasValue());
            stream = admitted.Value();
        }

        /** @brief Match real stereo decoder facts; negative admission tests deliberately modify these owned values. */
        static AudioResamplerDescriptor Conversion() {
            auto conversion = Playback().plan.Descriptor();
            conversion.channels = 2;
            return conversion;
        }

        /** @brief Assert successful real preparation before exposing the retained owner. */
        std::unique_ptr<AudioVoiceRenderRuntime> Create() const {
            auto created = AudioVoiceRenderRuntime::CreateStream(Registry(), service, stream, Conversion(), CoefficientBytes, Descriptor());
            REQUIRE(created.HasValue());
            return std::move(created).Value();
        }

        /** @brief Dispatch the retained state through actual FIFO staging without a worker fill. */
        static void Publish(AudioVoiceRenderRuntime &runtime, const MixerRenderPlan &plan, AudioCommandStaging &staging) {
            REQUIRE(runtime.Publish(Request(), plan, staging).Value().status == AudioCommandStagingStatus::Ok);
            REQUIRE(runtime.Apply(ConsumePublished(staging)) == nullptr);
        }

        /** @brief Exercise the compact start command rather than bypassing lifecycle dispatch. */
        static void Start(AudioVoiceRenderRuntime &runtime, AudioCommandStaging &staging) {
            REQUIRE(staging.Submit({Scope, AudioStartVoiceCommand{runtime.Voice()}}).status == AudioCommandStagingStatus::Ok);
            REQUIRE(runtime.Apply(ConsumePublished(staging)) == nullptr);
        }

        /** @brief Exercise typed lifecycle requests through the same real transport. */
        static void Control(AudioVoiceRenderRuntime &runtime, AudioCommandStaging &staging, const AudioVoiceControl operation) {
            REQUIRE(staging.Submit({Scope, AudioVoiceControlRequest{runtime.Voice(), operation}}).status == AudioCommandStagingStatus::Ok);
            REQUIRE(runtime.Apply(ConsumePublished(staging)) == nullptr);
        }

        /** @brief Prepare a seekable logical voice through real publication and FIFO start, without worker PCM. */
        std::unique_ptr<AudioVoiceRenderRuntime> CreateVirtual(const MixerRenderPlan &plan, AudioCommandStaging &staging) const {
            auto runtime = Create();
            Publish(*runtime, plan, staging);
            Control(*runtime, staging, AudioVoiceControl::StartVirtual);
            return runtime;
        }

        /** @brief Start worker preparation after virtual time, then advance without pumping the real service. */
        std::unique_ptr<AudioVoiceRenderRuntime> CreateRealizing(const MixerRenderPlan &plan, AudioCommandStaging &staging,
                                                                 const std::uint32_t preparationFrames) const {
            auto runtime = CreateVirtual(plan, staging);
            REQUIRE(runtime->Render(1).error == nullptr);
            Control(*runtime, staging, AudioVoiceControl::Realize);
            REQUIRE(runtime->Render(preparationFrames).error == nullptr);
            return runtime;
        }

        /** @brief Admit one exclusive loop through the real typed FIFO before testing virtual execution. */
        std::unique_ptr<AudioVoiceRenderRuntime> CreateLoopingVirtual(const MixerRenderPlan &plan, AudioCommandStaging &staging) const {
            auto runtime = CreateVirtual(plan, staging);
            const AudioVoiceControlRequest loop{.voice = runtime->Voice(), .control = AudioVoiceControl::SetLoop, .loop = {true, 1, 4}};
            REQUIRE(staging.Submit({Scope, loop}).status == AudioCommandStagingStatus::Ok);
            REQUIRE(runtime->Apply(ConsumePublished(staging)) == nullptr);
            return runtime;
        }

        /** @brief Detach before retirement and verify whether this case actually acquired a provider source. */
        void Finish(AudioVoiceRenderRuntime &runtime, const std::uint32_t expectedOpens = 1) const {
            runtime.Close();
            REQUIRE(runtime.CompleteShutdown(true));
            REQUIRE(service->Retire(stream).HasValue());
            REQUIRE(service->Shutdown().HasValue());
            CHECK(package.opens.load() == expectedOpens);
            CHECK(package.releases.load() == expectedOpens);
        }
    };

    TEST_CASE("An interruption before route publication reports cancellation once without a mixer input",
              "[audio][voice_render][lifecycle][unrouted]") {
        const auto reset = GENERATE(false, true);
        const auto interrupt = [reset](AudioVoiceRenderRuntime &runtime, AudioCommandStaging &staging) {
            REQUIRE_FALSE(runtime.Render(1).terminal);
            const auto barrier = reset ? staging.StageReset() : staging.StageSceneUnload(Scope.scene);
            REQUIRE(barrier.status == AudioCommandStagingStatus::Ok);
            REQUIRE(runtime.Apply(ConsumePublished(staging)) == nullptr);
            CHECK_FALSE(runtime.Render(0).terminal);
            const auto allocations = AllocationProbe::Count();
            const auto first = runtime.Render(7);
            const auto next = runtime.Render(3);
            const auto after = AllocationProbe::Count();
            CHECK(after == allocations);
            CHECK(first.error == nullptr);
            CHECK(first.terminal);
            CHECK(first.input.samples.planes.empty());
            CHECK_FALSE(next.terminal);
            CHECK(next.input.samples.planes.empty());
            runtime.EndBlock();
        };
        SECTION("resident") {
            Rig rig;
            interrupt(*rig.voice, rig.staging);
            rig.voice->Close();
            REQUIRE(rig.voice->CompleteShutdown(true));
            REQUIRE(rig.voice->TerminalSnapshot().has_value());
            CHECK(rig.voice->TerminalSnapshot()->state == AudioVoiceState::Cancelled);
            CHECK_FALSE(rig.voice->Render(1).terminal);
        }
        SECTION("stream") {
            StreamRig rig;
            auto staging = Staging();
            auto runtime = rig.Create();
            interrupt(*runtime, staging);
            CHECK(rig.service->Retire(rig.stream).HasError());
            rig.Finish(*runtime, 0);
            REQUIRE(runtime->TerminalSnapshot().has_value());
            CHECK(runtime->TerminalSnapshot()->state == AudioVoiceState::Cancelled);
            CHECK_FALSE(runtime->Render(1).terminal);
        }
    }

    TEST_CASE("Live PCM uses an ordinary scene-bound voice with spatial routing", "[audio][voice_render][stream][live-pcm]") {
        JobSystem jobs({.workerCount = 1});
        auto created = AudioStreamingService::CreateLive(jobs);
        REQUIRE(created.HasValue());
        std::shared_ptr<AudioStreamingService> service{std::move(created).Value()};
        const auto format = Audio::StreamingTests::Request().decoder.outputFormat;
        const auto admitted = service->AdmitLivePcm({format, 8});
        REQUIRE(admitted.HasValue());
        const auto stream = admitted.Value();
        auto prepared =
            AudioVoiceRenderRuntime::CreateStream(Registry(), service, stream, StreamRig::Conversion(), CoefficientBytes, Descriptor());
        REQUIRE(prepared.HasValue());
        auto runtime = std::move(prepared).Value();
        auto plan = Plan(Asset());
        auto staging = Staging();
        auto request = Request();
        request.source.playback.spatialMode = AudioSpatialMode::ThreeD;
        request.source.motion.current.position = {2.0F, 0.0F, 0.0F};
        request.listener.emplace();
        request.listener->identity = {Scope.scene, 2, 1};
        REQUIRE(runtime->Publish(request, *plan, staging).Value().status == AudioCommandStagingStatus::Ok);
        REQUIRE(runtime->Apply(ConsumePublished(staging)) == nullptr);
        StreamRig::Start(*runtime, staging);
        const auto silent = runtime->Render(2);
        REQUIRE(silent.error == nullptr);
        CHECK(silent.input.samples.planes[0][0] == 0.0F);
        CHECK_FALSE(silent.terminal);

        std::array<AudioSample, 16> samples;
        samples.fill(1.0F);
        REQUIRE(service->SubmitLivePcm(stream, samples).HasValue());
        const auto spatial = runtime->Render(1);
        REQUIRE(spatial.error == nullptr);
        CHECK(spatial.input.samples.planes[1][0] > spatial.input.samples.planes[0][0]);
        CHECK(spatial.input.samples.planes[1][0] > 0.0F);
        CHECK(runtime->Cursor().frame > 0);
        const auto position = runtime->Cursor().frame;
        CHECK(service->Snapshot(stream).Value().bufferedFrames == 0);
        REQUIRE(service->RevokeLivePcm(stream));
        const auto revoked = runtime->Render(1);
        CHECK(revoked.terminal);
        CHECK(revoked.input.samples.planes[0][0] == 0.0F);
        CHECK(revoked.input.samples.planes[1][0] == 0.0F);
        CHECK(runtime->Cursor().frame == position);
        const auto retired = runtime->Render(1);
        CHECK_FALSE(retired.terminal);
        CHECK(retired.input.samples.planes[1][0] == 0.0F);
        runtime->Close();
        REQUIRE(runtime->CompleteShutdown(true));
        REQUIRE(service->Retire(stream).HasValue());
    }

    TEST_CASE("Active stream voice retains old media while replacement prepares or fails", "[audio][stream][reload]") {
        StreamRig rig;
        auto plan = Plan(Asset());
        auto staging = Staging();
        auto runtime = rig.Create();
        StreamRig::Publish(*runtime, *plan, staging);
        REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
        StreamRig::Start(*runtime, staging);
        auto next = std::make_shared<Audio::StreamingTests::PackageFixture>();
        SECTION("Rejected replacement never releases active voice storage") {
            next->openFailure = Audio::StreamingTests::OpenFailure::TypedFailure;
            const auto candidate =
                rig.service
                    ->StageReplacement(rig.stream, {BorrowedCallbackContext{next.get()}, &Audio::StreamingTests::Open, next},
                                       Audio::StreamingTests::Request())
                    .Value();
            REQUIRE(Audio::StreamingTests::PumpUntilFailure(*rig.service, candidate));
            CHECK(rig.service->CommitReplacement(rig.stream, candidate).HasError());
            REQUIRE(rig.service->Retire(candidate).HasValue());
        }
        SECTION("Successful replacement leaves the active voice on its retained generation") {
            const auto candidate =
                rig.service
                    ->StageReplacement(rig.stream, {BorrowedCallbackContext{next.get()}, &Audio::StreamingTests::Open, next},
                                       Audio::StreamingTests::Request())
                    .Value();
            REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, candidate, 4));
            REQUIRE(rig.service->CommitReplacement(rig.stream, candidate).HasValue());
            REQUIRE(rig.service->Retire(candidate).HasValue());
        }
        CHECK(rig.service->Retire(rig.stream).HasError());
        CHECK(rig.package.releases.load() == 0);
        const auto rendered = runtime->Render(1);
        REQUIRE(rendered.error == nullptr);
        CHECK(rendered.input.samples.planes[0][0] == 1.0F);
        CHECK(runtime->Cursor().frame == 1);
        rig.Finish(*runtime);
    }

    TEST_CASE("A stream returning to neutral pitch retains the actual ramp displacement", "[audio][stream][stream-rate]") {
        auto request = Audio::StreamingTests::Request();
        request.decoder.frameCount = 64;
        request.ringFrames = request.lookaheadFrames = 32;
        StreamRig rig{true, request};
        auto plan = Plan(Asset());
        auto staging = Staging();
        auto runtime = rig.Create();
        auto publication = Request();
        publication.source.playback.pitch = 2.0F;
        REQUIRE(runtime->Publish(publication, *plan, staging).Value().status == AudioCommandStagingStatus::Ok);
        REQUIRE(runtime->Apply(ConsumePublished(staging)) == nullptr);
        REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 16));
        StreamRig::Start(*runtime, staging);
        REQUIRE(runtime->Render(1).error == nullptr);
        REQUIRE(runtime->Cursor().frame == 2);
        runtime->EndBlock();
        (void)runtime->Reconcile();

        publication.source.playback.pitch = 1.0F;
        publication.spatial.smoothingFrames = 4;
        REQUIRE(runtime->Publish(publication, *plan, staging).Value().status == AudioCommandStagingStatus::Ok);
        REQUIRE(runtime->Apply(ConsumePublished(staging)) == nullptr);
        REQUIRE(runtime->Render(4).error == nullptr);
        // 2 + 1.75 + 1.5 + 1.25 + 1.0. The final target alone cannot reconstruct the ramp.
        CHECK(runtime->Cursor().frame == 7);
        CHECK(runtime->Cursor().fraction == 0.5);
        rig.Finish(*runtime);
    }

    TEST_CASE("A streamed loop edit resets the fractional rate clock at the decoder restart frame", "[audio][stream][stream-rate][loop]") {
        const auto logical = GENERATE(false, true);
        CAPTURE(logical);
        auto request = Audio::StreamingTests::Request();
        request.decoder.outputFormat.sampleRate = 24'000;
        StreamRig rig{true, request};
        auto plan = Plan(Asset());
        auto staging = Staging();
        auto conversion = StreamRig::Conversion();
        conversion.inputRate = request.decoder.outputFormat.sampleRate;
        auto prepared =
            AudioVoiceRenderRuntime::CreateStream(Registry(), rig.service, rig.stream, conversion, CoefficientBytes, Descriptor());
        REQUIRE(prepared.HasValue());
        auto runtime = std::move(prepared).Value();
        StreamRig::Publish(*runtime, *plan, staging);
        if (logical)
            StreamRig::Control(*runtime, staging, AudioVoiceControl::StartVirtual);
        else {
            REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
            StreamRig::Start(*runtime, staging);
        }
        REQUIRE(runtime->Render(3).error == nullptr);
        REQUIRE(runtime->Cursor().frame == 1);
        REQUIRE(runtime->Cursor().fraction == 0.5);

        const AudioVoiceControlRequest loop{.voice = runtime->Voice(), .control = AudioVoiceControl::SetLoop, .loop = {true, 1, 3}};
        REQUIRE(staging.Submit({Scope, loop}).status == AudioCommandStagingStatus::Ok);
        REQUIRE(runtime->Apply(ConsumePublished(staging)) == nullptr);
        CHECK(runtime->Cursor().frame == 1);
        CHECK(runtime->Cursor().fraction == 0.0);
        if (!logical)
            REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
        const auto first = runtime->Render(1);
        REQUIRE(first.error == nullptr);
        CHECK(first.input.samples.planes[0][0] == (logical ? 0.0F : 2.0F));
        CHECK(runtime->Cursor().frame == 1);
        CHECK(runtime->Cursor().fraction == 0.5);
        REQUIRE(runtime->Render(3).error == nullptr);
        CHECK(runtime->Cursor().frame == 1);
        CHECK(runtime->Cursor().fraction == 0.0);
        rig.Finish(*runtime, logical ? 0 : 1);
    }

    TEST_CASE("Realizing halfway through a streamed loop wrap preserves interpolation phase", "[audio][stream][stream-rate][loop]") {
        auto request = Audio::StreamingTests::Request();
        request.decoder.outputFormat.sampleRate = 24'000;
        StreamRig rig{true, request};
        auto plan = Plan(Asset());
        auto staging = Staging();
        auto conversion = StreamRig::Conversion();
        conversion.inputRate = request.decoder.outputFormat.sampleRate;
        auto runtime =
            AudioVoiceRenderRuntime::CreateStream(Registry(), rig.service, rig.stream, conversion, CoefficientBytes, Descriptor()).Value();
        StreamRig::Publish(*runtime, *plan, staging);
        StreamRig::Control(*runtime, staging, AudioVoiceControl::StartVirtual);
        const AudioVoiceControlRequest loop{.voice = runtime->Voice(), .control = AudioVoiceControl::SetLoop, .loop = {true, 1, 3}};
        REQUIRE(staging.Submit({Scope, loop}).status == AudioCommandStagingStatus::Ok);
        REQUIRE(runtime->Apply(ConsumePublished(staging)) == nullptr);
        const auto preparing = GENERATE(false, true);
        REQUIRE(runtime->Render(preparing ? 4 : 5).error == nullptr);
        StreamRig::Control(*runtime, staging, AudioVoiceControl::Realize);
        if (preparing)
            REQUIRE(runtime->Render(1).error == nullptr);
        REQUIRE(runtime->Cursor().frame == 2);
        REQUIRE(runtime->Cursor().fraction == 0.5);
        REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
        const auto first = runtime->Render(1);
        REQUIRE(first.error == nullptr);
        CHECK(first.input.samples.planes[0][0] == 2.5F);
        CHECK(runtime->Cursor().frame == 1);
        CHECK(runtime->Cursor().fraction == 0.0);
        const auto second = runtime->Render(1);
        REQUIRE(second.error == nullptr);
        CHECK(second.input.samples.planes[0][0] == 2.0F);
        rig.Finish(*runtime);
    }

    TEST_CASE("Stream voices agree on the ten millisecond boundary through virtual and physical execution",
              "[audio][virtualization][stream][stream-rate]") {
        const auto rate = GENERATE(32'000U, 44'100U, 48'000U);
        const auto block = GENERATE(7U, 16U);
        CAPTURE(rate, block);
        const auto frames = rate / 100;
        auto request = Audio::StreamingTests::Request();
        request.decoder.outputFormat.sampleRate = rate;
        request.decoder.frameCount = frames;
        request.ringFrames = request.lookaheadFrames = 512;
        StreamRig rig{true, request};
        auto plan = Plan(Asset());
        auto staging = Staging();
        auto conversion = StreamRig::Conversion();
        conversion.inputRate = rate;
        auto prepared =
            AudioVoiceRenderRuntime::CreateStream(Registry(), rig.service, rig.stream, conversion, CoefficientBytes, Descriptor());
        REQUIRE(prepared.HasValue());
        auto runtime = std::move(prepared).Value();
        StreamRig::Publish(*runtime, *plan, staging);
        StreamRig::Control(*runtime, staging, AudioVoiceControl::StartVirtual);

        // A 48 kHz mixer reaches 10 ms after 480 output frames. Observe the final frame separately.
        const auto prefix = [&] {
            for (auto remaining = 479U; remaining != 0;) {
                const auto count = std::min(block, remaining);
                const auto rendered = runtime->Render(count);
                REQUIRE(rendered.error == nullptr);
                REQUIRE_FALSE(rendered.terminal);
                remaining -= count;
            }
        };
        SECTION("virtual EOF needs no worker or extra output frame") {
            prefix();
            CHECK(runtime->Render(1).terminal);
            CHECK(runtime->Cursor().frame == frames);
            CHECK(runtime->Cursor().fraction == 0.0);
            CHECK_FALSE(runtime->Render(1).terminal);
            rig.Finish(*runtime, 0);
        }
        SECTION("realization seeks to the first sample after an exact virtual wrap") {
            const AudioVoiceControlRequest loop{.voice = runtime->Voice(),
                                                .control = AudioVoiceControl::SetLoop,
                                                .loop = {true, 0, frames}};
            REQUIRE(staging.Submit({Scope, loop}).status == AudioCommandStagingStatus::Ok);
            REQUIRE(runtime->Apply(ConsumePublished(staging)) == nullptr);
            prefix();
            CHECK_FALSE(runtime->Render(1).terminal);
            CHECK(runtime->Cursor().frame == 0);
            CHECK(runtime->Cursor().fraction == 0.0);
            StreamRig::Control(*runtime, staging, AudioVoiceControl::Realize);
            REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
            const auto first = runtime->Render(1);
            REQUIRE(first.error == nullptr);
            CHECK(first.input.samples.planes[0][0] == 1.0F);
            rig.Finish(*runtime);
        }
        SECTION("realized PCM reaches EOF with the same logical cursor") {
            StreamRig::Control(*runtime, staging, AudioVoiceControl::Realize);
            REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, frames));
            prefix();
            const auto last = runtime->Render(1);
            REQUIRE(last.error == nullptr);
            CHECK(last.input.samples.planes[0][0] > 0.0F);
            CHECK(runtime->Cursor().frame == frames);
            CHECK(runtime->Cursor().fraction == 0.0);
            CHECK(runtime->Render(1).terminal);
            CHECK_FALSE(runtime->Render(1).terminal);
            rig.Finish(*runtime);
        }
    }

    TEST_CASE("Realization supersedes a seek suspended before its worker fill", "[audio][virtualization][stream][gapless]") {
        for (const bool pendingEnd : {false, true}) {
            CAPTURE(pendingEnd);
            StreamRig rig{true};
            auto plan = Plan(Asset());
            auto staging = Staging();
            auto runtime = rig.Create();
            StreamRig::Publish(*runtime, *plan, staging);
            const auto apply = [&](const AudioVoiceControlRequest &request) {
                REQUIRE(staging.Submit({Scope, request}).status == AudioCommandStagingStatus::Ok);
                REQUIRE(runtime->Apply(ConsumePublished(staging)) == nullptr);
            };
            if (!pendingEnd)
                StreamRig::Start(*runtime, staging);
            apply({.voice = runtime->Voice(), .control = AudioVoiceControl::Seek, .seekFrame = pendingEnd ? 8U : 2U});
            StreamRig::Control(*runtime, staging, pendingEnd ? AudioVoiceControl::StartVirtual : AudioVoiceControl::Virtualize);
            // The same frame with different loop bounds also needs a fresh worker position.
            apply({.voice = runtime->Voice(), .control = AudioVoiceControl::SetLoop, .loop = {true, 2, 4}});
            StreamRig::Control(*runtime, staging, AudioVoiceControl::Realize);
            if (pendingEnd) {
                REQUIRE(Audio::StreamingTests::Until([&] {
                    rig.service->Pump();
                    return rig.service->Snapshot(rig.stream).Value().sourceEnded;
                }));
            } else {
                REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
            }
            const auto waiting = runtime->Render(1);
            REQUIRE(waiting.error == nullptr);
            CHECK_FALSE(waiting.terminal);
            CHECK(waiting.input.samples.planes[0][0] == 0.0F);
            CHECK(runtime->Cursor().frame == 3);
            REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
            const auto realized = runtime->Render(2);
            REQUIRE(realized.error == nullptr);
            CHECK_FALSE(realized.terminal);
            CHECK(realized.input.samples.planes[0][0] == 4.0F);
            CHECK(realized.input.samples.planes[0][1] == 3.0F);
            CHECK(runtime->Cursor().frame == 3);
            rig.Finish(*runtime);
        }
    }

    TEST_CASE("Virtual stream realization positions the worker at the logical cursor", "[audio][virtualization][stream]") {
        StreamRig rig{true};
        auto plan = Plan(Asset());
        auto staging = Staging();
        auto runtime = rig.CreateVirtual(*plan, staging);
        const auto silent = runtime->Render(3);
        REQUIRE(silent.error == nullptr);
        CHECK(runtime->Cursor().frame == 3);
        for (std::uint32_t pump = 0; pump < 8; ++pump)
            rig.service->Pump();
        CHECK(rig.package.opens.load() == 0);
        CHECK(rig.package.decodes.load() == 0);
        CHECK(silent.input.samples.planes[0][0] == 0.0F);
        StreamRig::Control(*runtime, staging, AudioVoiceControl::Realize);
        REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
        const auto physical = runtime->Render(1);
        REQUIRE(physical.error == nullptr);
        CHECK(physical.input.samples.planes[0][0] == 4.0F);
        CHECK(runtime->Cursor().frame == 4);
        StreamRig::Control(*runtime, staging, AudioVoiceControl::Virtualize);
        CHECK(runtime->Render(4).terminal);
        CHECK(runtime->Cursor().frame == 8);
        CHECK_FALSE(runtime->Render(1).terminal);
        rig.Finish(*runtime);
    }

    TEST_CASE("Stream lifecycle barriers cancel realization and preserve completed outcomes without releasing worker pins",
              "[audio][voice_render][stream][lifecycle][qualification]") {
        for (const bool reset : {false, true}) {
            for (const auto control : {AudioVoiceControl::StartVirtual, AudioVoiceControl::Stop, AudioVoiceControl::Cancel}) {
                CAPTURE(reset, control);
                StreamRig rig{true};
                auto plan = Plan(Asset());
                auto staging = Staging();
                auto runtime = rig.CreateVirtual(*plan, staging);
                REQUIRE(runtime->Render(2).error == nullptr);
                StreamRig::Control(*runtime, staging, AudioVoiceControl::Realize);
                if (control != AudioVoiceControl::StartVirtual)
                    StreamRig::Control(*runtime, staging, control);
                const auto cursor = runtime->Cursor();
                const auto barrier = reset ? staging.StageReset() : staging.StageSceneUnload(Scope.scene);
                REQUIRE(barrier.status == AudioCommandStagingStatus::Ok);
                REQUIRE(runtime->Apply(ConsumePublished(staging)) == nullptr);
                const auto ended = runtime->Render(16);
                REQUIRE(ended.error == nullptr);
                CHECK(ended.terminal);
                CHECK(runtime->Cursor().frame == cursor.frame);
                for (const auto *plane : ended.input.samples.planes)
                    CHECK(std::all_of(plane, plane + 16, [](const float sample) {
                        return sample == 0.0F;
                    }));
                CHECK_FALSE(runtime->Render(16).terminal);
                runtime->EndBlock();
                (void)runtime->Reconcile();
                CHECK(rig.service->Retire(rig.stream).HasError());
                runtime->Close();
                CHECK_FALSE(runtime->CompleteShutdown(false));
                CHECK_FALSE(runtime->TerminalSnapshot().has_value());
                rig.Finish(*runtime, 0);
                const auto terminal = runtime->TerminalSnapshot();
                REQUIRE(terminal.has_value());
                CHECK(terminal->state == (control == AudioVoiceControl::Stop ? AudioVoiceState::Stopped : AudioVoiceState::Cancelled));
            }
        }
    }

    TEST_CASE("Virtual stream advances during preparation and catches up without callback decode", "[audio][virtualization][stream]") {
        StreamRig rig{true};
        auto plan = Plan(Asset());
        auto staging = Staging();
        // No Pump: the accepted seek cannot have executed. Virtual time still advances.
        auto runtime = rig.CreateRealizing(*plan, staging, 2);
        CHECK(runtime->Cursor().frame == 3);
        CHECK(rig.package.decodes.load() == 0);
        REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
        REQUIRE(runtime->Render(1).error == nullptr);
        CHECK(runtime->Cursor().frame == 4);
        rig.Finish(*runtime);
    }

    TEST_CASE("Virtual realization retains preparation silence until all ring lag is discarded", "[audio][virtualization][stream]") {
        StreamRig rig{true};
        auto plan = Plan(Asset());
        auto staging = Staging();
        auto runtime = rig.CreateRealizing(*plan, staging, 5);
        REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
        const auto waiting = runtime->Render(1);
        REQUIRE(waiting.error == nullptr);
        CHECK(waiting.input.samples.planes[0][0] == 0.0F);
        CHECK(runtime->Cursor().frame == 7);
        REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 3));
        const auto realized = runtime->Render(1);
        REQUIRE(realized.error == nullptr);
        CHECK(realized.input.samples.planes[0][0] == 8.0F);
        CHECK(runtime->Cursor().frame == 8);
        rig.Finish(*runtime);
    }

    TEST_CASE("Virtual realization reseeks excessive lag before rendering current loop PCM", "[audio][virtualization][stream]") {
        StreamRig rig{true};
        auto plan = Plan(Asset());
        auto staging = Staging();
        auto runtime = rig.CreateLoopingVirtual(*plan, staging);
        StreamRig::Control(*runtime, staging, AudioVoiceControl::Realize);
        constexpr std::uint32_t BlockFrames = 16;  // The real fixture admits 16 output frames per call.
        for (std::uint32_t block = 0; block <= MaximumAudioCallbackFrames * 64U / BlockFrames; ++block)
            REQUIRE(runtime->Render(BlockFrames).error == nullptr);
        CHECK(rig.package.decodes.load() == 0);
        REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
        const auto reseeking = runtime->Render(1);
        REQUIRE(reseeking.error == nullptr);
        CHECK(reseeking.input.samples.planes[0][0] == 0.0F);
        const auto current = runtime->Cursor().frame;
        REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
        const auto realized = runtime->Render(1);
        REQUIRE(realized.error == nullptr);
        CHECK(realized.input.samples.planes[0][0] == static_cast<float>(current + 1));
        CHECK_FALSE(realized.terminal);
        rig.Finish(*runtime);
    }

    TEST_CASE("Nonseekable streams reject virtualization transactionally", "[audio][virtualization][stream]") {
        StreamRig rig;
        auto runtime = rig.Create();
        auto plan = Plan(Asset());
        auto staging = Staging();
        StreamRig::Publish(*runtime, *plan, staging);
        REQUIRE(staging.Submit({Scope, AudioVoiceControlRequest{runtime->Voice(), AudioVoiceControl::StartVirtual}}).status ==
                AudioCommandStagingStatus::Ok);
        CHECK(runtime->Apply(ConsumePublished(staging)) == &AudioErrors::OperationUnsupported);
        CHECK(runtime->Cursor().frame == 0);
        StreamRig::Start(*runtime, staging);
        rig.Finish(*runtime, 0);
    }

    TEST_CASE("Service stop before route publication cancels without waiting for a lifecycle barrier",
              "[audio][voice_render][stream][lifecycle][unrouted]") {
        const auto started = GENERATE(false, true);
        StreamRig rig;
        auto runtime = rig.Create();
        auto staging = Staging();
        if (started)
            StreamRig::Start(*runtime, staging);
        REQUIRE_FALSE(runtime->Render(1).terminal);
        REQUIRE(rig.service->Stop(rig.stream).HasValue());

        const auto allocations = AllocationProbe::Count();
        const auto frees = AllocationProbe::FreeCount();
        const auto stopped = runtime->Render(7);
        const auto next = runtime->Render(3);
        const auto allocationEnd = AllocationProbe::Count();
        const auto freeEnd = AllocationProbe::FreeCount();
        CHECK(allocationEnd == allocations);
        CHECK(freeEnd == frees);
        CHECK(stopped.error == nullptr);
        CHECK(stopped.terminal);
        CHECK(stopped.input.samples.planes.empty());
        CHECK_FALSE(next.terminal);
        CHECK(runtime->Cursor().frame == 0);
        runtime->EndBlock();

        const auto barrier = started ? staging.StageReset() : staging.StageSceneUnload(Scope.scene);
        REQUIRE(barrier.status == AudioCommandStagingStatus::Ok);
        REQUIRE(runtime->Apply(ConsumePublished(staging)) == nullptr);
        CHECK_FALSE(runtime->Render(1).terminal);
        runtime->EndBlock();
        CHECK(rig.service->Retire(rig.stream).HasError());
        rig.Finish(*runtime, 0);
        REQUIRE(runtime->TerminalSnapshot().has_value());
        CHECK(runtime->TerminalSnapshot()->state == AudioVoiceState::Cancelled);
    }

    TEST_CASE("Service stop cancels paused and buffered package voices before the lifecycle barrier",
              "[audio][voice_render][stream][lifecycle][qualification]") {
        for (const bool paused : {false, true}) {
            CAPTURE(paused);
            StreamRig rig;
            auto runtime = rig.Create();
            auto plan = Plan(Asset());
            auto staging = Staging();
            StreamRig::Publish(*runtime, *plan, staging);
            StreamRig::Start(*runtime, staging);
            REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
            const auto first = runtime->Render(1);
            REQUIRE(first.error == nullptr);
            REQUIRE(first.input.samples.planes[0][0] > 0.0F);
            runtime->EndBlock();
            REQUIRE(runtime->Reconcile().applied);
            if (paused)
                StreamRig::Control(*runtime, staging, AudioVoiceControl::Pause);
            const auto cursor = runtime->Cursor();
            REQUIRE(rig.service->Stop(rig.stream).HasValue());

            const auto allocations = AllocationProbe::Count();
            const auto frees = AllocationProbe::FreeCount();
            const auto stopped = runtime->Render(1);
            const auto allocationEnd = AllocationProbe::Count();
            const auto freeEnd = AllocationProbe::FreeCount();
            REQUIRE(stopped.error == nullptr);
            CHECK(stopped.terminal);
            CHECK(stopped.input.samples.planes[0][0] == 0.0F);
            CHECK(stopped.input.samples.planes[1][0] == 0.0F);
            CHECK(runtime->Cursor().frame == cursor.frame);
            CHECK(allocationEnd == allocations);
            CHECK(freeEnd == frees);
            runtime->EndBlock();

            const auto barrier = paused ? staging.StageReset() : staging.StageSceneUnload(Scope.scene);
            REQUIRE(barrier.status == AudioCommandStagingStatus::Ok);
            REQUIRE(runtime->Apply(ConsumePublished(staging)) == nullptr);
            CHECK_FALSE(runtime->Render(1).terminal);
            runtime->EndBlock();
            CHECK(rig.service->Retire(rig.stream).HasError());
            rig.Finish(*runtime);
            const auto terminal = runtime->TerminalSnapshot();
            REQUIRE(terminal.has_value());
            CHECK(terminal->terminalReason == AudioVoiceTerminalReason::Cancelled);
        }
    }

    TEST_CASE("Virtual stream observes service stop during pending realization exactly once", "[audio][virtualization][stream]") {
        StreamRig rig{true};
        auto plan = Plan(Asset());
        auto staging = Staging();
        auto runtime = rig.CreateVirtual(*plan, staging);
        REQUIRE(runtime->Render(2).error == nullptr);
        StreamRig::Control(*runtime, staging, AudioVoiceControl::Realize);
        REQUIRE(rig.service->Stop(rig.stream).HasValue());
        const auto allocations = AllocationProbe::Count();
        const auto frees = AllocationProbe::FreeCount();
        const auto stopped = runtime->Render(4);
        const auto repeated = runtime->Render(4);
        const auto allocationEnd = AllocationProbe::Count();
        const auto freeEnd = AllocationProbe::FreeCount();
        CHECK(stopped.terminal);
        CHECK_FALSE(repeated.terminal);
        CHECK(runtime->Cursor().frame == 2);
        CHECK(allocationEnd == allocations);
        CHECK(freeEnd == frees);
        rig.Finish(*runtime, 0);
    }

    TEST_CASE("Virtual stream loop phase realizes through worker wraps without source reopening", "[audio][virtualization][stream]") {
        StreamRig rig{true};
        auto plan = Plan(Asset());
        auto staging = Staging();
        auto runtime = rig.CreateLoopingVirtual(*plan, staging);
        REQUIRE(runtime->Render(13).error == nullptr);
        CHECK(runtime->Cursor().frame == 1);
        StreamRig::Control(*runtime, staging, AudioVoiceControl::Realize);
        for (std::uint32_t frame = 0; frame < 9; ++frame) {
            REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
            const auto rendered = runtime->Render(1);
            REQUIRE(rendered.error == nullptr);
            CHECK_FALSE(rendered.terminal);
            CHECK(rendered.input.samples.planes[0][0] == static_cast<float>(2 + frame % 3));
        }
        CHECK(runtime->Cursor().frame == 1);
        rig.Finish(*runtime);
    }

    TEST_CASE("Retained voice stream port prevents retirement until explicit detached cleanup", "[audio][voice_render][stream]") {
        StreamRig rig;
        auto runtime = rig.Create();
        CHECK(rig.service->Retire(rig.stream).HasError());
        CHECK(rig.service->Snapshot(rig.stream).HasValue());
        CHECK(rig.service->RenderPort(rig.stream).HasError());
        auto plan = Plan(Asset());
        auto staging = Staging();
        StreamRig::Publish(*runtime, *plan, staging);
        StreamRig::Start(*runtime, staging);
        REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
        // Buffered PCM does not prove worker callback destruction. Quiesce this test-owned
        // scheduler before process-wide counters; retain the actual port/ring for rendering.
        rig.jobs.Shutdown(ShutdownPolicy::Drain);
        const auto allocations = AllocationProbe::Count();
        const auto frees = AllocationProbe::FreeCount();
        const auto output = runtime->Render(2);
        runtime->EndBlock();
        const auto allocationEnd = AllocationProbe::Count();
        const auto freeEnd = AllocationProbe::FreeCount();
        REQUIRE(output.error == nullptr);
        CHECK(output.input.samples.planes[0][0] == 1.0F);
        CHECK(output.input.samples.planes[1][0] == 1.0F);
        CHECK(allocationEnd == allocations);
        CHECK(freeEnd == frees);
        REQUIRE(runtime->Reconcile().applied);
        runtime->Close();
        CHECK_FALSE(runtime->CompleteShutdown(false));
        CHECK(rig.service->Retire(rig.stream).HasError());
        rig.Finish(*runtime);
    }

    TEST_CASE("Stream render admission uses actual decoder facts rather than supplied rate metadata", "[audio][voice_render][stream]") {
        StreamRig rig;
        auto conversion = StreamRig::Conversion();
        conversion.inputRate = 24'000;
        CHECK(AudioVoiceRenderRuntime::CreateStream(Registry(), rig.service, rig.stream, conversion, 4096, Descriptor()).HasError());
        conversion.inputRate = 48'000;
        conversion.channels = 1;
        const auto channelFailure =
            AudioVoiceRenderRuntime::CreateStream(Registry(), rig.service, rig.stream, conversion, CoefficientBytes, Descriptor());
        REQUIRE(channelFailure.HasError());
        CHECK(channelFailure.ErrorValue().code.Value() == AudioErrors::ResamplerInvalid.code.Value());
        conversion.channels = 2;
        const auto insufficientCoefficients =
            AudioVoiceRenderRuntime::CreateStream(Registry(), rig.service, rig.stream, conversion, 4096, Descriptor());
        REQUIRE(insufficientCoefficients.HasError());
        CHECK(insufficientCoefficients.ErrorValue().code.Value() == AudioErrors::ResamplerBudgetExceeded.code.Value());
        auto insufficientState = Descriptor();
        insufficientState.maximumStateBytes = 1;
        const auto stateFailure =
            AudioVoiceRenderRuntime::CreateStream(Registry(), rig.service, rig.stream, conversion, CoefficientBytes, insufficientState);
        REQUIRE(stateFailure.HasError());
        CHECK(stateFailure.ErrorValue().code.Value() == AudioErrors::PlaybackRequestInvalid.code.Value());
        CHECK(rig.service->Retire(rig.stream).HasValue());  // A failed factory never acquires a lasting render-port pin.
        REQUIRE(rig.service->Shutdown().HasValue());
    }

    TEST_CASE("Short stream renders charge starvation only when the converter needs another source frame",
              "[audio][voice_render][stream][starvation]") {
        const auto stop = GENERATE(false, true);
        CAPTURE(stop);
        auto request = Audio::StreamingTests::Request();
        request.decoder.outputFormat.sampleRate = 24'000;
        if (stop)
            request.underrunPolicy = AudioStreamUnderrunPolicy::StopWithSilence;
        StreamRig rig{true, request};
        auto conversion = StreamRig::Conversion();
        conversion.inputRate = request.decoder.outputFormat.sampleRate;
        auto created =
            AudioVoiceRenderRuntime::CreateStream(Registry(), rig.service, rig.stream, conversion, CoefficientBytes, Descriptor());
        REQUIRE(created.HasValue());
        auto runtime = std::move(created).Value();
        auto plan = Plan(Asset());
        auto staging = Staging();
        StreamRig::Publish(*runtime, *plan, staging);
        REQUIRE(Audio::StreamingTests::PumpUntil(*rig.service, rig.stream, 4));
        StreamRig::Start(*runtime, staging);

        // A four-frame ring covers six output frames with linear lookahead, including the last interpolated sample.
        for (std::uint32_t i = 0; i < 6; ++i) {
            const auto rendered = runtime->Render(1);
            REQUIRE(rendered.error == nullptr);
            REQUIRE_FALSE(rendered.terminal);
            CHECK(rendered.input.samples.planes[0][0] == 1.0F + 0.5F * static_cast<float>(i));
        }
        const auto satisfied = rig.service->Snapshot(rig.stream).Value();
        CHECK(satisfied.underrunFrames == 0);
        CHECK(satisfied.underrunCallbacks == 0);
        const auto missing = runtime->Render(1);
        CHECK(missing.terminal == stop);
        const auto starved = rig.service->Snapshot(rig.stream).Value();
        CHECK(starved.underrunFrames == 1);
        CHECK(starved.underrunCallbacks == 1);
        CHECK(starved.stopped == stop);
        rig.Finish(*runtime);
    }

    TEST_CASE("Stream starvation renders bounded silence and callback cancellation leaves worker ownership on control",
              "[audio][voice_render][stream]") {
        StreamRig rig;
        auto runtime = rig.Create();
        auto plan = Plan(Asset());
        auto staging = Staging();
        StreamRig::Publish(*runtime, *plan, staging);
        StreamRig::Start(*runtime, staging);
        const auto empty = runtime->Render(16);  // No fill has been scheduled: deterministic starvation, not a timed sleep.
        REQUIRE(empty.error == nullptr);
        for (auto *plane : empty.input.samples.planes)
            CHECK(std::all_of(plane, plane + 16, [](const float sample) {
                return sample == 0.0F;
            }));
        REQUIRE(staging.StageSceneUnload(Scope.scene).status == AudioCommandStagingStatus::Ok);
        REQUIRE(runtime->Apply(ConsumePublished(staging)) == nullptr);
        runtime->EndBlock();
        (void)runtime->Reconcile();
        CHECK(rig.service->Retire(rig.stream).HasError());
        rig.Finish(*runtime, 0);  // No fill/open was scheduled; cancellation must not release an unacquired provider source.
    }

    TEST_CASE("Partitioned streamed voice keeps unconsumed PCM through pause and reaches exact end of source",
              "[audio][voice_render][stream]") {
        StreamRig rig;
        auto runtime = rig.Create();
        auto plan = Plan(Asset());
        auto staging = Staging();
        StreamRig::Publish(*runtime, *plan, staging);
        const auto control = [&runtime, &staging](const AudioVoiceControl operation) {
            StreamRig::Control(*runtime, staging, operation);
        };
        control(AudioVoiceControl::Start);
        bool terminal{};
        std::uint32_t actualFrames{};
        for (std::uint32_t block = 0; block < 16; ++block) {
            REQUIRE(Audio::StreamingTests::Until([&rig] {
                rig.service->Pump();
                const auto snapshot = rig.service->Snapshot(rig.stream);
                return snapshot.HasValue() && (snapshot.Value().bufferedFrames >= 4 || snapshot.Value().sourceEnded);
            }));
            const auto rendered = runtime->Render(1);
            REQUIRE(rendered.error == nullptr);
            if (const float sample = rendered.input.samples.planes[0][0]; sample != 0.0F) {
                ++actualFrames;
                CHECK(sample == static_cast<float>(actualFrames));
                CHECK(rendered.input.samples.planes[1][0] == sample);
            }
            terminal = rendered.terminal;
            runtime->EndBlock();
            (void)runtime->Reconcile();
            if (block == 0) {
                control(AudioVoiceControl::Pause);
                const auto paused = runtime->Render(1);
                REQUIRE(paused.error == nullptr);
                CHECK(paused.input.samples.planes[0][0] == 0.0F);
                CHECK(paused.input.samples.planes[1][0] == 0.0F);
                control(AudioVoiceControl::Resume);
            }
            if (terminal)
                break;
        }
        CHECK(actualFrames == 8);
        CHECK(terminal);
        CHECK(runtime->Render(1).input.samples.planes[0][0] == 0.0F);
        REQUIRE(staging.StageSceneUnload(Scope.scene).status == AudioCommandStagingStatus::Ok);
        REQUIRE(runtime->Apply(ConsumePublished(staging)) == nullptr);
        CHECK_FALSE(runtime->Render(1).terminal);
        rig.Finish(*runtime);
    }
}  // namespace Horo::Tests::VoiceRenderFixture
