#include "AudioReferenceSignal.h"
#include "AudioStreamingTestFixture.h"
#include "Horo/Application/Internal/OfflineAudioExport.h"
#include "Horo/Audio/CoreAudioDSPNode.h"
#include "Horo/Platform/NativePublicationFileSystem.h"
#include "MixerTestFixture.h"
#include "OwnedTestDirectory.h"

#include <bit>
#include <limits>
#include <numbers>

using namespace Horo::Audio::Backend;
using namespace Horo::Application::Internal;
namespace MF = Horo::Tests::MixerFixture;

namespace {
    constexpr std::uint64_t ContentFrames = 35;
    constexpr std::uint32_t ClipFrames = 256;

    /** @brief Prepare the real core DSP strategy at the admitted mixer format. */
    class FilterFactory final : public IMixerDSPFactory {
    public:
        Horo::Result<MixerDSPStrategy> Create(const MixerEffectDescriptor &, const AudioProcessingFormat &format) override {
            auto node = std::make_unique<CoreAudioDSPNode>(CoreAudioDSPKind::LowPass, format, MF::Profile().maximumFrames);
            tailFrames = node->Descriptor().tailFrames;
            return Horo::Result<MixerDSPStrategy>::Success({std::move(node), 64});
        }

        std::uint32_t tailFrames{};
    };

    AudioSampleClock Clock() {
        return {.owner = MF::Owner,
                .epoch = MF::Scope.epoch,
                .generation = 4,
                .discontinuityRevision = 5,
                .sampleRate = 48'000,
                .observedAt = {7, 0}};
    }

    /** @brief Prepare resident playback, a normal mixer publication and its sealed automation for each independent export. */
    struct OfflineMixer final {
        FilterFactory factory;
        std::unique_ptr<MixerGraphRuntime> mixer = MF::Runtime();
        AudioCommandStaging staging = MF::Staging();
        AudioParameterAutomation automation{Clock(), MF::Scope.scene};
        std::unique_ptr<AudioVoiceRenderRuntime> voice;
        std::array<AudioVoiceRenderRuntime *, 1> voices{};
        AudioCommandRecord publication;

        OfflineMixer() {
            auto asset = MF::Asset();
            asset.buses[1].effects.push_back(
                {MF::IdOf<AudioEffectId>(20), MixerEffectKind::LowPass, false, MixerFilterEffectParameters{1'000, 1}});
            auto plan = MF::Plan(asset, 1, &factory);
            const AudioAutomationParameter binding{.address = {.kind = AudioParameterTargetKind::Bus,
                                                               .owner = MF::Owner,
                                                               .bus = MF::IdOf<AudioBusId>(2),
                                                               .bindingGeneration = 1,
                                                               .parameter = MF::IdOf<AudioParameterId>(1)},
                                                   .minimum = 0,
                                                   .maximum = 1,
                                                   .initialValue = 1,
                                                   .maximumSampleDelta = 0.25F};
            REQUIRE(automation.Bind(binding) == AudioAutomationStatus::Ok);
            REQUIRE(automation.Seal() == AudioAutomationStatus::Ok);
            REQUIRE(automation.Schedule({binding.address, 1, 4, 5, 4, 8, 0.5F, AudioAutomationCurve::Linear}) == AudioAutomationStatus::Ok);
            REQUIRE(plan->BindAutomation(std::span(&binding, 1)).HasValue());

            auto registry = AudioVoiceStateMachine::Create({MF::Owner, 1});
            REQUIRE(registry.HasValue());
            const auto conversion = AudioResamplerPlan::Prepare({.quality = AudioResamplerQuality::Linear,
                                                                 .inputRate = 48'000,
                                                                 .outputRate = 48'000,
                                                                 .channels = 1,
                                                                 .maximumOutputFrames = MF::Profile().maximumFrames},
                                                                {1'000'000, 1'000'000, 4096});
            REQUIRE(conversion.HasValue());
            alignas(64) std::array<float, ClipFrames> samples;
            samples.fill(0.25F);
            const std::array<std::span<const float>, 1> planes{samples};
            auto created =
                AudioVoiceRenderRuntime::CreateResident(std::make_shared<AudioVoiceStateMachine>(std::move(registry).Value()),
                                                        {planes, ClipFrames, true},
                                                        {conversion.Value(), {true, 0, ClipFrames}, 1, 1'000'000, 16 * 1024, 1.0F},
                                                        {MF::Scope, MF::IdOf<AudioMemoryPoolId>(58), MF::IdOf<AudioParameterId>(59),
                                                         MF::Profile().maximumFrames});
            REQUIRE(created.HasValue());
            voice = std::move(created).Value();
            voices[0] = voice.get();

            AudioVoiceRenderRequest route;
            route.bus = MF::IdOf<AudioBusId>(2);
            route.source.identity = {MF::Scope.scene, 1, 1};
            route.source.playback.spatialMode = AudioSpatialMode::TwoD;
            route.spatial.smoothingFrames = 0;
            REQUIRE(voice->Publish(route, *plan, staging).Value().status == AudioCommandStagingStatus::Ok);
            REQUIRE(voice->Apply(MF::ConsumePublished(staging)) == nullptr);
            REQUIRE(staging.Submit({MF::Scope, AudioStartVoiceCommand{voice->Voice()}}).status == AudioCommandStagingStatus::Ok);
            REQUIRE(voice->Apply(MF::ConsumePublished(staging)) == nullptr);
            publication = MF::Publish(*mixer, staging, plan);
        }

        ~OfflineMixer() {
            // The caller exclusively owns the synchronous render path, so no future callback can enter.
            mixer->Close();
            (void)mixer->CompleteShutdown(MF::Scope, true);
            if (voice) {
                voice->Close();
                (void)voice->CompleteShutdown(true);
            }
        }

        OfflineAudioRenderRequest Request(const std::uint32_t blockFrames) const {
            return {.epoch = {{MF::Owner, 1, 1}, 1, 1},
                    .format = {48'000, MF::Profile().outputLayout},
                    .blockFrames = blockFrames,
                    .contentFrames = ContentFrames,
                    .tailFrames = factory.tailFrames,
                    .clockDomain = 7};
        }

        OfflineMixerSource Source() {
            return {MF::Scope, Clock(), *mixer, publication, voices, &automation};
        }
    };

    TEST_CASE("Offline exports resident PCM, sample automation and real DSP tails independently of block partition",
              "[audio][offline][mixer]") {
        OfflineMixer first, second;
        const auto whole = RenderOfflineAudio(first.Request(16), first.Source());
        const auto split = RenderOfflineAudio(second.Request(7), second.Source());
        REQUIRE(whole.HasValue());
        REQUIRE(split.HasValue());
        REQUIRE(whole.Value().interleaved.size() == (ContentFrames + first.factory.tailFrames) * 2);
        REQUIRE(whole.Value().format == first.Request(16).format);
        REQUIRE(split.Value().format == whole.Value().format);
        Horo::Tests::AudioReference::RequireSamples(split.Value().interleaved, whole.Value().interleaved,
                                                    Horo::Tests::AudioReference::Exact);
        CHECK(whole.Value().interleaved[ContentFrames * 2] > 0.0F);
        CHECK(whole.Value().interleaved.back() == 0.0F);
        CHECK(first.voice->Cursor().frame == ContentFrames);
        CHECK(second.voice->Cursor().frame == ContentFrames);
        const auto alpha = std::exp(-2.0 * std::numbers::pi * 1'000 / 48'000);
        const auto expected = 0.25 * std::sqrt(0.5) * (1 - std::pow(alpha, 21)) * 0.5;
        CHECK(std::abs(whole.Value().interleaved[20 * 2] - expected) < 2e-6);
    }

    TEST_CASE("Offline mixer ports reject replay without advancing the resident voice", "[audio][offline][mixer]") {
        OfflineMixer offline;
        const auto request = offline.Request(7);
        auto prepared = OfflineMixerSession::Prepare(request, offline.Source());
        REQUIRE(prepared.HasValue());
        auto session = std::move(prepared).Value();
        const auto port = session.Port();
        REQUIRE(RenderOfflineAudio(request, port).HasValue());
        REQUIRE(offline.voice->Cursor().frame == ContentFrames);

        const auto replay = RenderOfflineAudio(request, port);
        REQUIRE(replay.HasError());
        CHECK(replay.ErrorValue().code.Value() == AudioErrors::CallbackFault.code.Value());
        CHECK(offline.voice->Cursor().frame == ContentFrames);
    }

    TEST_CASE("Offline mixer checks the driving clock before consuming the prepared voice", "[audio][offline][mixer]") {
        OfflineMixer offline;
        auto request = offline.Request(7);
        auto source = offline.Source();
        source.automation = nullptr;
        auto prepared = OfflineMixerSession::Prepare(request, source);
        REQUIRE(prepared.HasValue());

        SECTION("Foreign clock domain") {
            ++request.clockDomain;
        }
        SECTION("Foreign sample rate") {
            request.format.sampleRate = 44'100;
        }
        auto session = std::move(prepared).Value();
        const auto foreign = RenderOfflineAudio(request, session.Port());
        REQUIRE(foreign.HasError());
        CHECK(foreign.ErrorValue().code.Value() == AudioErrors::CallbackFault.code.Value());
        CHECK(offline.voice->Cursor().frame == 0);
    }

    TEST_CASE("An in-flight offline mixer rejects duplicate or discontinuous sample time before playback",
              "[audio][offline][mixer][cursor]") {
        OfflineMixer offline;
        const auto request = offline.Request(16);
        auto source = offline.Source();
        source.automation = nullptr;
        auto session = OfflineMixerSession::Prepare(request, source).Value();
        const auto port = session.Port();
        MF::Block block;
        RenderInvocation call{request.epoch, RenderPhase::Priming, {request.clockDomain, 0}, 0, block.View()};
        REQUIRE(port.process(port.context, call).disposition == RenderDisposition::Ready);
        call.phase = RenderPhase::Rendering;
        REQUIRE(port.process(port.context, call).disposition == RenderDisposition::Rendered);
        REQUIRE(offline.voice->Cursor().frame == 16);
        SECTION("Replayed accepted block") {
            call.sampleFrame = 0;
            call.startedAt.nanoseconds = 0;
        }
        SECTION("Skipped block") {
            call.sampleFrame = 32;
            call.startedAt.nanoseconds = 666'666;
        }
        SECTION("Clock disagrees with cursor") {
            call.sampleFrame = 16;
        }
        SECTION("Wrapped clock") {
            call.sampleFrame = std::numeric_limits<std::uint64_t>::max();
            call.startedAt.nanoseconds = 0;
        }
        const auto result = port.process(port.context, call);
        CHECK(result.disposition == RenderDisposition::Fault);
        CHECK(result.fault == AudioCallbackFaultCode::InvalidEpoch);
        CHECK(offline.voice->Cursor().frame == 16);
    }

    TEST_CASE("A mismatched offline driver cannot truncate the prepared mixer tail", "[audio][offline][mixer][cursor]") {
        OfflineMixer offline;
        const auto request = offline.Request(7);
        auto session = OfflineMixerSession::Prepare(request, offline.Source()).Value();
        auto shortened = request;
        REQUIRE(request.tailFrames > 14);
        shortened.tailFrames = 14;
        const auto output = RenderOfflineAudio(shortened, session.Port());
        REQUIRE(output.HasError());
        CHECK(output.ErrorValue().code.Value() == AudioErrors::CallbackFault.code.Value());
    }

    TEST_CASE("A cancelled multi-block DSP tail quiesces once without publishing or replaying PCM", "[audio][offline][mixer][cursor]") {
        struct CancelTail final {
            RenderPort target;
            std::stop_source stop;
            std::uint32_t tailBlocks{};
            std::uint32_t quiesced{};
            std::uint64_t cursor{};

            static RenderResult Forward(void *context, const RenderInvocation &invocation) noexcept {
                auto &self = *static_cast<CancelTail *>(context);
                const auto result = self.target.process(self.target.context, invocation);
                if (invocation.phase == RenderPhase::Rendering && invocation.sampleFrame >= ContentFrames && ++self.tailBlocks == 2)
                    self.stop.request_stop();
                if (result.disposition == RenderDisposition::Quiesced) {
                    ++self.quiesced;
                    self.cursor = invocation.sampleFrame;
                }
                return result;
            }
        };

        OfflineMixer offline;
        CancelTail driver{};
        auto request = offline.Request(7);
        REQUIRE(request.tailFrames > 14);
        request.cancellation = driver.stop.get_token();
        auto session = OfflineMixerSession::Prepare(request, offline.Source()).Value();
        driver.target = session.Port();
        const auto result = RenderOfflineAudio(request, {&driver, CancelTail::Forward});
        REQUIRE(result.HasError());
        CHECK(result.ErrorValue().code.Value() == AudioErrors::OperationCancelled.code.Value());
        CHECK(driver.tailBlocks == 2);
        CHECK(driver.quiesced == 1);
        CHECK(driver.cursor == ContentFrames + 14);
        CHECK(offline.voice->Cursor().frame == ContentFrames);
        request.cancellation = {};
        const auto replay = RenderOfflineAudio(request, driver.target);
        REQUIRE(replay.HasError());
        CHECK(replay.ErrorValue().code.Value() == AudioErrors::CallbackFault.code.Value());
    }

    TEST_CASE("Overflowed mixer plans fail before a port can be issued", "[audio][offline][mixer][cursor]") {
        OfflineMixer offline;
        auto request = offline.Request(16);
        request.contentFrames = std::numeric_limits<std::uint64_t>::max();
        const auto rejected = OfflineMixerSession::Prepare(request, offline.Source());
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == AudioErrors::DeviceFormatUnsupported.code.Value());
        CHECK(offline.voice->Cursor().frame == 0);
        CHECK(RenderOfflineAudio(offline.Request(16), offline.Source()).HasValue());
    }

    TEST_CASE("Moving an offline mixer retires the original port and preserves the fresh session", "[audio][offline][mixer]") {
        OfflineMixer offline;
        const auto request = offline.Request(7);
        auto prepared = OfflineMixerSession::Prepare(request, offline.Source());
        REQUIRE(prepared.HasValue());
        auto original = std::move(prepared).Value();
        const auto stale = original.Port();
        auto session = std::move(original);
        REQUIRE(RenderOfflineAudio(request, stale).HasError());
        CHECK(offline.voice->Cursor().frame == 0);
        CHECK(RenderOfflineAudio(request, session.Port()).HasValue());
    }

    TEST_CASE("Prepared offline mixer preserves fresh state when sample clock evidence is foreign", "[audio][offline][mixer]") {
        OfflineMixer offline;
        auto source = offline.Source();
        ++source.initialClock.observedAt.clockDomain;
        const auto invalid = RenderOfflineAudio(offline.Request(7), source);
        REQUIRE(invalid.HasError());
        CHECK(invalid.ErrorValue().code.Value() == AudioErrors::CommandBufferInvalid.code.Value());
        CHECK(offline.voice->Cursor().frame == 0);
        CHECK(RenderOfflineAudio(offline.Request(7), offline.Source()).HasValue());
    }

    TEST_CASE("Offline mixer rejects a real streamed voice before consuming prepared audio", "[audio][offline][mixer]") {
        OfflineMixer offline;
        JobSystem jobs{{.workerCount = 1}};
        StreamingTests::PackageFixture package;
        std::shared_ptr<AudioStreamingService> service{StreamingTests::Service(jobs, package)};
        const auto stream = service->Admit(StreamingTests::Request());
        REQUIRE(stream.HasValue());
        auto registry = AudioVoiceStateMachine::Create({MF::Owner, 1});
        REQUIRE(registry.HasValue());
        auto created = AudioVoiceRenderRuntime::CreateStream(std::make_shared<AudioVoiceStateMachine>(std::move(registry).Value()), service,
                                                             stream.Value(),
                                                             {.quality = AudioResamplerQuality::Linear,
                                                              .inputRate = 48'000,
                                                              .outputRate = 48'000,
                                                              .channels = 2,
                                                              .maximumOutputFrames = MF::Profile().maximumFrames},
                                                             16 * 1024,
                                                             {MF::Scope, MF::IdOf<AudioMemoryPoolId>(61), MF::IdOf<AudioParameterId>(59),
                                                              MF::Profile().maximumFrames});
        REQUIRE(created.HasValue());
        auto voice = std::move(created).Value();
        const std::array streamed{voice.get()};
        auto source = offline.Source();
        source.voices = streamed;
        const auto denied = RenderOfflineAudio(offline.Request(7), source);
        CHECK(denied.HasError());
        if (denied.HasError())
            CHECK(denied.ErrorValue().code.Value() == AudioErrors::SourceUnsupported.code.Value());
        CHECK(voice->Cursor().frame == 0);
        CHECK(package.opens.load() == 0);
        voice->Close();
        REQUIRE(voice->CompleteShutdown(true));
        REQUIRE(service->Retire(stream.Value()).HasValue());
        REQUIRE(service->Shutdown().HasValue());
        CHECK(RenderOfflineAudio(offline.Request(7), offline.Source()).HasValue());
    }

    TEST_CASE("Offline WAVE publication encodes the exact prepared mixer PCM and tail", "[audio][offline][mixer][export]") {
        OfflineMixer bufferOwner, fileOwner;
        const auto pcm = RenderOfflineAudio(bufferOwner.Request(16), bufferOwner.Source());
        REQUIRE(pcm.HasValue());

        Horo::Tests::OwnedTestDirectory directory{"offline-mixer-wave"};
        const auto anchor = std::filesystem::canonical(directory.Path());
        const auto output = anchor / "exports";
        auto authority = Horo::Platform::CreateNativePublicationFileSystem(anchor, "exports");
        REQUIRE(authority.HasValue());
        auto &files = *authority.Value();
        auto writer = files.TryAcquireExclusive(output / ".writer.lock", "offline mixer wave test");
        REQUIRE(writer.HasValue());
        const auto staging = output / OfflineAudioWaveStagingDirectoryName;
        REQUIRE(files.CreateDirectoryPath(staging, DirectoryCreationMode::Single).HasValue());
        const OfflineAudioWaveExportRequest request{fileOwner.Request(7), staging / "mixer.partial", output / "mixer.wav"};
        OfflineAudioWaveExportReceipt receipt;
        const auto result = ExportOfflineAudioWave(request, fileOwner.Source(), files, receipt);
        REQUIRE(result.HasValue());
        CHECK(receipt.publication.WasCommitted());
        CHECK(result.Value().tailFrames == pcm.Value().tailFrames);
        CHECK(fileOwner.voice->Cursor().frame == ContentFrames);
        constexpr std::size_t WaveDataOffset = 80;
        const auto expectedBytes = WaveDataOffset + pcm.Value().interleaved.size() * sizeof(float);
        const auto read = files.ReadFileBounded(request.destination, expectedBytes);
        if (read.HasError())
            FAIL(read.ErrorValue().message);
        const auto &bytes = read.Value();
        REQUIRE(bytes.size() == expectedBytes);
        for (std::size_t sample = 0; sample < pcm.Value().interleaved.size(); ++sample) {
            std::uint32_t encoded{};
            for (std::size_t byte = 0; byte < sizeof(encoded); ++byte)
                encoded |= static_cast<std::uint32_t>(bytes[WaveDataOffset + sample * sizeof(encoded) + byte]) << (byte * 8);
            if (encoded != std::bit_cast<std::uint32_t>(pcm.Value().interleaved[sample])) {
                CAPTURE(sample);
                FAIL("WAVE sample differs from the offline mixer PCM");
            }
        }
    }
}  // namespace
