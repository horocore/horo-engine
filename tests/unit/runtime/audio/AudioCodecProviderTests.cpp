#include "AllocationProbe.h"
#include "AudioStreamingTestFixture.h"
#include "Horo/Audio/AudioCodecProvider.h"
#include "Horo/Audio/AudioStreamDecoderErrors.h"

#include <array>
#include <memory>
#include <utility>

namespace Horo::Audio::StreamingTests {
    namespace {
        constexpr AudioPcmFormat Pcm16{.encoding = AudioPcmEncoding::SignedInteger,
                                       .byteOrder = AudioByteOrder::LittleEndian,
                                       .bytesPerSample = 2,
                                       .significantBits = 16};
        constexpr AudioMediaFormatBinding Wave{AudioContainerIds::Wave, AudioCodecIds::Pcm, Pcm16};
        constexpr AudioMediaFormatBinding Cooked{AudioContainerIds::HoroCooked, AudioCodecIds::Pcm, Pcm16};
        constexpr AudioCodecImportCapability Importer{1, Wave, 512};

        AudioMediaFormatRegistry Formats() {
            const std::array<AudioContainerDescriptor, 2> containers{{{Wave.container, "Wave"}, {Cooked.container, "Cooked"}}};
            const std::array<AudioCodecDescriptor, 1> codecs{{{Wave.codec, "PCM", AudioCodecPayloadKind::Pcm}}};
            const std::array bindings{Wave, Cooked};
            return AudioMediaFormatRegistry::Create({containers, codecs, bindings}).Value();
        }

        struct CodecFixture final {
            std::shared_ptr<PackageFixture> package = std::make_shared<PackageFixture>();
            std::shared_ptr<AudioExtensionLifetime> lifetime =
                std::make_shared<AudioExtensionLifetime>(AudioExtensionLifetime::Create(7, package).Value());
            AudioRuntimeDecoderCapability runtime{1,    Cooked,   {8, 2, 2, 16},
                                                  16,   false,    true,
                                                  7,    lifetime, BorrowedCallbackContext{package.get()},
                                                  &Open};
        };

        template <typename T> void CheckFailure(const Result<T> &result, const ErrorCodeDescriptor &expected) {
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == expected.code.Value());
        }
    }  // namespace

    TEST_CASE("Codec import and worker families require separate exact declarations", "[unit][audio][codec]") {
        JobSystem jobs({.workerCount = 1});
        auto service = AudioStreamingService::CreateLive(jobs).Value();
        const auto formats = Formats();
        const auto offline = AudioCodecProvider::Create(formats, {.importer = Importer}).Value();
        REQUIRE(offline.CheckImport(Wave, 512).HasValue());
        CheckFailure(offline.CheckImport(Wave, 513), AudioErrors::SourceLimitExceeded);
        CheckFailure(offline.CheckImport(Cooked, 16), AudioErrors::SourceUnsupported);
        CheckFailure(offline.Admit(*service, Wave, Request()), AudioErrors::ProviderUnavailable);
        CodecFixture fixture;
        const auto worker = AudioCodecProvider::Create(formats, {.runtime = fixture.runtime}).Value();
        CheckFailure(worker.CheckImport(Cooked, 16), AudioErrors::SourceUnsupported);
        CheckFailure(worker.Admit(*service, Wave, Request()), AudioErrors::FormatCombinationUnsupported);
        auto other = Cooked;
        other.pcm->significantBits = 12;
        CheckFailure(worker.Admit(*service, other, Request()), AudioErrors::FormatCombinationUnsupported);
        auto request = Request();
        request.decoder.codec = AudioCodecIds::Opus;
        CheckFailure(worker.Admit(*service, Cooked, request), AudioErrors::FormatCombinationUnsupported);
        CHECK(service->Snapshot().reservedBytes == 0);
        CHECK(fixture.package->opens.load() == 0);
    }

    TEST_CASE("Codec declaration rejects partial publication and incompatible activation", "[unit][audio][codec]") {
        const auto formats = Formats();
        CodecFixture fixture;
        CheckFailure(AudioCodecProvider::Create(formats, {}), AudioErrors::ProviderUnavailable);
        auto importer = Importer;
        importer.version = 2;
        CheckFailure(AudioCodecProvider::Create(formats, {importer, fixture.runtime}), AudioErrors::OperationUnsupported);
        const auto reject = [&](auto change, const ErrorCodeDescriptor &expected) {
            auto runtime = fixture.runtime;
            change(runtime);
            CheckFailure(AudioCodecProvider::Create(formats, {Importer, runtime}), expected);
        };
        reject([](auto &r) {
            r.version = 0;
        }, AudioErrors::OperationUnsupported);
        reject([](auto &r) {
            r.format.container = AudioContainerIds::Ogg;
        }, AudioErrors::FormatContainerUnknown);
        reject([](auto &r) {
            r.open = nullptr;
        }, AudioStreamDecoderErrors::Invalid);
        reject([](auto &r) {
            r.context = {};
        }, AudioStreamDecoderErrors::Invalid);
        reject([](auto &r) {
            r.cooperativeCancellation = false;
        }, AudioStreamDecoderErrors::Invalid);
        reject([](auto &r) {
            r.limits.maximumChannels = 0;
        }, AudioStreamDecoderErrors::Invalid);
        reject([](auto &r) {
            r.minimumWorkingBytes = 17;
        }, AudioStreamDecoderErrors::Invalid);
        reject([](auto &r) {
            r.activation = 6;
        }, AudioErrors::HandleStale);
        reject([](auto &r) {
            r.lifetime.reset();
        }, AudioErrors::ProviderUnavailable);
        CHECK(fixture.package->opens.load() == 0);
    }

    TEST_CASE("Codec request policy rejects before pool reservation or package work", "[unit][audio][codec]") {
        JobSystem jobs({.workerCount = 1});
        CodecFixture fixture;
        auto service = AudioStreamingService::CreateLive(jobs).Value();
        const auto provider = AudioCodecProvider::Create(Formats(), {Importer, fixture.runtime}).Value();
        const auto reject = [&](const auto change) {
            auto request = Request();
            change(request.decoder);
            CheckFailure(provider.Admit(*service, Cooked, request), AudioStreamDecoderErrors::CapacityExceeded);
        };
        reject([](auto &spec) {
            ++spec.frameCount;
        });
        reject([](auto &spec) {
            spec.outputFormat.layout.orderedChannels.resize(3);
        });
        reject([](auto &spec) {
            ++spec.maximumFramesPerDecode;
        });
        reject([](auto &spec) {
            ++spec.requiredWorkingBytes;
        });
        reject([](auto &spec) {
            --spec.requiredWorkingBytes;
        });
        auto seek = Request();
        seek.decoder.seekable = true;
        CheckFailure(provider.Admit(*service, Cooked, seek), AudioStreamDecoderErrors::SeekUnsupported);
        CancellationSource stop;
        stop.RequestCancellation();
        CheckFailure(provider.Admit(*service, Cooked, Request(), stop.Token()), AudioStreamDecoderErrors::Cancelled);
        CHECK(service->Snapshot().reservedBytes == 0);
        CHECK(fixture.package->opens.load() == 0);
    }

    TEST_CASE("Codec admission pins worker ownership while render consumes only prepared PCM", "[unit][audio][codec]") {
        JobSystem jobs({.workerCount = 1});
        CodecFixture fixture;
        auto service = AudioStreamingService::CreateLive(jobs).Value();
        const auto provider = AudioCodecProvider::Create(Formats(), {Importer, fixture.runtime}).Value();
        const auto handle = provider.Admit(*service, Cooked, Request()).Value();
        CHECK(fixture.package->opens.load() == 0);
        std::weak_ptr<PackageFixture> owner = fixture.package;
        fixture.package.reset();
        CHECK(fixture.lifetime->TryUnload(7) == AudioExtensionUnload::InUse);
        CheckFailure(provider.Admit(*service, Cooked, Request()), AudioErrors::ProviderUnavailable);
        auto port = service->RenderPort(handle).Value();
        REQUIRE(PumpUntil(*service, handle, 4));
        REQUIRE_FALSE(owner.expired());
        const auto decodes = owner.lock()->decodes.load();
        CallbackBlock block;
        const auto before = Tests::AllocationProbe::Count();
        const auto rendered = block.Render(port, 4);
        CHECK(Tests::AllocationProbe::Count() == before);
        CHECK(rendered.availableFrames == 4);
        CHECK(block.left[0] == 1.0F);
        CHECK(block.right[3] == 4.0F);
        CHECK(owner.lock()->decodes.load() == decodes);
        REQUIRE(service->Retire(handle).HasValue());
        CHECK(owner.expired());
        CHECK(fixture.lifetime->TryUnload(7) == AudioExtensionUnload::Retired);
    }

    TEST_CASE("Failed codec workers cannot acquire a late callback port or block extension retirement", "[unit][audio][codec]") {
        JobSystem jobs({.workerCount = 1});
        CodecFixture fixture;
        auto service = AudioStreamingService::CreateLive(jobs).Value();
        const auto provider = AudioCodecProvider::Create(Formats(), {.runtime = fixture.runtime}).Value();
        const auto handle = provider.Admit(*service, Cooked, Request()).Value();
        bool retained{};
        SECTION("control has already observed an open failure") {
            fixture.package->openFailure = OpenFailure::TypedFailure;
            REQUIRE(PumpUntilFailure(*service, handle));
        }
        SECTION("decoder preparation failed after the last pump") {
            fixture.package->wrongSpec = true;
            service->Pump();
            jobs.Shutdown(ShutdownPolicy::Drain);
            REQUIRE(fixture.package->releases.load() == 1);
            retained = true;
        }
        fixture.package.reset();
        REQUIRE(fixture.lifetime->TryUnload(7) == AudioExtensionUnload::InUse);
        const auto port = retained ? service->RetainedRenderPort(handle) : service->RenderPort(handle);
        CHECK(port.HasError());
        CHECK(service->Snapshot(handle).Value().failed);
        CHECK(service->Retire(handle).HasValue());
        CHECK(fixture.lifetime->TryUnload(7) == AudioExtensionUnload::Retired);
    }

    TEST_CASE("Codec worker rejects a matching decoder already advanced by the provider", "[unit][audio][codec]") {
        JobSystem jobs({.workerCount = 1});
        CodecFixture fixture;
        fixture.runtime.open = [](const BorrowedCallbackContext &context, Assets::AssetId asset, const AudioStreamDecoderSpec &spec,
                                  std::size_t bytes, const CancellationToken &cancellation) {
            auto opened = Open(context, asset, spec, bytes, cancellation);
            if (opened.HasValue()) {
                auto decoder = std::move(opened).Value();
                std::array<AudioSample, 2> samples{};
                std::array<std::byte, 16> scratch{};
                if (auto preview = decoder.Decode(samples, scratch, 1); preview.HasError())
                    return Result<AudioStreamDecoder>::Failure(preview.ErrorValue());
                return Result<AudioStreamDecoder>::Success(std::move(decoder));
            }
            return opened;
        };
        auto service = AudioStreamingService::CreateLive(jobs).Value();
        const auto provider = AudioCodecProvider::Create(Formats(), {.runtime = fixture.runtime}).Value();
        const auto handle = provider.Admit(*service, Cooked, Request()).Value();
        REQUIRE(Until([&] {
            service->Pump();
            const auto snapshot = service->Snapshot(handle).Value();
            return snapshot.failed || snapshot.bufferedFrames != 0;
        }));
        const auto snapshot = service->Snapshot(handle).Value();
        CHECK(snapshot.bufferedFrames == 0);
        CHECK(snapshot.failed);
        REQUIRE(service->Retire(handle).HasValue());
        CHECK(fixture.package->decodes.load() == 1);
        CHECK(fixture.package->releases.load() == 1);
        REQUIRE(snapshot.failure);
        CHECK(snapshot.failure->code.Value() == AudioErrors::StreamReadFailed.code.Value());
    }

    TEST_CASE("Codec worker must honour cancellation and the negotiated decoder spec", "[unit][audio][codec]") {
        JobSystem jobs({.workerCount = 1});
        CodecFixture fixture;
        auto service = AudioStreamingService::CreateLive(jobs).Value();
        const auto provider = AudioCodecProvider::Create(Formats(), {.runtime = fixture.runtime}).Value();
        const auto handle = provider.Admit(*service, Cooked, Request()).Value();
        SECTION("Cancellation reaches the active decoder") {
            fixture.package->holdFirstDecode.store(true);
            service->Pump();
            REQUIRE(Until([&] {
                return fixture.package->firstDecodeEntered.load();
            }));
            REQUIRE(service->Stop(handle).HasValue());
            REQUIRE(service->Retire(handle).HasValue());
            CHECK(fixture.package->privateCancellationObserved.load());
        }
        SECTION("Decoder spec mismatch fails before PCM publication") {
            fixture.package->wrongSpec = true;
            REQUIRE(PumpUntilFailure(*service, handle));
            CHECK(service->Snapshot(handle).Value().bufferedFrames == 0);
            CHECK(fixture.package->decodes.load() == 0);
            REQUIRE(service->Retire(handle).HasValue());
        }
        CHECK(fixture.package->releases.load() == 1);
    }
}  // namespace Horo::Audio::StreamingTests
