#pragma once

#include "AudioPlaybackTestSupport.h"
#include "Horo/Audio/AudioVoiceRenderRuntime.h"
#include "MixerTestFixture.h"

namespace Horo::Tests::VoiceRenderFixture {
    using MixerFixture::Asset;
    using MixerFixture::Block;
    using MixerFixture::ConsumePublished;
    using MixerFixture::Identity;
    using MixerFixture::IdOf;
    using MixerFixture::Owner;
    using MixerFixture::Plan;
    using MixerFixture::Publish;
    using MixerFixture::Runtime;
    using MixerFixture::Scope;
    using MixerFixture::ShutDown;
    using MixerFixture::Staging;

    // Linear preparation retains 1,025 rows of two binary32 coefficients (8,200 bytes).
    inline constexpr std::uint64_t CoefficientBytes = 16U * 1024U;

    inline std::shared_ptr<AudioVoiceStateMachine> Registry() {
        auto prepared = AudioVoiceStateMachine::Create({Owner, 8});
        REQUIRE(prepared.HasValue());
        return std::make_shared<AudioVoiceStateMachine>(std::move(prepared).Value());
    }

    inline AudioVoiceRenderDescriptor Descriptor() {
        return {Scope, IdOf<AudioMemoryPoolId>(58), IdOf<AudioParameterId>(59), 16, 1U << 20U};
    }

    inline AudioVoicePlaybackConfig Playback() {
        const auto plan = AudioResamplerPlan::Prepare({.quality = AudioResamplerQuality::Linear,
                                                       .inputRate = 48'000,
                                                       .outputRate = 48'000,
                                                       .channels = 1,
                                                       .maximumOutputFrames = 16},
                                                      {1'000'000, 1'000'000, 4096});
        REQUIRE(plan.HasValue());
        return {plan.Value(), {true, 0, 512}, 1, 1'000'000, CoefficientBytes, 1.0F};
    }

    inline AudioVoiceRenderRequest Request(const std::uint64_t bus = 2) {
        AudioVoiceRenderRequest request;
        request.bus = IdOf<AudioBusId>(bus);
        request.source.identity = {Scope.scene, 1, 1};
        request.source.playback.spatialMode = AudioSpatialMode::TwoD;
        request.source.playback.gain = 1.0F;
        request.source.playback.pitch = 1.0F;
        request.spatial.smoothingFrames = 0;
        return request;
    }

    /** @brief Own every prepared borrow and detach before teardown, including failed assertions. */
    struct Rig final {
        std::shared_ptr<AudioVoiceStateMachine> registry = Registry();
        Audio::PlaybackTest::SampleBuffers samples;
        std::unique_ptr<MixerRenderPlan> plan = Plan(Asset());
        AudioCommandStaging staging = Staging();
        std::unique_ptr<AudioVoiceRenderRuntime> voice;

        Rig() {
            auto created = AudioVoiceRenderRuntime::CreateResident(registry, samples.Source(), Playback(), Descriptor());
            REQUIRE(created.HasValue());
            voice = std::move(created).Value();
        }

        ~Rig() {
            voice->Close();
            (void)voice->CompleteShutdown(true);  // Fixture owns the synchronous callback lane; no background reader exists.
        }

        Rig(const Rig &) = delete;
        Rig &operator=(const Rig &) = delete;

        AudioCommandRecord Publish(const AudioVoiceRenderRequest &request = Request()) {
            const auto submitted = voice->Publish(request, *plan, staging);
            REQUIRE(submitted.HasValue());
            REQUIRE(submitted.Value().status == AudioCommandStagingStatus::Ok);
            return ConsumePublished(staging);
        }

        void Apply(const AudioCommandPayload &payload) {
            const auto admitted = staging.Submit({Scope, payload});
            REQUIRE(admitted.status == AudioCommandStagingStatus::Ok);
            const auto record = ConsumePublished(staging);
            REQUIRE(voice->Apply(record) == nullptr);
        }

        void Start() {
            Apply(AudioStartVoiceCommand{voice->Voice()});
        }

        /** @brief Adopt and acknowledge the initial generation before testing a later parameter/route update. */
        void BeginAcknowledged() {
            REQUIRE(voice->Apply(Publish()) == nullptr);
            Start();
            voice->EndBlock();
            REQUIRE(voice->Reconcile().applied);
        }
    };

    /** @brief Host composition uses the production staging, voice executor and mixer in the actual Null callback. */
    struct NullVoicePort final {
        AudioVoiceRenderRuntime &voice;
        MixerGraphRuntime &mixer;
        AudioCommandStaging &staging;
        bool rendered{};
        std::uint64_t callbacks{};
        std::uint64_t terminals{};
        std::uint64_t meterWindows{};
        float firstSample{};

        static Audio::Backend::RenderResult Process(void *context, const Audio::Backend::RenderInvocation &invocation) noexcept {
            using enum Audio::Backend::RenderDisposition;
            auto &port = *static_cast<NullVoicePort *>(context);
            ++port.callbacks;
            if (invocation.phase != Audio::Backend::RenderPhase::Rendering)
                return Audio::PlaybackTest::SilentPhase(invocation);
            AudioCommandRecord record;
            std::optional<AudioCommandRecord> graph;
            for (std::uint32_t count = 0; count < 4 && port.staging.TryConsume(record); ++count) {
                if (std::holds_alternative<AudioSwapGraphCommand>(record.command.payload))
                    graph = record;
                else if (port.voice.Apply(record))
                    return {};
            }
            const auto output = port.voice.Render(invocation.output.validFrames);
            if (output.error) {
                port.voice.EndBlock();
                return {};
            }
            const std::array inputs{output.input};
            const auto mixed = port.mixer.Render(Scope, graph ? &*graph : nullptr, inputs, invocation.output);
            port.voice.EndBlock();  // Acknowledge only after the mixer's final access, not TryConsume.
            port.terminals += output.terminal;
            port.meterWindows += mixed.meter.has_value();
            port.firstSample = invocation.output.planes[0][0];
            port.rendered = mixed.status == MixerRenderStatus::Rendered && !mixed.commandRejected;
            return port.rendered ? Audio::Backend::RenderResult{Rendered, AudioCallbackFaultCode::None} : Audio::Backend::RenderResult{};
        }
    };

    /** @brief Start a negotiated stereo Null epoch with a single acknowledged silent prime. */
    inline void StartStereo(Audio::Backend::NullAudioBackend &backend, const AudioDeviceEpoch epoch, NullVoicePort &port) {
        using namespace Audio;
        PlaybackTest::Complete(backend, Backend::Enumerate{});
        PlaybackTest::Complete(backend, Backend::Open{epoch,
                                                      {epoch.device,
                                                       {48'000, MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo)},
                                                       {},
                                                       {16, 16, 16}}});
        PlaybackTest::Complete(backend, Backend::Start{epoch, {&port, NullVoicePort::Process}});
        REQUIRE(backend.AdvanceCallback().HasValue());
        REQUIRE(backend.CommitRendering(epoch).HasValue());
    }

    /** @brief Confirm a final silent callback and detach the borrowed port before releasing its owners. */
    inline void StopStereo(Audio::Backend::NullAudioBackend &backend, const AudioDeviceEpoch epoch) {
        using namespace Audio;
        const auto quiesce = backend.Begin(Backend::Quiesce{epoch}, {1, 1'000'000'000});
        REQUIRE(quiesce.HasValue());
        REQUIRE(backend.AdvanceControl().HasValue());
        REQUIRE(backend.AdvanceCallback().HasValue());
        REQUIRE(backend.AcknowledgeCompletion(quiesce.Value()).HasValue());
        PlaybackTest::Complete(backend, Backend::Stop{epoch});
        PlaybackTest::Complete(backend, Backend::Close{});
    }
}  // namespace Horo::Tests::VoiceRenderFixture
