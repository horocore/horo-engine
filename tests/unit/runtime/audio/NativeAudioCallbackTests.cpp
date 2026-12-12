#include "AllocationProbe.h"
#include "Horo/Audio/Internal/NativeAudioBackend.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>

namespace Horo::Audio::Backend {
    namespace {
        constexpr std::uint64_t Domain = 600;

        /** @brief A deterministic PipeWire-style interleaved device with caller-selected native request sizes. */
        struct VariablePeriodDriver final : NativeAudioDriver {
            AudioDeviceId device;
            NativeAudioRenderPort port;
            ResourceDisposition resources{ResourceDisposition::Closed};

            AudioBackendKind Kind() const noexcept override { return AudioBackendKind::PipeWire; }
            ResourceDisposition Resources() const noexcept override { return resources; }
            bool HasUndrainedRequiredFacts() const noexcept override { return false; }
            Result<AudioBackendProbe> Probe() override {
                return Result<AudioBackendProbe>::Failure(MakeError(AudioErrors::OperationUnsupported));
            }
            Result<AudioDeviceSnapshot> Enumerate() override {
                AudioDeviceSnapshot snapshot{.owner = device.owner, .backend = Kind(), .revision = 1};
                snapshot.defaults.multimedia = device;
                snapshot.devices.push_back({device, "Test output", AudioDeviceClass::Virtual});
                return Result<AudioDeviceSnapshot>::Success(std::move(snapshot));
            }
            Result<Opened> Open(const Backend::Open &request) override {
                auto format = NegotiateNativeFloatOutput(request, request.format.preferred, 1, 256);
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
                port = {};
                resources = ResourceDisposition::CallbackDetached;
                return NativeRetirementResult::Success(NativeRetirementProgress::Complete);
            }
            NativeRetirementResult Close() override {
                resources = ResourceDisposition::Closed;
                return NativeRetirementResult::Success(NativeRetirementProgress::Complete);
            }
            std::size_t DrainEvents(std::span<Event>) noexcept override { return 0; }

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

        /** @brief Complete synchronous operations and drive the one asynchronous quiescence block. */
        template <class Expected>
        void FinishNative(NativeAudioBackend &backend, const Request &request, const VariablePeriodDriver &driver) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            const auto nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(deadline.time_since_epoch()).count();
            auto id = backend.Begin(request, {Domain, static_cast<std::uint64_t>(nanos)});
            REQUIRE(id.HasValue());
            REQUIRE(backend.AdvanceControl().HasValue());
            if constexpr (std::is_same_v<Expected, Quiesced>) {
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
    }  // namespace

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
        CHECK(std::ranges::all_of(output.first(127), [](float value) { return value == 0; }));
        CHECK(output.back() == -1);
        std::array<Event, 8> events{};
        const auto count = backend->DrainEvents(events);
        CHECK(std::ranges::count_if(std::span(events).first(count), [&](const Event &event) {
            const auto *callback = std::get_if<AudioCallbackEvent>(&event.fact);
            return callback && callback->epoch == epoch && std::holds_alternative<AudioCallbackFault>(callback->fact);
        }) == 1);
        for (int i = 0; i < 5; ++i) {
            device.RequestFrames(output, 64);
            CHECK(std::ranges::all_of(output, [](float value) { return value == 0; }));
        }
        CHECK(renders == 1);
        CHECK(samples.front() == 9);
        CHECK(samples.back() == 9);
        FinishNative<Quiesced>(*backend, Quiesce{epoch}, device);
        FinishNative<Stopped>(*backend, Stop{epoch}, device);
        FinishNative<Closed>(*backend, Close{}, device);
    }
}  // namespace Horo::Audio::Backend
