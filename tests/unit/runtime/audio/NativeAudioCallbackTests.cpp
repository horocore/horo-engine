#include "AllocationProbe.h"
#include "Horo/Audio/AudioStreamingService.h"
#include "Horo/Audio/Internal/AudioCaptureMonitor.h"
#include "Horo/Audio/Internal/NativeAudioBackend.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <utility>

namespace Horo::Audio::Backend {
    namespace {
        constexpr std::uint64_t Domain = 600;

        /** @brief A deterministic interleaved device with caller-selected native request sizes. */
        struct VariablePeriodDriver final : NativeAudioDriver {
            AudioBackendKind kind{AudioBackendKind::PipeWire};
            std::optional<AudioDeviceEpoch> loss;
            unsigned stopPolls{};
            bool deferRetirement{};
            AudioDeviceId device;
            std::uint64_t revision{1};
            NativeAudioRenderPort port;
            ResourceDisposition resources{ResourceDisposition::Closed};

            AudioBackendKind Kind() const noexcept override {
                return kind;
            }

            ResourceDisposition Resources() const noexcept override {
                return resources;
            }

            bool HasUndrainedRequiredFacts() const noexcept override {
                return loss.has_value();
            }

            Result<AudioBackendProbe> Probe() override {
                return Result<AudioBackendProbe>::Failure(MakeError(AudioErrors::OperationUnsupported));
            }

            Result<AudioDeviceSnapshot> Enumerate() override {
                AudioDeviceSnapshot snapshot{.owner = device.owner, .backend = Kind(), .revision = revision};
                snapshot.defaults.multimedia = device;
                snapshot.devices.push_back({device, "Test output", AudioDeviceClass::Virtual});
                return Result<AudioDeviceSnapshot>::Success(std::move(snapshot));
            }

            Result<Opened> Open(const Backend::Open &request) override {
                auto format = NegotiateNativeFloatOutput(request, request.format.preferred, revision, 256);
                if (format.HasError())
                    return Result<Opened>::Failure(format.ErrorValue());
                resources = ResourceDisposition::CallbackDetached;
                return Result<Opened>::Success({std::move(format).Value(), {.epoch = request.plannedEpoch, .capturedAt = {Domain, 1}}});
            }

            Result<void> Start(NativeAudioRenderPort render) override {
                port = render;
                resources = ResourceDisposition::Retained;
                return Result<void>::Success();
            }

            NativeRetirementResult Stop(AudioMonotonicTimestamp) override {
                ++stopPolls;
                if (std::exchange(deferRetirement, false))
                    return NativeRetirementResult::Success(NativeRetirementProgress::Pending);
                port = {};
                resources = ResourceDisposition::CallbackDetached;
                return NativeRetirementResult::Success(NativeRetirementProgress::Complete);
            }

            NativeRetirementResult Close() override {
                if (std::exchange(deferRetirement, false))
                    return NativeRetirementResult::Success(NativeRetirementProgress::Pending);
                resources = ResourceDisposition::Closed;
                return NativeRetirementResult::Success(NativeRetirementProgress::Complete);
            }

            std::size_t DrainEvents(std::span<Event> output) noexcept override {
                if (!loss || output.empty())
                    return 0;
                output.front() = {device.owner, DeviceLost{*loss, DeviceLossCause::ServiceRestart}};
                loss.reset();
                return 1;
            }

            /** @brief Invoke the real native interleave adapter between guard samples. */
            void RequestFrames(std::span<float> output, std::uint32_t frames) const {
                const auto before = Tests::AllocationProbe::Count();
                const auto frees = Tests::AllocationProbe::FreeCount();
                port.process(port.context, output, frames);
                const auto allocations = Tests::AllocationProbe::Count() - before;
                const auto released = Tests::AllocationProbe::FreeCount() - frees;
                REQUIRE(allocations == 0);
                REQUIRE(released == 0);
            }
        };

        /** @brief Drive a normal callback acknowledgement or verify a delayed native retirement poll. */
        template <class Expected>
        void FinishNative(NativeAudioBackend &backend, const Request &request, const VariablePeriodDriver &driver) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            const auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline.time_since_epoch()).count();
            auto id = backend.Begin(request, {Domain, static_cast<std::uint64_t>(nanos)});
            REQUIRE(id.HasValue());
            const bool pending = driver.deferRetirement;
            REQUIRE(backend.AdvanceControl().HasValue());
            if (pending) {
                const auto poll = backend.Poll(id.Value());
                REQUIRE(poll.HasValue());
                REQUIRE_FALSE(poll.Value().has_value());
                std::array<Event, 4> events{};
                CHECK(backend.DrainEvents(events) == 0);
                if constexpr (std::is_same_v<Expected, Quiesced>) {
                    CHECK(driver.Resources() == ResourceDisposition::Retained);
                    CHECK(driver.port.process != nullptr);
                } else {
                    CHECK(driver.Resources() == ResourceDisposition::CallbackDetached);
                }
                REQUIRE(backend.AdvanceControl().HasValue());
            } else if constexpr (std::is_same_v<Expected, Quiesced>) {
                std::array<float, 1024> output{};
                driver.RequestFrames(output, 512);
                REQUIRE(backend.AdvanceControl().HasValue());
            }
            auto completed = backend.Poll(id.Value());
            REQUIRE(completed.HasValue());
            REQUIRE(completed.Value().has_value());
            REQUIRE(std::holds_alternative<Expected>(completed.Value()->outcome));
            REQUIRE(backend.AcknowledgeCompletion(id.Value()).HasValue());
        }

        /** @brief Distinguishable interleaved left/right clamp values expose retained samples after a fault. */
        RenderResult RenderBoundary(void *context, const RenderInvocation &invocation) noexcept {
            if (invocation.phase == RenderPhase::Priming)
                return {RenderDisposition::Ready, AudioCallbackFaultCode::None};
            if (invocation.phase == RenderPhase::Quiescing)
                return {RenderDisposition::Quiesced, AudioCallbackFaultCode::None};
            ++*static_cast<unsigned *>(context);
            std::fill_n(invocation.output.planes[0], invocation.output.validFrames, 2.0F);
            std::fill_n(invocation.output.planes[1], invocation.output.validFrames, -2.0F);
            return {RenderDisposition::Rendered, AudioCallbackFaultCode::None};
        }

        /** @brief Simulate a service restart without a final native callback. */
        void RetireLostDevice(NativeAudioBackend &backend, VariablePeriodDriver &device, AudioDeviceEpoch epoch) {
            std::array<Event, 4> events{};
            device.loss = epoch;
            REQUIRE(backend.DrainEvents(events) == 1);
            REQUIRE(std::holds_alternative<DeviceLost>(events.front().fact));
            device.deferRetirement = true;
            FinishNative<Quiesced>(backend, Quiesce{epoch}, device);
            CHECK(device.port.process == nullptr);
            REQUIRE(backend.DrainEvents(events) == 1);
            const auto *callback = std::get_if<AudioCallbackEvent>(&events.front().fact);
            REQUIRE(callback);
            CHECK(callback->epoch == epoch);
            CHECK(std::holds_alternative<AudioCallbackQuiesced>(callback->fact));
            FinishNative<Stopped>(backend, Stop{epoch}, device);
            CHECK(device.stopPolls == 2);
            device.deferRetirement = true;
            FinishNative<Closed>(backend, Close{}, device);
            CHECK(device.Resources() == ResourceDisposition::Closed);
        }
    }  // namespace

    TEST_CASE("Headless native peers wait for loss retirement before rendering a fresh epoch", "[audio][native][recovery]") {
        const auto owner = AudioRuntimeId::Create(Domain).Value();
        const AudioDeviceFormatRequest format{.device = AudioDefaultDeviceRole::Multimedia,
                                              .preferred = {48'000, MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo)},
                                              .period = {64, 256, 2048}};
        for (auto kind : {AudioBackendKind::WASAPI, AudioBackendKind::CoreAudio, AudioBackendKind::PipeWire}) {
            CAPTURE(kind);
            auto driver = std::make_unique<VariablePeriodDriver>();
            auto &device = *driver;
            device.kind = kind;
            device.device = {owner, 1, 1};
            unsigned renders{};
            auto backend = CreateNativeAudioBackend({owner, Domain}, std::move(driver)).Value();
            FinishNative<AudioDeviceSnapshot>(*backend, Enumerate{}, device);
            for (unsigned cycle : {1U, 2U}) {
                const AudioDeviceEpoch epoch{device.device, cycle, cycle};
                FinishNative<Opened>(*backend, Open{epoch, format}, device);
                FinishNative<Started>(*backend, Start{epoch, {&renders, RenderBoundary}}, device);
                std::array<float, 512> output{};
                device.RequestFrames(output, 256);
                REQUIRE(backend->CommitRendering(epoch).HasValue());
                device.RequestFrames(output, 256);
                CHECK(renders == cycle);
                CHECK(output.front() == 1.0F);
                std::array<Event, 4> events{};
                REQUIRE(backend->DrainEvents(events) == 1);
                if (cycle == 1)
                    RetireLostDevice(*backend, device, epoch);
                else {
                    FinishNative<Quiesced>(*backend, Quiesce{epoch}, device);
                    FinishNative<Stopped>(*backend, Stop{epoch}, device);
                    FinishNative<Closed>(*backend, Close{}, device);
                }
            }
        }
    }

    TEST_CASE("Native output discards buffered PCM when a malformed period faults between render blocks", "[audio][native][period]") {
        const auto owner = AudioRuntimeId::Create(Domain).Value();
        const AudioDeviceEpoch epoch{{owner, 1, 1}, 1, 1};
        auto driver = std::make_unique<VariablePeriodDriver>();
        auto &device = *driver;
        device.device = epoch.device;
        auto backend = CreateNativeAudioBackend({owner, Domain}, std::move(driver)).Value();
        FinishNative<AudioDeviceSnapshot>(*backend, Enumerate{}, device);
        const AudioDeviceFormatRequest format{.device = AudioDefaultDeviceRole::Multimedia,
                                              .preferred = {48'000, MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo)},
                                              .period = {64, 256, 2048}};
        FinishNative<Opened>(*backend, Open{epoch, format}, device);
        unsigned renders{};
        FinishNative<Started>(*backend, Start{epoch, {&renders, RenderBoundary}}, device);
        std::array<float, 130> samples{};
        samples.front() = samples.back() = 9;
        auto output = std::span(samples).subspan(1, 128);
        device.RequestFrames(output, 64);
        REQUIRE(backend->CommitRendering(epoch).HasValue());
        device.RequestFrames(output, 64);
        REQUIRE(output.front() == 1);
        REQUIRE(output.back() == -1);
        REQUIRE(renders == 1);

        // A short plane cannot contain the advertised 64 stereo frames.
        device.RequestFrames(output.first(127), 64);
        CHECK(std::ranges::all_of(output.first(127), [](float value) {
            return value == 0;
        }));
        CHECK(output.back() == -1);
        std::array<Event, 8> events{};
        const auto count = backend->DrainEvents(events);
        CHECK(std::ranges::count_if(std::span(events).first(count), [&](const Event &event) {
            const auto *callback = std::get_if<AudioCallbackEvent>(&event.fact);
            return callback && callback->epoch == epoch && std::holds_alternative<AudioCallbackFault>(callback->fact);
        }) == 1);
        for (int i = 0; i < 5; ++i) {
            device.RequestFrames(output, 64);
            CHECK(std::ranges::all_of(output, [](float value) {
                return value == 0;
            }));
        }
        CHECK(renders == 1);
        CHECK(samples.front() == 9);
        CHECK(samples.back() == 9);
        FinishNative<Quiesced>(*backend, Quiesce{epoch}, device);
        FinishNative<Stopped>(*backend, Stop{epoch}, device);
        FinishNative<Closed>(*backend, Close{}, device);
    }

    namespace {
        constexpr std::uint32_t Period = 256;
        constexpr std::uint32_t Rate = 48'000;
        constexpr std::uint32_t MinuteBlocks = Rate * 60 / Period;
        using StereoBlock = std::array<float, 2 * Period>;

        /** @brief The program signal must continue even when the private monitor has been revoked. */
        struct MonitorMix final {
            std::optional<AudioStreamRenderPort> port;
            AudioStreamRenderResult last;

            static RenderResult Render(void *context, const RenderInvocation &invocation) noexcept {
                if (invocation.phase == RenderPhase::Priming)
                    return {RenderDisposition::Ready, AudioCallbackFaultCode::None};
                if (invocation.phase == RenderPhase::Quiescing)
                    return {RenderDisposition::Quiesced, AudioCallbackFaultCode::None};
                auto &mix = *static_cast<MonitorMix *>(context);
                const auto &output = invocation.output;
                if (mix.port)
                    mix.last = mix.port->Render(output.planes, output.validFrames);
                for (auto *plane : output.planes)
                    for (std::size_t i = 0; i < output.validFrames; ++i)
                        plane[i] += 0.125F;
                return {RenderDisposition::Rendered, AudioCallbackFaultCode::None};
            }
        };

        /** @brief Carry a complete synthetic capture through the real bounded monitor and live PCM handoff. */
        struct MonitorCapture final {
            AudioCaptureBufferDescriptor descriptor;
            AudioCaptureBuffer buffer;
            AudioCaptureMonitorRoute route;
            StereoBlock input{}, scratch{};
            AudioCapturedBlock block;
            std::uint64_t nextFrame{};

            MonitorCapture(AudioCaptureDeviceId device, std::uint64_t generation, const AudioDeviceEpoch &epoch)
                : descriptor{device, generation, Domain, {Rate, MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo)}, 4, Period, 16384},
                  buffer(AudioCaptureBuffer::Create(descriptor).Value()), route{device,
                                                                                generation,
                                                                                epoch,
                                                                                {device.owner, 1, 1},
                                                                                Domain,
                                                                                40'000'000,
                                                                                0.5F,
                                                                                AudioMonitorIsolation::PrivateListening,
                                                                                AudioEchoReferenceTap::ProgramBeforeMonitor} {
                REQUIRE(AdmitAudioCaptureMonitor(route, descriptor, epoch).HasValue());
            }

            AudioMonotonicTimestamp Time() const {
                return {Domain, descriptor.generation * 100'000'000'000ULL + nextFrame * 1'000'000'000ULL / Rate};
            }

            AudioCaptureWrite Produce() {
                const auto phase = static_cast<float>(1 + (nextFrame / Period) % 8) / 16.0F;
                input.fill(descriptor.generation % 2 == 0 ? -phase : phase);
                const auto result = buffer.TryWrite(Time(), nextFrame, Period, input);
                nextFrame += Period;
                return result;
            }

            void StallAndExpire() {
                for (int i = 0; i < 16; ++i)
                    REQUIRE(Produce() == (i < 4 ? AudioCaptureWrite::Accepted : AudioCaptureWrite::Full));
                const auto overflow = buffer.ObserveOverflow();
                REQUIRE(overflow.latestDrop);
                CHECK(overflow.droppedFrames == 12 * Period);
                CHECK(overflow.latestDrop->firstFrame == 15 * Period);
                CHECK(overflow.latestDrop->droppedFramesBefore + overflow.latestDrop->frames == overflow.droppedFrames);
                for (int i = 0; i < 4; ++i) {
                    scratch.fill(1);
                    REQUIRE(ReadAudioMonitorBlock(buffer, route, Time(), block, scratch) == AudioMonitorRead::Expired);
                    CHECK(std::ranges::all_of(scratch, [](float sample) {
                        return sample == 0;
                    }));
                }
                CHECK(block.sequence == 0);
            }

            bool Forward(AudioStreamingService &service, AudioStreamHandle handle) {
                const auto start = Time();
                return Produce() == AudioCaptureWrite::Accepted &&
                       ReadAudioMonitorBlock(buffer, route, Time(), block, scratch) == AudioMonitorRead::Copied &&
                       block.start.nanoseconds == start.nanoseconds && block.firstFrame + Period == nextFrame &&
                       block.sequence == nextFrame / Period && block.droppedFramesBefore == 12 * Period &&
                       block.missingSourceFramesBefore == 0 && service.SubmitLivePcm(handle, scratch).HasValue();
            }
        };

        /** @brief Check the entire simulated minute without test-framework work inside the measured loop. */
        void Sustain(MonitorCapture &capture, AudioStreamingService &service, AudioStreamHandle handle,
                     const VariablePeriodDriver &device) {
            StereoBlock output{};
            const auto before = Tests::AllocationProbe::Count();
            const auto frees = Tests::AllocationProbe::FreeCount();
            std::uint32_t completed = 0;
            for (; completed < MinuteBlocks; ++completed) {
                if (!capture.Forward(service, handle))
                    break;
                const auto expected = 0.125F + capture.input.front() * capture.route.gain;
                device.port.process(device.port.context, output, Period);
                if (!std::ranges::all_of(output, [expected](float value) {
                    return value == expected;
                }))
                    break;
            }
            const auto allocated = Tests::AllocationProbe::Count() - before;
            const auto released = Tests::AllocationProbe::FreeCount() - frees;
            REQUIRE(completed == MinuteBlocks);
            CHECK(allocated == 0);
            CHECK(released == 0);
            CHECK(capture.buffer.DroppedFrames() == 12 * Period);
            CHECK(service.Snapshot(handle).Value().bufferedFrames == 0);
        }

        /** @brief Check observed input transitions independently of the output driver's discovery catalog. */
        void LoseInput(AudioCaptureDeviceSnapshot &catalog, bool disconnect) {
            auto next = catalog;
            ++next.revision;
            if (disconnect) {
                next.devices.clear();
                next.defaults = {};
            } else {
                next.permission = AudioCapturePermission::Denied;
            }
            const auto delta = AudioCaptureDiscovery::Between(catalog, next);
            REQUIRE(delta.HasValue());
            if (disconnect) {
                REQUIRE(delta.Value().changes.size() == 1);
                CHECK(delta.Value().changes[0].kind == AudioCaptureDeviceChangeKind::Removed);
                CHECK(ResolveAudioCaptureDevice(next, catalog.devices.front().id).status == AudioDeviceResolutionStatus::Unavailable);
            } else {
                REQUIRE(delta.Value().permissionChange);
                CHECK(delta.Value().permissionChange->current == AudioCapturePermission::Denied);
                CHECK(delta.Value().changes.empty());
            }
            catalog = std::move(next);
        }
    }  // namespace

    TEST_CASE("Long synthetic capture retires private monitoring across permission loss, disconnect and output reset",
              "[audio][capture][qualification]") {
        const auto owner = AudioRuntimeId::Create(Domain).Value();
        const AudioDeviceFormatRequest format{.device = AudioDefaultDeviceRole::Multimedia,
                                              .preferred = {Rate, MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo)},
                                              .period = {64, Period, 2048}};
        AudioCaptureDeviceId input{owner, 7, 1};
        AudioCaptureDeviceSnapshot catalog{.owner = owner, .backend = AudioBackendKind::PipeWire, .revision = 1};
        JobSystem jobs({.workerCount = 1});
        auto service = AudioStreamingService::CreateLive(jobs).Value();
        auto driver = std::make_unique<VariablePeriodDriver>();
        auto &device = *driver;
        MonitorMix mix;
        auto backend = CreateNativeAudioBackend({owner, Domain}, std::move(driver)).Value();
        std::optional<AudioCaptureMonitorRoute> previous;
        std::array<Event, 8> events{};
        StereoBlock output{};
        for (std::uint32_t cycle = 1; cycle <= 4; ++cycle) {
            CAPTURE(cycle);
            const AudioDeviceEpoch epoch{{owner, cycle, 1}, cycle, cycle};
            device.device = epoch.device;
            device.revision = cycle;
            FinishNative<AudioDeviceSnapshot>(*backend, Enumerate{}, device);
            if (previous) {
                REQUIRE(backend->DrainEvents(events) == 1);
                REQUIRE(std::holds_alternative<DefaultChanged>(events[0].fact));
                CHECK(std::get<DefaultChanged>(events[0].fact).device == epoch.device);
            }
            FinishNative<Opened>(*backend, Open{epoch, format}, device);
            FinishNative<Started>(*backend, Start{epoch, {&mix, MonitorMix::Render}}, device);
            device.RequestFrames(output, Period);
            REQUIRE(backend->CommitRendering(epoch).HasValue());
            device.RequestFrames(output, Period);
            REQUIRE(std::ranges::all_of(output, [](float sample) {
                return sample == 0.125F;
            }));
            std::optional<AudioStreamHandle> retiring;
            if (cycle <= 3) {
                if (cycle == 3)
                    ++input.generation;
                auto next = catalog;
                ++next.revision;
                next.permission = AudioCapturePermission::Granted;
                next.devices = {{input, "Synthetic input", AudioDeviceClass::Virtual}};
                next.defaults.communications = input;
                const auto delta = AudioCaptureDiscovery::Between(catalog, next);
                REQUIRE(delta.HasValue());
                if (cycle == 2) {
                    REQUIRE(delta.Value().permissionChange);
                    CHECK(delta.Value().permissionChange->previous == AudioCapturePermission::Denied);
                    CHECK(delta.Value().permissionChange->current == AudioCapturePermission::Granted);
                }
                if (cycle == 3) {
                    REQUIRE(delta.Value().changes.size() == 1);
                    REQUIRE(delta.Value().changes[0].kind == AudioCaptureDeviceChangeKind::Added);
                    CHECK(ResolveAudioCaptureDevice(next, previous->input).status == AudioDeviceResolutionStatus::Unavailable);
                }
                catalog = std::move(next);
                REQUIRE(ResolveAudioCaptureDevice(catalog, AudioDefaultDeviceRole::Communications).device == input);
                MonitorCapture capture(input, cycle, epoch);
                if (previous)
                    CHECK(AdmitAudioCaptureMonitor(*previous, capture.descriptor, epoch).HasError());
                previous = capture.route;
                const auto handle = service->AdmitLivePcm({format.preferred, 2 * Period}).Value();
                mix.port.emplace(service->RetainedRenderPort(handle).Value());
                capture.StallAndExpire();
                Sustain(capture, *service, handle, device);
                REQUIRE(capture.Forward(*service, handle));
                REQUIRE(capture.Produce() == AudioCaptureWrite::Accepted);
                if (cycle <= 2)
                    LoseInput(catalog, cycle == 2);
                else {
                    auto replacement = epoch;
                    ++replacement.callbackEpoch;
                    CHECK(AdmitAudioCaptureMonitor(capture.route, capture.descriptor, replacement).HasError());
                }
                // Synthetic host reconciliation closes both queues before detaching the previous output.
                capture.buffer.Cancel();
                REQUIRE(service->RevokeLivePcm(handle));
                CHECK(capture.Produce() == AudioCaptureWrite::Cancelled);
                CHECK(ReadAudioMonitorBlock(capture.buffer, capture.route, capture.Time(), capture.block, capture.scratch) ==
                      AudioMonitorRead::Cancelled);
                CHECK(service->Retire(handle).HasError());
                device.RequestFrames(output, Period);
                CHECK(mix.last.stopped);
                CHECK(std::ranges::all_of(output, [](float sample) {
                    return sample == 0.125F;
                }));
                retiring = handle;
            }
            FinishNative<Quiesced>(*backend, Quiesce{epoch}, device);
            FinishNative<Stopped>(*backend, Stop{epoch}, device);
            if (retiring) {
                mix.port.reset();
                REQUIRE(service->Retire(*retiring).HasValue());
                CHECK(service->SubmitLivePcm(*retiring, output).HasError());
                CHECK(service->Snapshot().reservedBytes == 0);
            }
            FinishNative<Closed>(*backend, Close{}, device);
            REQUIRE(backend->DrainEvents(events) == 2);
            for (const auto &event : std::span(events).first(2)) {
                const auto *callback = std::get_if<AudioCallbackEvent>(&event.fact);
                REQUIRE(callback);
                CHECK(callback->epoch == epoch);
                CHECK_FALSE(std::holds_alternative<AudioCallbackFault>(callback->fact));
            }
        }
        REQUIRE(service->Shutdown().HasValue());
    }
}  // namespace Horo::Audio::Backend
