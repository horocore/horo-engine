#include "AudioSpatialTestFixture.h"
#include "AudioStreamingTestFixture.h"
#include "Horo/Audio/AudioCodecProvider.h"
#include "Horo/Audio/AudioDSPPluginRegistry.h"
#include "Horo/Audio/AudioExtensionLifetime.h"
#include "Horo/Audio/Internal/AudioCallbackSafetyHooks.h"
#include "MixerTestFixture.h"

#include <catch2/generators/catch_generators.hpp>

namespace {
    namespace MF = Horo::Tests::MixerFixture;
    namespace Allocations = Horo::Tests::AllocationProbe;

    enum class Behavior {
        Gain,
        Failed,
        Short,
        ExcessTail,
        ExcessWork,
        NonFinite,
        OverwritePadding,
        OverwriteFullBlock,
        OverwritePaddingWithNaN
    };

    /** @brief The fake module's counters belong to the synchronous test thread, never the host registry. */
    struct Evidence final {
        std::uint32_t prepares{};
        std::uint32_t destroys{};
        std::uint32_t resets{};
        std::uint32_t calls{};
        std::uint32_t rejectPreparation{};
        Behavior behavior{};
        bool releasedEarly{};
        std::weak_ptr<const void> module;
    };

    thread_local Evidence observed;

    extern "C" uint32_t HORO_AUDIO_DSP_CALL PrepareTestDSP(void *state, const uint32_t bytes, const uint32_t frames) noexcept {
        ++observed.prepares;
        if (observed.rejectPreparation == observed.prepares || bytes != 64 || frames != 16 ||
            reinterpret_cast<std::uintptr_t>(state) % AudioDSPMemoryAlignment != 0)
            return 1;
        *static_cast<std::byte *>(state) = std::byte{1};
        return 0;
    }

    extern "C" void HORO_AUDIO_DSP_CALL DestroyTestDSP(void *) noexcept {
        ++observed.destroys;
        observed.releasedEarly |= observed.module.expired();
    }

    extern "C" void HORO_AUDIO_DSP_CALL ResetTestDSP(void *state) noexcept {
        ++observed.resets;
        *static_cast<std::byte *>(state) = std::byte{1};
    }

    extern "C" uint32_t HORO_AUDIO_DSP_CALL ProcessTestDSP(void *state, const HoroAudioDSPBlockV1 *block,
                                                           HoroAudioDSPResultV1 *result) noexcept {
        ++observed.calls;
        if (*static_cast<const std::byte *>(state) != std::byte{1} || !block->scratch || block->scratchBytes != 64 ||
            reinterpret_cast<std::uintptr_t>(block->scratch) % AudioDSPMemoryAlignment != 0 || observed.behavior == Behavior::Failed)
            return 1;
        for (std::uint32_t channel = 0; channel < block->channels; ++channel)
            for (std::uint32_t frame = 0; frame < block->frames; ++frame)
                block->output[channel][frame] = block->input[channel][frame] * block->gain;
        if (observed.behavior == Behavior::NonFinite)
            block->output[0][0] = std::numeric_limits<float>::quiet_NaN();
        if (observed.behavior == Behavior::OverwritePadding && block->frames == 1)
            block->output[0][1] = 0;
        if (observed.behavior == Behavior::OverwriteFullBlock && block->frames == 16)
            block->output[1][block->frames] = 0;
        if (observed.behavior == Behavior::OverwritePaddingWithNaN && block->frames == 1)
            block->output[0][1] = std::numeric_limits<float>::quiet_NaN();
        result->processedFrames = block->frames - (observed.behavior == Behavior::Short);
        result->remainingTailFrames = observed.behavior == Behavior::ExcessTail ? 17 : 0;
        result->operations = block->frames * (observed.behavior == Behavior::ExcessWork ? 5 : 4);
        return 0;
    }

    /** @brief Host approval and a module supplied separately so mismatch cases exercise the real handoff. */
    struct Candidate final {
        AudioDSPModuleIdentity module{11, 12, 2, {3}, {4}};
        AudioDSPApproval approval{module, true, std::make_shared<int>(17)};
        HoroAudioDSPTableV1 table{sizeof(HoroAudioDSPTableV1),
                                  1,
                                  0,
                                  HORO_AUDIO_DSP_RT_V1,
                                  0,
                                  48'000,
                                  2,
                                  16,
                                  64,
                                  64,
                                  0,
                                  16,
                                  4,
                                  PrepareTestDSP,
                                  ProcessTestDSP,
                                  ResetTestDSP,
                                  DestroyTestDSP};
        std::vector<AudioDSPContribution> entries{{71, MF::IdOf<AudioEffectId>(20), table}};
        MixerAssetSchema asset = MF::Asset(true);
        MixerCompileProfile profile = MF::Profile();
        MixerPlanIdentity identity = MF::Identity();
        AudioDSPPluginRegistry registry;

        Candidate() {
            observed = {};
            observed.module = approval.moduleLease;
        }

        auto Register() {
            return registry.Register(approval, module, entries, asset, identity, profile);
        }
    };

    TEST_CASE("Extension unload waits for all module owners across activation generations", "[audio][plugin][unload]") {
        auto module = std::make_shared<int>(17);
        std::shared_ptr<const void> alias{std::shared_ptr<const void>{}, module.get()};
        CHECK(AudioExtensionLifetime::Create(0, module).HasError());
        CHECK(AudioExtensionLifetime::Create(1, {}).HasError());
        CHECK(AudioExtensionLifetime::Create(1, alias).HasError());
        auto first = AudioExtensionLifetime::Create(1, module).Value();
        auto second = AudioExtensionLifetime::Create(2, std::move(module)).Value();
        auto moved = std::move(first);
        CHECK(first.TryUnload(1) == AudioExtensionUnload::Stale);
        CHECK(first.Pin(1).HasError());
        CHECK(moved.TryUnload(2) == AudioExtensionUnload::Stale);
        CHECK(moved.Pin(2).HasError());
        {
            auto pin = moved.Pin(1);
            REQUIRE(pin.HasValue());
            CHECK(moved.TryUnload(1) == AudioExtensionUnload::InUse);
            CHECK(moved.Pin(1).HasError());
        }
        CHECK(moved.TryUnload(1) == AudioExtensionUnload::InUse);
        CHECK(second.TryUnload(2) == AudioExtensionUnload::Retired);
        CHECK(moved.TryUnload(1) == AudioExtensionUnload::Retired);
        CHECK(moved.TryUnload(1) == AudioExtensionUnload::Retired);
    }

    TEST_CASE("Extension unload stays in use during synchronous module cleanup", "[audio][plugin][unload]") {
        AudioExtensionLifetime *owner{};
        AudioExtensionUnload nested{};
        bool admissionClosed{};
        std::shared_ptr<const void> module{new int(17), [&](const int *token) {
            admissionClosed = owner->Pin(1).HasError();
            nested = owner->TryUnload(1);
            delete token;
        }};
        auto lifetime = AudioExtensionLifetime::Create(1, std::move(module)).Value();
        owner = &lifetime;
        REQUIRE(lifetime.TryUnload(1) == AudioExtensionUnload::Retired);
        CHECK(admissionClosed);
        CHECK(nested == AudioExtensionUnload::InUse);
        CHECK(lifetime.TryUnload(1) == AudioExtensionUnload::Retired);
    }

    TEST_CASE("DSP reload holds the old module through graph swap acknowledgement and control retirement", "[audio][plugin][unload]") {
        Candidate candidate;
        auto lifetime = AudioExtensionLifetime::Create(2, std::move(candidate.approval.moduleLease)).Value();
        candidate.approval.moduleLease = lifetime.Pin(2).Value();
        auto first = candidate.Register();
        REQUIRE(first.HasValue());
        auto plan = std::move(first).Value();
        MF::Signal signal(plan, 0.25F);
        auto &runtime = *signal.publication.runtime;
        REQUIRE(signal.AdoptAndRender().status == MixerRenderStatus::Rendered);
        REQUIRE(runtime.Reconcile().generation == 1);

        candidate.module.activation = 3;
        ++candidate.module.artifactDigest[0];
        candidate.approval = {candidate.module, true, std::make_shared<int>(18)};
        candidate.identity = MF::Identity(2);
        candidate.identity.catalogRevision = 3;
        candidate.entries[0].contribution = 72;
        observed.rejectPreparation = 2;
        REQUIRE(candidate.Register().HasError());
        CHECK(candidate.registry.Find(candidate.entries.front().effect) == 71);
        REQUIRE(runtime.Render(MF::Scope, nullptr, signal.voices, signal.output.View()).status == MixerRenderStatus::Rendered);
        CHECK(std::abs(signal.output.left.front() - 0.5F) < 2e-6F);

        auto replacement = candidate.Register();
        REQUIRE(replacement.HasValue());
        CHECK(candidate.registry.Find(candidate.entries.front().effect) == 72);
        CHECK_FALSE(candidate.registry.Revoke(2));
        CHECK(lifetime.TryUnload(2) == AudioExtensionUnload::InUse);
        auto next = std::move(replacement).Value();
        const auto swap = MF::Publish(runtime, signal.publication.staging, next);
        CHECK(lifetime.TryUnload(2) == AudioExtensionUnload::InUse);
        signal.voices[0].graphGeneration = 2;
        REQUIRE(runtime.Render(MF::Scope, &swap, signal.voices, signal.output.View()).generation == 2);
        CHECK(observed.destroys == 0);
        CHECK(lifetime.TryUnload(2) == AudioExtensionUnload::InUse);
        REQUIRE(runtime.Reconcile().generation == 2);
        CHECK(observed.destroys == 1);
        CHECK_FALSE(observed.releasedEarly);
        CHECK(lifetime.TryUnload(2) == AudioExtensionUnload::Retired);
        observed.module = candidate.approval.moduleLease;
        MF::ShutDown(runtime, signal.output);
    }

    TEST_CASE("DSP shutdown keeps unacknowledged callback work pinned until detachment", "[audio][plugin][unload]") {
        Candidate candidate;
        auto lifetime = AudioExtensionLifetime::Create(2, std::move(candidate.approval.moduleLease)).Value();
        candidate.approval.moduleLease = lifetime.Pin(2).Value();
        auto registered = candidate.Register();
        REQUIRE(registered.HasValue());
        candidate.approval.moduleLease.reset();
        auto plan = std::move(registered).Value();
        auto runtime = MF::Runtime();
        auto staging = MF::Staging();
        const auto pending = MF::Publish(*runtime, staging, plan);
        REQUIRE(pending.sequence != 0);
        REQUIRE(candidate.registry.Revoke(2));
        runtime->Close();
        CHECK(runtime->CompleteShutdown(MF::Scope, false) == MixerRenderStatus::InvalidCommand);
        CHECK(lifetime.TryUnload(2) == AudioExtensionUnload::InUse);
        CHECK(observed.destroys == 0);
        REQUIRE(runtime->CompleteShutdown(MF::Scope, true) == MixerRenderStatus::Quiesced);
        CHECK(observed.destroys == 1);
        CHECK_FALSE(observed.releasedEarly);
        CHECK(lifetime.TryUnload(2) == AudioExtensionUnload::Retired);
    }

    TEST_CASE("DSP registration rejects missing authority and incompatible tables before module execution", "[audio][mixer][plugin]") {
        Candidate candidate;
        auto &table = candidate.entries[0].table;
        SECTION("No realtime approval") {
            candidate.approval.nativeRealtimeApproved = false;
        }
        SECTION("No code lease") {
            candidate.approval.moduleLease.reset();
        }
        SECTION("Aliasing pointer without an owner") {
            candidate.approval.moduleLease = std::shared_ptr<const void>{std::shared_ptr<const void>{}, &candidate};
        }
        SECTION("Foreign artifact") {
            ++candidate.module.artifactDigest[0];
        }
        SECTION("Foreign descriptor") {
            ++candidate.module.descriptorDigest[0];
        }
        SECTION("Wrong activation") {
            ++candidate.identity.catalogRevision;
        }
        SECTION("Truncated table") {
            --table.size;
        }
        SECTION("Unknown major") {
            ++table.major;
        }
        SECTION("Unknown minor") {
            ++table.minor;
        }
        SECTION("Reserved fields") {
            ++table.reserved;
        }
        SECTION("Unknown guarantee") {
            table.guarantees |= 16;
        }
        SECTION("Blocking permitted") {
            table.guarantees &= ~HORO_AUDIO_DSP_NO_BLOCKING;
        }
        SECTION("No process function") {
            table.process = nullptr;
        }
        SECTION("Duplicate contribution") {
            candidate.entries.push_back({71, MF::IdOf<AudioEffectId>(21), table});
        }
        SECTION("Duplicate effect") {
            candidate.entries.push_back({72, MF::IdOf<AudioEffectId>(20), table});
        }
        REQUIRE(candidate.Register().HasError());
        CHECK_FALSE(candidate.registry.Find(candidate.entries[0].effect));
        CHECK(observed.prepares == 0);
        CHECK(observed.calls == 0);
    }

    TEST_CASE("DSP graph admission applies actual mixer limits before preparing external state", "[audio][mixer][plugin]") {
        Candidate candidate;
        auto &table = candidate.entries[0].table;
        SECTION("Sample rate") {
            table.sampleRate = 44'100;
        }
        SECTION("Channel roles") {
            table.channels = 1;
        }
        SECTION("Selected frame count") {
            table.maximumFrames = 15;
        }
        SECTION("Excessive state") {
            table.stateBytes = MaximumAudioDSPStateBytes + 1;
        }
        SECTION("Scratch") {
            candidate.profile.maximumScratchBytes = 63;
        }
        SECTION("Latency compensation unavailable") {
            table.latencyFrames = 1;
        }
        SECTION("Tail") {
            table.tailFrames = MaximumAudioDSPTailFrames + 1;
        }
        SECTION("Work") {
            table.maximumOperationsPerFrame = std::numeric_limits<std::uint32_t>::max();
        }
        REQUIRE(candidate.Register().HasError());
        CHECK_FALSE(candidate.registry.Find(candidate.entries[0].effect));
        CHECK(observed.prepares == 0);
    }

    TEST_CASE("Control probes reject invalid output and release the provisional instance", "[audio][mixer][plugin]") {
        Candidate candidate;
        observed.behavior = GENERATE(Behavior::Failed, Behavior::Short, Behavior::ExcessWork, Behavior::ExcessTail, Behavior::NonFinite,
                                     Behavior::OverwritePadding, Behavior::OverwriteFullBlock, Behavior::OverwritePaddingWithNaN);
        REQUIRE(candidate.Register().HasError());
        CHECK_FALSE(candidate.registry.Find(candidate.entries[0].effect));
        CHECK(observed.prepares == 1);
        CHECK(observed.destroys == 1);
        CHECK_FALSE(observed.releasedEarly);
    }

    TEST_CASE("Failed DSP replacement preserves the previous catalog and its prepared graph", "[audio][mixer][plugin]") {
        Candidate candidate;
        auto prior = candidate.Register();
        REQUIRE(prior.HasValue());
        REQUIRE(candidate.registry.Find(candidate.entries[0].effect) == 71);
        REQUIRE(candidate.Register().HasError());
        ++candidate.module.activation;
        candidate.approval.identity = candidate.module;
        candidate.identity.catalogRevision = candidate.module.activation;
        candidate.entries[0].contribution = 72;
        candidate.entries.push_back({73, MF::IdOf<AudioEffectId>(21), candidate.table});
        candidate.asset.buses[1].effects.push_back(
            {candidate.entries[1].effect, MixerEffectKind::Gain, false, MixerGainEffectParameters{}});
        observed.rejectPreparation = 3;
        REQUIRE(candidate.Register().HasError());
        CHECK(observed.prepares == 3);
        CHECK(observed.destroys == 1);
        CHECK(candidate.registry.Find(candidate.entries[0].effect) == 71);
        CHECK_FALSE(candidate.registry.Find(candidate.entries[1].effect));
        auto plan = std::move(prior).Value();
        MF::Signal signal(plan, 0.25F);
        REQUIRE(signal.AdoptAndRender().status == MixerRenderStatus::Rendered);
        CHECK(std::abs(signal.output.left.front() - 0.5F) < 2e-6F);
        MF::ShutDown(*signal.publication.runtime, signal.output);
        CHECK(observed.destroys == 2);
    }

    TEST_CASE("DSP lease survives revocation through the final graph callback and paired destruction", "[audio][mixer][plugin]") {
        Candidate candidate;
        auto registered = candidate.Register();
        REQUIRE(registered.HasValue());
        CHECK(observed.resets == 1);
        candidate.entries[0].table.process = nullptr;
        REQUIRE(candidate.registry.Compile(candidate.asset, MF::Identity(2), candidate.profile).HasValue());
        candidate.approval.moduleLease.reset();
        REQUIRE_FALSE(candidate.registry.Revoke(1));
        REQUIRE(candidate.registry.Revoke(2));
        CHECK_FALSE(candidate.registry.Find(candidate.entries[0].effect));
        CHECK(candidate.registry.Compile(candidate.asset, MF::Identity(3), candidate.profile).HasError());
        CHECK_FALSE(observed.module.expired());

        auto plan = std::move(registered).Value();
        MF::Signal signal(plan, 0.25F);
        unsigned attempts{};
        const auto count = [](void *context, Safety::AudioCallbackAttempt) noexcept {
            ++*static_cast<unsigned *>(context);
        };
        MixerRenderResult result;
        const auto allocations = Allocations::Count();
        const auto frees = Allocations::FreeCount();
        {
            Safety::AudioCallbackSafetyScope scope{&attempts, count};
            result = signal.AdoptAndRender(7);
        }
        const auto allocated = Allocations::Count() - allocations;
        const auto freed = Allocations::FreeCount() - frees;
        REQUIRE(result.status == MixerRenderStatus::Rendered);
        CHECK(allocated == 0);
        CHECK(freed == 0);
        CHECK(attempts == 0);
        CHECK(std::abs(signal.output.right[6] - 0.5F) < 2e-6F);
        MF::ShutDown(*signal.publication.runtime, signal.output);
        CHECK(observed.module.expired());
        CHECK_FALSE(observed.releasedEarly);
        CHECK(observed.destroys == 2);
    }

    TEST_CASE("DSP activation is complete and cannot be replayed after revocation", "[audio][mixer][plugin]") {
        Candidate candidate;
        candidate.entries.push_back({72, MF::IdOf<AudioEffectId>(21), candidate.table});
        REQUIRE(candidate.Register().HasError());
        CHECK_FALSE(candidate.registry.Find(candidate.entries.front().effect));
        candidate.entries.pop_back();
        REQUIRE(candidate.Register().HasValue());
        REQUIRE(candidate.registry.Revoke(candidate.module.activation));
        CHECK(candidate.Register().HasError());
        CHECK_FALSE(candidate.registry.Find(candidate.entries.front().effect));
    }

    TEST_CASE("DSP bypass uses the host copy path without executing provider code", "[audio][mixer][plugin]") {
        Candidate candidate;
        candidate.asset.buses[1].effects.front().bypassed = true;
        auto registered = candidate.Register();
        REQUIRE(registered.HasValue());
        auto plan = std::move(registered).Value();
        MF::Signal signal(plan, 0.5F);
        const auto calls = observed.calls;
        REQUIRE(signal.AdoptAndRender().status == MixerRenderStatus::Rendered);
        CHECK(signal.output.left.front() == 0.5F);
        CHECK(observed.calls == calls);
        MF::ShutDown(*signal.publication.runtime, signal.output);
    }

    TEST_CASE("A live DSP fault silences the graph and closes new admission", "[audio][mixer][plugin]") {
        Candidate candidate;
        auto registered = candidate.Register();
        REQUIRE(registered.HasValue());
        auto plan = std::move(registered).Value();
        MF::Signal signal(plan, 1.0F);
        observed.behavior = Behavior::NonFinite;
        REQUIRE(signal.AdoptAndRender().status == MixerRenderStatus::DSPFault);
        CHECK(signal.output.left.front() == 0.0F);
        const auto calls = observed.calls;
        observed.behavior = Behavior::Gain;
        const auto repeated = signal.publication.runtime->Render(MF::Scope, nullptr, signal.voices, signal.output.View());
        CHECK(repeated.status == MixerRenderStatus::DSPFault);
        CHECK(observed.calls == calls);
        CHECK_FALSE(candidate.registry.Find(candidate.entries[0].effect));
        CHECK(candidate.registry.Compile(candidate.asset, MF::Identity(2), candidate.profile).HasError());
        MF::ShutDown(*signal.publication.runtime, signal.output);
    }

    namespace Streams = Horo::Audio::StreamingTests;

    /** @brief One host activation with no owning test reference outside its real lifetime barrier. */
    struct SharedActivation final {
        static constexpr AudioMediaFormatBinding Binding{AudioContainerIds::Ogg, AudioCodecIds::Vorbis, std::nullopt};
        std::weak_ptr<Streams::PackageFixture> owner;
        std::shared_ptr<AudioExtensionLifetime> lifetime;
        AudioRuntimeDecoderCapability decoder;

        explicit SharedActivation(const std::uint64_t generation) {
            auto module = std::make_shared<Streams::PackageFixture>();
            owner = module;
            lifetime = std::make_shared<AudioExtensionLifetime>(AudioExtensionLifetime::Create(generation, module).Value());
            decoder = {1, Binding, {}, 16, false, true, generation, lifetime, BorrowedCallbackContext{module.get()}, &Streams::Open};
        }

        auto Codec() const {
            const std::array<AudioContainerDescriptor, 1> containers{{{Binding.container, "Ogg"}}};
            const std::array<AudioCodecDescriptor, 1> codecs{{{Binding.codec, "Vorbis", AudioCodecPayloadKind::Compressed}}};
            const std::array bindings{Binding};
            const auto formats = AudioMediaFormatRegistry::Create({containers, codecs, bindings}).Value();
            return AudioCodecProvider::Create(formats, {.runtime = decoder});
        }

        static AudioStreamRequest Request() {
            auto request = Streams::Request();
            request.decoder.codec = Binding.codec;
            return request;
        }
    };

    enum class LastOwner {
        Mixer,
        Decoder,
        Spatial,
        Acoustic
    };

    TEST_CASE("One activation stays pinned until its last audio owner retires", "[audio][plugin][qualification]") {
        const auto last = GENERATE(LastOwner::Mixer, LastOwner::Decoder, LastOwner::Spatial, LastOwner::Acoustic);
        JobSystem jobs({.workerCount = 1});
        SharedActivation active{2};
        auto &barrier = *active.lifetime;
        auto service = AudioStreamingService::CreateLive(jobs).Value();
        const auto codec = active.Codec().Value();
        const auto handle = codec.Admit(*service, active.Binding, active.Request()).Value();
        REQUIRE(Streams::PumpUntil(*service, handle, 4));
        auto port = std::optional{service->RetainedRenderPort(handle).Value()};

        Candidate dsp;
        observed.module = active.owner;
        dsp.approval.moduleLease = barrier.Pin(2).Value();
        auto plan = dsp.Register().Value();
        dsp.approval.moduleLease.reset();
        MF::Signal signal(plan, 0.25F);
        REQUIRE(signal.AdoptAndRender().status == MixerRenderStatus::Rendered);
        auto &runtime = *signal.publication.runtime;
        REQUIRE(runtime.Reconcile().generation == 1);

        SpatialTests::SpatialFixture spatial;
        spatial.RequireAcoustics();
        spatial.offer.acousticOwner = barrier.Pin(2).Value();
        auto voice = std::optional{spatial.registry.Register(spatial.offer, spatial.profile).Value()};
        auto job = std::optional{spatial.registry.PinAcoustics(1).Value()};
        spatial.offer.acousticOwner.reset();
        REQUIRE(voice->Selected() == HrtfProviderId());
        REQUIRE(job->Capabilities());

        REQUIRE(dsp.registry.Revoke(2));
        REQUIRE(spatial.registry.Remove(1) == SpatialRemoval::Pending);
        REQUIRE(barrier.TryUnload(2) == AudioExtensionUnload::InUse);
        CHECK_FALSE(job->Capabilities());
        CHECK(codec.Admit(*service, active.Binding, active.Request()).HasError());
        CHECK(service->Retire(handle).HasError());
        Streams::CallbackBlock output;
        CHECK(output.Render(*port, 4).availableFrames == 4);

        const auto detachStream = [&] {
            port.reset();
            REQUIRE(service->Retire(handle).HasValue());
            REQUIRE(service->Snapshot().reservedBytes == 0);
        };
        if (last != LastOwner::Decoder)
            detachStream();
        if (last != LastOwner::Mixer)
            MF::ShutDown(runtime, signal.output);
        if (last != LastOwner::Spatial)
            voice.reset();
        if (last != LastOwner::Acoustic)
            job.reset();
        const bool spatialPending = voice || job;
        REQUIRE(spatial.registry.Remove(1) == (spatialPending ? SpatialRemoval::Pending : SpatialRemoval::Removed));
        REQUIRE(barrier.TryUnload(2) == AudioExtensionUnload::InUse);
        REQUIRE_FALSE(active.owner.expired());

        if (spatialPending) {
            voice.reset();
            job.reset();
            REQUIRE(spatial.registry.Remove(1) == SpatialRemoval::Removed);
        } else if (last == LastOwner::Mixer) {
            MF::ShutDown(runtime, signal.output);
        } else {
            detachStream();
        }
        CHECK(observed.destroys == 1);
        CHECK_FALSE(observed.releasedEarly);
        CHECK(active.owner.expired());
        CHECK(barrier.TryUnload(2) == AudioExtensionUnload::Retired);
    }

    /** @brief Exercise rejection both before preparation and after the candidate graph owns a live insert. */
    void RejectStagedDSP(Candidate &dsp, const SharedActivation &next) {
        auto module = dsp.module;
        module.activation = 3;
        auto identity = MF::Identity(2);
        identity.catalogRevision = 3;
        AudioDSPApproval approval{module, false, next.lifetime->Pin(3).Value()};
        SECTION("Denied DSP trust") {
            const auto rejected = dsp.registry.Register(approval, module, dsp.entries, dsp.asset, identity, dsp.profile);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == AudioErrors::ProviderUnavailable.code.Value());
            CHECK(observed.prepares == 1);
        }
        SECTION("An unbound contribution rolls back the prepared insert") {
            approval.nativeRealtimeApproved = true;
            auto entries = dsp.entries;
            entries.front().contribution = 72;
            entries.push_back({73, MF::IdOf<AudioEffectId>(21), dsp.table});
            const auto prior = observed.module;
            observed.module = next.owner;
            const auto rejected = dsp.registry.Register(approval, module, entries, dsp.asset, identity, dsp.profile);
            observed.module = prior;
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == AudioErrors::DspContractInvalid.code.Value());
            CHECK(observed.prepares == 2);
            CHECK(observed.destroys == 1);
            CHECK_FALSE(observed.releasedEarly);
            CHECK_FALSE(dsp.registry.Find(entries.back().effect));
            CHECK_FALSE(dsp.registry.Revoke(module.activation));
        }
    }

    void RejectStagedExtension(AudioStreamingService &service, SharedActivation &next, Candidate &dsp) {
        SpatialTests::SpatialFixture staged;
        staged.RequireAcoustics();
        staged.offer.acousticOwner = next.lifetime->Pin(3).Value();
        SECTION("A spatial or acoustic mismatch blocks publication after a decoder was prepared") {
            const auto pending = next.Codec().Value().Admit(service, next.Binding, next.Request()).Value();
            REQUIRE(Streams::PumpUntil(service, pending, 4));
            SECTION("Acoustic quota") {
                --staged.offer.acoustics->maximumOutstandingQueries;
            }
            SECTION("Spatial bank revision") {
                ++staged.profile.bankRevision;
            }
            REQUIRE(staged.registry.Register(staged.offer, staged.profile).HasError());
            REQUIRE(staged.registry.Prepare(1).HasError());
            REQUIRE(service.Retire(pending).HasValue());
        }
        SECTION("An incompatible codec discards a prepared spatial and acoustic registration") {
            auto voice = staged.registry.Register(staged.offer, staged.profile).Value();
            REQUIRE(voice.Selected() == HrtfProviderId());
            ++next.decoder.version;
            const auto codec = next.Codec();
            REQUIRE(codec.HasError());
            CHECK(codec.ErrorValue().code.Value() == AudioErrors::OperationUnsupported.code.Value());
        }
        SECTION("DSP rejection discards both prepared families") {
            auto voice = staged.registry.Register(staged.offer, staged.profile).Value();
            REQUIRE(voice.Selected() == HrtfProviderId());
            const auto pending = next.Codec().Value().Admit(service, next.Binding, next.Request()).Value();
            REQUIRE(Streams::PumpUntil(service, pending, 4));
            RejectStagedDSP(dsp, next);
            REQUIRE(service.Retire(pending).HasValue());
        }
    }

    void CheckLiveSpatial(SpatialTests::SpatialFixture &live) {
        {
            auto voice = live.registry.Prepare(1);
            auto job = live.registry.PinAcoustics(1);
            REQUIRE(voice.HasValue());
            CHECK(voice.Value().Selected() == HrtfProviderId());
            REQUIRE(job.HasValue());
            REQUIRE(job.Value().Capabilities());
            CHECK(job.Value().Capabilities()->generation == 1);
        }
        REQUIRE(live.registry.Remove(1) == SpatialRemoval::Removed);
    }

    TEST_CASE("Failed staged extension leaves the published graph and stream intact", "[audio][plugin][qualification]") {
        JobSystem jobs({.workerCount = 1});
        auto service = AudioStreamingService::CreateLive(jobs).Value();
        SharedActivation current{2};
        const auto handle = current.Codec().Value().Admit(*service, current.Binding, current.Request()).Value();
        REQUIRE(Streams::PumpUntil(*service, handle, 4));
        const auto reserved = service->Snapshot().reservedBytes;
        Candidate dsp;
        observed.module = current.owner;
        dsp.approval.moduleLease = current.lifetime->Pin(2).Value();
        auto plan = dsp.Register().Value();
        dsp.approval.moduleLease.reset();
        MF::Signal signal(plan, 0.25F);
        REQUIRE(signal.AdoptAndRender().status == MixerRenderStatus::Rendered);
        auto &runtime = *signal.publication.runtime;
        REQUIRE(runtime.Reconcile().generation == 1);

        SpatialTests::SpatialFixture live;
        live.RequireAcoustics();
        live.offer.acousticOwner = current.lifetime->Pin(2).Value();
        REQUIRE(live.registry.Register(live.offer, live.profile).HasValue());
        live.offer.acousticOwner.reset();

        SharedActivation next{3};
        RejectStagedExtension(*service, next, dsp);
        REQUIRE(next.lifetime->TryUnload(3) == AudioExtensionUnload::Retired);
        CHECK(next.owner.expired());
        CheckLiveSpatial(live);
        CHECK(service->Snapshot().reservedBytes == reserved);
        CHECK(dsp.registry.Find(dsp.entries.front().effect) == 71);
        REQUIRE(runtime.Render(MF::Scope, nullptr, signal.voices, signal.output.View()).generation == 1);
        CHECK(std::abs(signal.output.left.front() - 0.5F) < 2e-6F);
        {
            auto port = service->RenderPort(handle).Value();
            Streams::CallbackBlock output;
            REQUIRE(output.Render(port, 4).availableFrames == 4);
            const std::array expected{1.0F, 2.0F, 3.0F, 4.0F};
            CHECK(output.left == expected);
            CHECK(output.right == expected);
        }
        REQUIRE(service->Retire(handle).HasValue());
        REQUIRE(dsp.registry.Revoke(2));
        MF::ShutDown(runtime, signal.output);
        CHECK(current.lifetime->TryUnload(2) == AudioExtensionUnload::Retired);
    }
}  // namespace
