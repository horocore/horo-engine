#include "Horo/Audio/AudioRaycastOcclusion.h"
#include "Horo/Audio/EnvironmentReverb.h"
#include "MixerTestFixture.h"

#include <catch2/catch_approx.hpp>

namespace {
    namespace MF = Horo::Tests::MixerFixture;
    using Acoustic = AudioAcousticStatus;
    using Automation = AudioAutomationStatus;
    const AudioAcousticSourceHandle source{MF::Owner, 2, 1};
    const AudioAcousticListenerHandle listener{MF::Owner, 4, 1};
    const AudioAcousticMaterialReference wall{Assets::AssetId::FromBytes({19}), 7};
    const AudioSpatialIdentity emitter{MF::Scope.scene, source.slot, source.generation};
    const AudioSpatialIdentity ears{MF::Scope.scene, listener.slot, listener.generation};

    /** @brief The only blocker has uniform energy transmission. This fixture uses its corresponding amplitude gain. */
    AudioAcousticMaterialTable WallTable() {
        AudioAcousticProperties properties;
        properties.fill({1000, 2500});
        const auto payload = CookAudioAcousticMaterial(wall.asset, properties);
        REQUIRE(payload.HasValue());
        const std::array bindings{AudioAcousticMaterialBinding{wall, payload.Value()}};
        auto table = AudioAcousticMaterialTable::Prepare(bindings, bindings.size());
        REQUIRE(table.HasValue());
        return std::move(table).Value();
    }

    float WallGain(const AudioAcousticMaterialTable &materials) {
        const auto result = materials.Lookup(wall);
        REQUIRE(result.status == AudioAcousticMaterialStatus::Contributed);
        REQUIRE(result.properties.has_value());
        return std::sqrt(static_cast<float>(result.properties->front().transmission) / AudioAcousticUnity);
    }

    struct Doorway final : IAudioOcclusionQueryPhase {
        bool available{true};
        std::uint32_t traces{};
        AudioAcousticQueryId last;

        bool IsCurrent(const AudioAcousticProviderId, const std::uint64_t generation, const std::uint64_t) const noexcept override {
            return available && generation == 1;
        }

        void Trace(const std::span<const AudioAcousticQuery> queries, const std::span<AudioRaycastHit> hits) noexcept override {
            for (std::size_t index = 0; index < queries.size(); ++index) {
                ++traces;
                last = queries[index].id;
                if (queries[index].input.listenerPosition.x < 0 && queries[index].input.sourcePosition.x > 0)
                    hits[index] = {last, AudioRaycastState::Blocked, wall};
            }
        }
    };

    /** @brief Independent scene with a dedicated occludable source, filter, send and wet-only return. */
    EnvironmentReverb BuildPath() {
        auto asset = MF::Asset();
        asset.buses[1].effects.push_back(
            {MF::IdOf<AudioEffectId>(22), MixerEffectKind::LowPass, false, MixerFilterEffectParameters{18000}});
        asset.buses[2].role = MixerBusRole::Return;
        asset.buses[2].effects.push_back(
            {MF::IdOf<AudioEffectId>(23), MixerEffectKind::Reverb, false, MixerReverbEffectParameters{0.5F, 0.1F, 1}});
        const auto route = MF::IdOf<AudioRouteId>(99);
        asset.routes.push_back({route, asset.buses[1].id, asset.buses[2].id, MixerRouteKind::Send, MixerSendTap::PostFader, -20});
        auto result = CompileEnvironmentReverb(asset, MF::Identity(), MF::Profile(), route);
        REQUIRE(result.HasValue());
        return std::move(result).Value();
    }

    EnvironmentRegion Region(const std::uint32_t slot, const AudioZoneSubject subject, const EnvironmentPreset preset,
                             const std::uint64_t update, const float distance) {
        const AudioZoneShapeHandle shape{MF::Owner, slot, 1};
        const AudioZoneRegion region{MF::IdOf<AudioZoneId>(slot), {}, shape, subject, static_cast<std::int32_t>(slot), 2, {}};
        return {{region, shape, subject, subject == AudioZoneSubject::Source ? emitter : ears, update, distance}, preset};
    }

    struct Scene {
        AudioAcousticMaterialTable materials = WallTable();
        AudioRaycastOcclusion rays{MF::Owner, WallGain(materials)};
        AudioAcousticReport report;
        AudioZoneReport overlay;
        Doorway doorway;
        EnvironmentReverb path = BuildPath();
        AudioSampleClock clock{MF::Owner, MF::Scope.epoch, 4, 5, 0, 48000, {}};
        AudioParameterAutomation engine{clock, MF::Scope.scene};
        std::array<AudioAutomationParameter, 3> lanes{path.bindings[0], path.bindings[1], path.bindings[0]};
        std::unique_ptr<MixerGraphRuntime> mixer = MF::Runtime();
        AudioCommandStaging staging = MF::Staging();
        MF::Block input, output;
        std::array<MixerVoiceInput, 1> voices{MF::Voice(*path.plan, input)};
        AudioCommandRecord swap;
        std::uint64_t request{1};
        float lastSample{};

        Scene() {
            REQUIRE(rays.ConfigureProvider({1, MF::IdOf<AudioAcousticProviderId>(6), 1, {true}, 1, 1, 4}) == Acoustic::Ok);
            REQUIRE(rays.BindSource(source) == Acoustic::Ok);
            lanes[2].address.kind = AudioParameterTargetKind::Bus;
            lanes[2].address.send = {};
            lanes[2].initialValue = 1;
            for (const auto &lane : lanes)
                REQUIRE(engine.Bind(lane) == Automation::Ok);
            REQUIRE(engine.Seal() == Automation::Ok);
            REQUIRE(path.plan->BindAutomation(lanes).HasValue());
            input.Fill(0.25F);
            swap = MF::Publish(*mixer, staging, path.plan);
        }

        ~Scene() {
            mixer->Close();
            static_cast<void>(mixer->CompleteShutdown(MF::Scope, true));
        }

        void Tick(const std::uint64_t update, const bool issue = true) {
            const AudioAcousticQueryInput segment{source, listener, {1, 0, 0}, {-1, 0, 0}, AudioAcousticFeature::Occlusion, update, 2};
            const std::array candidates{AudioAcousticCandidate{segment, 255}};
            const auto admitted = std::span(candidates).first(issue ? 1 : 0);
            REQUIRE(rays.Advance({update, update * 10, listener, {1, 1, 2, 2}, {}, admitted}, report) == Acoustic::Ok);
        }

        /** @brief Schedule all three parameters at one exact sample boundary without exposing ray work to the mixer. */
        ScheduledAudioCommandBatch Stage(const std::uint64_t update, const std::size_t activeRegions) {
            const std::array regions{Region(1, AudioZoneSubject::Source, EnvironmentPreset::Indoor, update, 0),
                                     Region(2, AudioZoneSubject::Listener, EnvironmentPreset::Underwater, update, 1)};
            const auto current = rays.Current(source, listener);
            REQUIRE(current.has_value());
            const EnvironmentTransition transition{clock,   MF::Scope.scene,
                                                   emitter, ears,
                                                   update,  std::span(regions).first(activeRegions),
                                                   {},      request,
                                                   32,      AudioAutomationCurve::Linear};
            ScheduledAudioCommandBatch batch;
            REQUIRE(path.Prepare(transition, batch, &overlay) == AudioZoneStatus::Ok);
            REQUIRE(batch.commandCount == 2);
            REQUIRE(overlay.targetCount == 2);
            CHECK(overlay.layerCount == activeRegions);
            CHECK(overlay.controlUpdate == update);
            for (std::size_t i = 0; i < overlay.targetCount; ++i) {
                const auto &ramp = std::get<AudioAutomateParameterCommand>(batch.commands[i].payload).request;
                CHECK(overlay.targets[i].address == ramp.address);
                CHECK(overlay.targets[i].value == ramp.targetValue);
            }
            request += batch.commandCount;
            const AudioParameterAutomationRequest gain{lanes[2].address,  request++, clock.generation, clock.discontinuityRevision,
                                                       clock.sampleFrame, 32,        current->gain,    AudioAutomationCurve::Linear};
            batch.commands[batch.commandCount++] = {MF::Scope, AudioAutomateParameterCommand{gain}};
            REQUIRE(engine.ApplyBatch(batch) == Automation::Ok);
            return batch;
        }

        /** @brief Verify actual output continuity before the first delayed reflection reaches the return. */
        void Render() {
            const auto allocations = Horo::Tests::AllocationProbe::Count();
            const auto frees = Horo::Tests::AllocationProbe::FreeCount();
            const auto result =
                mixer->RenderAutomated(MF::Scope, clock.sampleFrame ? nullptr : &swap, voices, output.View(), {engine, clock});
            const auto after = Horo::Tests::AllocationProbe::Count();
            const auto freed = Horo::Tests::AllocationProbe::FreeCount();
            REQUIRE(result.status == MixerRenderStatus::Rendered);
            CHECK(after == allocations);
            CHECK(freed == frees);
            float peakDelta{};
            for (std::size_t frame = 0; frame < output.left.size(); ++frame) {
                const auto sample = output.left[frame];
                REQUIRE(std::isfinite(sample));
                REQUIRE(sample == output.right[frame]);
                if (clock.sampleFrame + frame >= 4)
                    peakDelta = std::max(peakDelta, std::abs(sample - lastSample));
                lastSample = sample;
            }
            CHECK(peakDelta <= 0.25F * lanes[2].maximumSampleDelta);
            clock.sampleFrame += 16;
            REQUIRE(engine.Advance(clock) == Automation::Ok);
        }

        void Check(const float send, const float cutoff, const float gain) const {
            std::array expected{send, cutoff, gain};
            for (std::size_t i = 0; i < lanes.size(); ++i) {
                float actual{};
                REQUIRE(engine.Value(lanes[i].address, actual) == Automation::Ok);
                CHECK(actual == Catch::Approx(expected[i]));
            }
            CHECK(lastSample == Catch::Approx(0.25F * gain).margin(0.003F));
        }

        void Enter() {
            Tick(1);
            REQUIRE(rays.QueryPhysics(doorway) == Acoustic::Ok);
            CHECK(doorway.last == report.queries.front().query.id);
            Tick(2);
            REQUIRE(report.results[0].status == Acoustic::Ok);
            const auto current = rays.Current(source, listener);
            REQUIRE(current.has_value());
            CHECK(materials.Lookup(current->hit.material).status == AudioAcousticMaterialStatus::Contributed);
            CHECK(current->gain == 0.75F);
            CHECK(current->ray.id == current->hit.query);
            CHECK(current->ray.id == doorway.last);
            CHECK(current->ray.input.listenerPosition.x == -1);
            CHECK(current->ray.input.sourcePosition.x == 1);
            CHECK(current->reason == Acoustic::Ok);
            CHECK(current->ageUpdates == 1);
            Stage(2, 2);
            Render();
            Check(0.30F, 13725, 0.875F);
        }
    };
}  // namespace

TEST_CASE("Material occlusion and overlapping zones release smoothly through mixer automation during provider loss",
          "[audio][environment][qualification]") {
    Scene scene;
    scene.Enter();
    scene.Render();
    scene.Check(0.5F, 9450, 0.75F);
    const auto pending = scene.report.queries.front().query.id;
    scene.doorway.available = false;
    CHECK(scene.rays.QueryPhysics(scene.doorway) == Acoustic::ProviderUnavailable);
    scene.Tick(3, false);
    REQUIRE(scene.report.timedOutCount == 1);
    CHECK(scene.report.timedOut.front() == pending);
    CHECK(scene.report.oldestValueAgeMilliseconds == 20);
    CHECK(scene.report.deadlineMisses == 1);
    CHECK(scene.report.activeQueries == 0);
    const auto fading = scene.rays.Current(source, listener);
    REQUIRE(fading.has_value());
    CHECK(fading->reason == Acoustic::TimedOut);
    CHECK_FALSE(fading->ray.id.IsValid());
    CHECK(fading->ageUpdates == 0);
    CHECK(fading->remainingUpdates == 1);
    scene.Stage(3, 1);
    scene.Render();
    scene.Check(0.425F, 13725, 0.8125F);
    scene.Tick(4, false);
    scene.Stage(4, 0);
    scene.Render();
    scene.Check(0.2625F, 15862.5F, 0.90625F);
    scene.Render();
    scene.Check(0.1F, 18000, 1);
    CHECK(scene.doorway.traces == 1);
}

TEST_CASE("Skipped acoustic ticks cannot deepen a stale ramp or leak pending environment work into a reloaded scene",
          "[audio][environment][qualification]") {
    Scene scene;
    scene.Enter();
    REQUIRE(scene.rays.QueryPhysics(scene.doorway) == Acoustic::Ok);
    scene.Tick(6);
    REQUIRE(scene.report.timedOutCount == 1);
    CHECK(scene.report.results[0].status == Acoustic::QueryStale);
    const auto recovered = scene.rays.Current(source, listener);
    REQUIRE(recovered.has_value());
    CHECK(recovered->gain == 1);
    CHECK(recovered->reason == Acoustic::TimedOut);
    CHECK_FALSE(recovered->ray.id.IsValid());
    CHECK_FALSE(recovered->hit.material);
    const auto retained = scene.Stage(6, 0);
    scene.Render();
    scene.Check(0.20F, 15862.5F, 0.9375F);
    REQUIRE(scene.rays.RetireSource(source) == Acoustic::Ok);
    REQUIRE(scene.engine.Apply({MF::Scope, AudioSceneUnloadCommand{}}) == Automation::Ok);
    CHECK_FALSE(scene.rays.Current(source, listener));
    CHECK(scene.engine.ApplyBatch(retained) == Automation::Closed);
    scene.output.Fill(1);
    const auto outcome = scene.mixer->RenderAutomated(MF::Scope, nullptr, scene.voices, scene.output.View(), {scene.engine, scene.clock});
    CHECK(outcome.status == MixerRenderStatus::InvalidEpoch);
    CHECK(std::ranges::all_of(scene.output.left, [](const float value) {
        return value == 0;
    }));
    CHECK(std::ranges::all_of(scene.output.right, [](const float value) {
        return value == 0;
    }));
    auto replacement = MF::Scope.scene;
    ++replacement.generation;
    auto clock = scene.clock;
    clock.sampleFrame = retained.target.sampleFrame;
    AudioParameterAutomation fresh(clock, replacement);
    for (const auto &lane : scene.lanes)
        REQUIRE(fresh.Bind(lane) == Automation::Ok);
    REQUIRE(fresh.Seal() == Automation::Ok);
    CHECK(fresh.ApplyBatch(retained) == Automation::StaleClock);
}

TEST_CASE("Occlusion recovers during the release ramp without replaying the old material hit", "[audio][environment][qualification]") {
    Scene scene;
    scene.Enter();
    const auto expired = scene.report.queries.front().query.id;
    scene.doorway.available = false;
    REQUIRE(scene.rays.QueryPhysics(scene.doorway) == Acoustic::ProviderUnavailable);
    scene.Tick(3);
    REQUIRE(scene.report.timedOutCount == 1);
    CHECK(scene.report.timedOut.front() == expired);
    const auto releasing = scene.rays.Current(source, listener);
    REQUIRE(releasing);
    CHECK_FALSE(releasing->hit.material);
    CHECK(releasing->remainingUpdates == 1);
    scene.Stage(3, 0);
    scene.Render();
    scene.Check(0.20F, 15862.5F, 0.875F);

    scene.doorway.available = true;
    REQUIRE(scene.rays.QueryPhysics(scene.doorway) == Acoustic::Ok);
    REQUIRE(scene.doorway.last != expired);
    scene.Tick(4, false);
    const auto restored = scene.rays.Current(source, listener);
    REQUIRE(restored);
    CHECK(restored->reason == Acoustic::Ok);
    CHECK(restored->hit.query == scene.doorway.last);
    CHECK(restored->hit.material == wall);
    CHECK(restored->gain == 0.6875F);
    scene.Stage(4, 2);
    scene.Render();
    scene.Check(0.35F, 12656.25F, 0.78125F);
    scene.Render();
    scene.Check(0.5F, 9450, 0.6875F);
}
