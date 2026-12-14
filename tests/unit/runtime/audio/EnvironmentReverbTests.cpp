#include "Horo/Audio/EnvironmentReverb.h"
#include "MixerTestFixture.h"

#include <catch2/catch_approx.hpp>
#include <numbers>

namespace {
    namespace MF = Horo::Tests::MixerFixture;

    const auto send = MF::IdOf<AudioRouteId>(80);
    const AudioSpatialIdentity source{MF::Scope.scene, 2, 1};
    const AudioSpatialIdentity listener{MF::Scope.scene, 3, 5};

    MixerAssetSchema Asset() {
        auto asset = MF::Asset();
        asset.buses[1].effects.push_back(
            {MF::IdOf<AudioEffectId>(20), MixerEffectKind::LowPass, false, MixerFilterEffectParameters{18000}});
        asset.buses[2].role = MixerBusRole::Return;
        asset.buses[2].effects.push_back(
            {MF::IdOf<AudioEffectId>(21), MixerEffectKind::Reverb, false, MixerReverbEffectParameters{0.25F, 0.1F, 1}});
        asset.routes.push_back({send, asset.buses[1].id, asset.buses[2].id, MixerRouteKind::Send, MixerSendTap::PostFader, -20});
        return asset;
    }

    EnvironmentReverb Compile() {
        auto result = CompileEnvironmentReverb(Asset(), MF::Identity(), MF::Profile(), send);
        REQUIRE(result.HasValue());
        return std::move(result).Value();
    }

    EnvironmentRegion Region(const EnvironmentPreset preset, const AudioZoneSubject subject = AudioZoneSubject::Listener) {
        const AudioZoneShapeHandle shape{MF::Owner, 3, 1};
        const AudioZoneRegion region{MF::IdOf<AudioZoneId>(7), {}, shape, subject, 1, 2, {}};
        return {{region, shape, subject, subject == AudioZoneSubject::Source ? source : listener, 3, 0}, preset};
    }

    EnvironmentTransition Transition(const EnvironmentRegion &region) {
        const AudioSampleClock clock{.owner = MF::Owner,
                                     .epoch = MF::Scope.epoch,
                                     .generation = 4,
                                     .discontinuityRevision = 5,
                                     .sampleRate = 48000,
                                     .observedAt = {}};
        return {clock, MF::Scope.scene, source, listener, 3, {&region, 1}, {}, 1, 32, AudioAutomationCurve::Smoothstep};
    }

    float Target(const ScheduledAudioCommandBatch &batch, const std::size_t index) {
        return std::get<AudioAutomateParameterCommand>(batch.commands[index].payload).request.targetValue;
    }

    struct Impulse {
        float direct{};
        float tail{};
    };

    Impulse Render(const EnvironmentPreset preset, const float boost = 0) {
        auto control = Compile();
        auto region = Region(preset);
        auto transition = Transition(region);
        transition.acoustic =
            AudioAcousticAppliedValue{{MF::Owner, 2, 1}, {MF::Owner, 3, 5}, AudioAcousticFeature::EnvironmentSend, boost, 1};
        AudioParameterAutomation automation{transition.clock, MF::Scope.scene};
        for (const auto &binding : control.bindings)
            REQUIRE(automation.Bind(binding) == AudioAutomationStatus::Ok);
        REQUIRE(automation.Seal() == AudioAutomationStatus::Ok);
        REQUIRE(control.plan->BindAutomation(control.bindings).HasValue());

        auto runtime = MF::Runtime();
        auto staging = MF::Staging();
        MF::Block input, output;
        const std::array voices{MF::Voice(*control.plan, input)};
        const auto swap = MF::Publish(*runtime, staging, control.plan);
        ScheduledAudioCommandBatch batch;
        REQUIRE(control.Prepare(transition, batch) == AudioZoneStatus::Ok);
        REQUIRE(automation.ApplyBatch(batch) == AudioAutomationStatus::Ok);
        Impulse impulse;
        for (std::uint64_t frame = 0; frame < 800; frame += 16) {
            input.left[0] = frame == 32 ? 1.0F : 0.0F;
            input.right[8] = frame == 0 || frame == 96 ? 1.0F : 0.0F;
            transition.clock.sampleFrame = frame;
            if (frame == 64) {
                transition.regions = {};
                transition.acoustic.reset();
                transition.firstRequestId += batch.commandCount;
                ++transition.controlUpdate;
                REQUIRE(control.Prepare(transition, batch) == AudioZoneStatus::Ok);
                REQUIRE(automation.Advance(transition.clock) == AudioAutomationStatus::Ok);
                REQUIRE(automation.ApplyBatch(batch) == AudioAutomationStatus::Ok);
            }
            const auto allocations = Horo::Tests::AllocationProbe::Count();
            const auto frees = Horo::Tests::AllocationProbe::FreeCount();
            const auto result =
                runtime->RenderAutomated(MF::Scope, frame == 0 ? &swap : nullptr, voices, output.View(), {automation, transition.clock});
            const auto after = Horo::Tests::AllocationProbe::Count();
            const auto freed = Horo::Tests::AllocationProbe::FreeCount();
            REQUIRE(result.status == MixerRenderStatus::Rendered);
            CHECK(after == allocations);
            CHECK(freed == frees);
            if (frame == 0 || frame == 96) {
                // Sample eight is a quarter of the way through smoothstep. Sample 104 follows the completed exit.
                const float weight = frame == 0 && preset == EnvironmentPreset::Underwater ? 0.15625F : 0;
                const auto cutoff = std::lerp(18000.0F, 900.0F, weight);
                CHECK(output.right[8] == Catch::Approx(1.0 - std::exp(-2.0 * std::numbers::pi * cutoff / 48000)));
            }
            if (frame == 32)
                impulse.direct = output.left[0];
            if (frame > 500)
                for (const float sample : output.left)
                    impulse.tail += std::abs(sample);
        }
        MF::ShutDown(*runtime, output);
        return impulse;
    }
}  // namespace

TEST_CASE("Environment sends render one dry impulse and a delayed wet return through the automated graph", "[audio][mixer][environment]") {
    const auto outdoor = Render(EnvironmentPreset::Outdoor);
    const auto indoor = Render(EnvironmentPreset::Indoor);
    const auto boosted = Render(EnvironmentPreset::Indoor, 0.5F);
    const auto submerged = Render(EnvironmentPreset::Underwater);
    CHECK(outdoor.direct > 0.85F);
    CHECK(outdoor.tail == 0);
    CHECK(indoor.direct == outdoor.direct);
    CHECK(indoor.tail > 0);
    CHECK(boosted.direct == indoor.direct);
    CHECK(boosted.tail == Catch::Approx(indoor.tail * 0.675F / 0.35F));
    CHECK(submerged.direct < indoor.direct * 0.2F);
    CHECK(submerged.tail > 0);
}

TEST_CASE("Environment presets distinguish listener low-pass regions from source sends and restore authored defaults",
          "[audio][mixer][environment]") {
    auto control = Compile();
    auto region = Region(EnvironmentPreset::Underwater, AudioZoneSubject::Source);
    auto transition = Transition(region);
    ScheduledAudioCommandBatch batch;
    REQUIRE(control.Prepare(transition, batch) == AudioZoneStatus::Ok);
    REQUIRE(batch.commandCount == 2);
    CHECK(Target(batch, 0) == 0.65F);
    CHECK(Target(batch, 1) == 18000);
    region = Region(EnvironmentPreset::Underwater);
    region.sample.signedDistanceMetres = 1;
    REQUIRE(control.Prepare(transition, batch) == AudioZoneStatus::Ok);
    CHECK(Target(batch, 0) == Catch::Approx(0.375F));
    CHECK(Target(batch, 1) == 9450);
    transition.regions = {};
    REQUIRE(control.Prepare(transition, batch) == AudioZoneStatus::Ok);
    CHECK(Target(batch, 0) == Catch::Approx(0.1F));
    CHECK(Target(batch, 1) == 18000);
    transition.acoustic = AudioAcousticAppliedValue{{MF::Owner, 2, 1}, {MF::Owner, 3, 6}, AudioAcousticFeature::EnvironmentSend, 1, 1};
    CHECK(control.Prepare(transition, batch) == AudioZoneStatus::StaleObservation);
    transition.acoustic->listener.generation = 5;
    transition.acoustic->value = std::numeric_limits<float>::quiet_NaN();
    CHECK(control.Prepare(transition, batch) == AudioZoneStatus::StaleObservation);
    transition.acoustic->value = 1;
    transition.acoustic->feature = AudioAcousticFeature::Occlusion;
    CHECK(control.Prepare(transition, batch) == AudioZoneStatus::StaleObservation);
    CHECK(Target(batch, 0) == Catch::Approx(0.1F));
}

TEST_CASE("Environment compilation rejects disabled sends, bypass and duplicate dry paths", "[audio][mixer][environment]") {
    auto asset = Asset();
    SECTION("Send disabled") {
        asset.routes.back().enabled = false;
    }
    SECTION("Return bypassed") {
        asset.buses[2].effects.front().bypassed = true;
    }
    SECTION("Filter bypassed") {
        asset.buses[1].effects.front().bypassed = true;
    }
    SECTION("Parallel dry signal") {
        std::get<MixerReverbEffectParameters>(asset.buses[2].effects.front().parameters).mix = 0.5F;
    }
    SECTION("Cutoff outside profile") {
        std::get<MixerFilterEffectParameters>(asset.buses[1].effects.front().parameters).cutoffHz = 40000;
    }
    REQUIRE(CompileEnvironmentReverb(asset, MF::Identity(), MF::Profile(), send).HasError());
}

TEST_CASE("Only the automated send may feed its source into the environment return", "[audio][mixer][environment]") {
    auto asset = Asset();
    auto parallel = asset.routes.back();
    parallel.id = MF::IdOf<AudioRouteId>(81);
    parallel.gainDb = 0;
    bool supported{};
    SECTION("Parallel post-fader send bypasses outdoor silence") {}
    SECTION("Parallel pre-fader send also bypasses the source fader") {
        parallel.tap = MixerSendTap::PostInsertPreFader;
    }
    SECTION("Disabled routes carry no audio") {
        parallel.enabled = false;
        supported = true;
    }
    SECTION("A different source may share the return") {
        parallel.source = asset.buses[3].id;
        supported = true;
    }
    asset.routes.push_back(parallel);
    REQUIRE(ValidateMixerAssetSchema(asset, MF::Profile().schema).HasValue());
    CHECK(CompileEnvironmentReverb(asset, MF::Identity(), MF::Profile(), send).HasValue() == supported);
}
