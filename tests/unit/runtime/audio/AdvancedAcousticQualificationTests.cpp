#include "Horo/Audio/AcousticReflectionRenderer.h"
#include "Horo/Audio/AmbisonicDecoder.h"
#include "Horo/Audio/AudioAcousticDebug.h"
#include "MixerTestFixture.h"

#include <catch2/catch_approx.hpp>
#include <memory>
#include <utility>
#include <vector>

namespace {
    namespace MF = Horo::Tests::MixerFixture;
    using Status = AudioAcousticStatus;
    constexpr float Signal = 0.125F;
    constexpr float DelayLimit = 0.001F;
    constexpr std::uint32_t Frames = 16;

    struct Doorway final {
        AudioAcousticProviderId provider = MF::IdOf<AudioAcousticProviderId>(3);
        AudioAcousticRegionId region = MF::IdOf<AudioAcousticRegionId>(7);
        AudioRoomId hall = MF::IdOf<AudioRoomId>(1);
        AudioRoomId lobby = MF::IdOf<AudioRoomId>(2);
        std::array<AudioRoom, 2> rooms{{{hall}, {lobby}}};
        AudioPortal door{MF::IdOf<AudioPortalId>(5), hall, lobby, 2500};
        AudioRoomTopology topology{MF::Owner, MF::Scope.scene.slot};
        AudioRoomSnapshot snapshot;
        AudioAcousticGeometry geometry{topology};
        AudioAcousticGeometryStamp stamp{MF::Scope.scene, 1, provider, 1, 1};
        AudioAcousticQueryLedger ledger{MF::Owner};
        AudioAcousticCandidate candidate{{{MF::Owner, 1, 1}, {MF::Owner, 2, 1}, {}, {}, AudioAcousticFeature::Occlusion, 1, 2}};
        AudioAcousticPathReport report;
        AudioAcousticDebugSnapshot debug;
        AudioAcousticBake package;
        AudioAcousticProbeReading reading;
        AudioAcousticPathQuality quality{1, DelayLimit};
        std::uint64_t tick{};

        Doorway() {
            const AudioAcousticMaterialReference wall{Assets::AssetId::FromBytes({23}), 7};
            AudioAcousticProperties properties{};
            properties.fill({0, 0});
            properties[3].absorption = 7500;
            properties[5].absorption = 9375;
            const auto payload = CookAudioAcousticMaterial(wall.asset, properties);
            REQUIRE(payload.HasValue());
            const AudioAcousticMaterialBinding binding{wall, payload.Value()};
            const auto table = AudioAcousticMaterialTable::Prepare({&binding, 1}, 1);
            REQUIRE(table.HasValue());
            AudioAcousticRegion box{region, hall, {}, {343, 2400, 3300}};
            box.faces[0] = wall;
            auto bake = BakeAudioAcoustics({provider, 1, 1, 1, 512}, {&box, 1}, table.Value());
            REQUIRE(bake.HasValue());
            package = std::move(bake).Value();
            REQUIRE(package.bytes.size() <= 512);
            REQUIRE(topology.Update({stamp.scene, stamp.topologyRevision, rooms, {&door, 1}}, snapshot) == AudioRoomStatus::Ok);
            Reconcile(false);
            REQUIRE(ledger.ConfigureProvider({1, provider, 1, {true}, 1, 1, 2}) == Status::Ok);
            REQUIRE(ledger.BindSource(candidate.input.source) == Status::Ok);
        }

        void Reconcile(const bool blocked) {
            const AudioAcousticRegionBinding binding{region, package.identity, blocked};
            REQUIRE(geometry.Reconcile(stamp, {&binding, 1}) == AudioGeometryStatus::Ok);
        }

        std::weak_ptr<const void> Install() {
            const auto pending = geometry.Pending(region);
            REQUIRE(pending);
            const auto probe = ReadAudioAcousticProbe(package.bytes, package.identity, region);
            REQUIRE(probe);
            reading = {package.identity, *probe, tick * 10};
            const auto resource = std::make_shared<const AudioAcousticProbe>(*probe);
            REQUIRE(geometry.Install(*pending, package.bytes, resource) == AudioGeometryStatus::Ok);
            return resource;
        }

        void Advance(const bool issue, const std::span<const AudioAcousticPathResult> replies = {}) {
            candidate.input.controlUpdate = ++tick;
            const auto inputs = std::span(&candidate, issue ? 1U : 0U);
            const AudioAcousticPathUpdate update{tick, tick * 10, candidate.input.listener, {1, 1, 4, 2}, quality, replies, inputs};
            REQUIRE(AdvanceAudioAcousticPaths(ledger, update, report) == Status::Ok);
            if (issue)
                REQUIRE(report.control.queries[0].status == Status::Ok);
        }

        void Capture() {
            const AudioAcousticDebugInput input{stamp, snapshot, report, {&reading, 1}, {{}, package.bytes.size()}};
            REQUIRE(CaptureAudioAcousticDebug(geometry, input, debug) == AudioAcousticDebugStatus::Ok);
            REQUIRE(debug.cost.residentBytes == package.bytes.size());
        }

        // Synthetic single-edge provider response. The portal supplies energy, and the baked face supplies
        // time and spectral loss. The real geometry gate must independently suppress blocked or stale arrivals.
        AudioAcousticPathResult Response(const AudioAcousticQuery &query, const AudioRoomId listenerRoom) const {
            const auto &input = query.input;
            const AudioRoomObservation observation{stamp.scene, stamp.topologyRevision, input.controlUpdate, input.source, input.listener,
                                                   {&hall, 1},  {&listenerRoom, 1}};
            const auto route = topology.Resolve(input, observation);
            REQUIRE(route.transmission);
            const auto energy = static_cast<float>(*route.transmission);
            const auto &face = reading.probe.reflections[0];
            const auto amplitude = [&](const std::size_t band) {
                return std::sqrt(energy * face.energy[band] / AudioAcousticUnity);
            };
            AudioAcousticPathResult result{{query.id, provider, stamp.providerGeneration, input.source, input.listener, input.feature,
                                            AudioAcousticResultState::Value, 1 - energy},
                                           AudioAcousticPathState::Ready,
                                           {}};
            result.arrivals.count = 1;
            result.arrivals.paths[0] = {face.delayMicroseconds / 1'000'000.0F, {amplitude(0), amplitude(3), amplitude(5)}, {-1, 0, 0}};
            return result;
        }

        std::weak_ptr<const void> ReplaceProvider(const AudioAcousticPathResult &late) {
            const auto retired = stamp;
            ++stamp.providerGeneration;
            ++stamp.geometryRevision;
            REQUIRE(ledger.ConfigureProvider({1, provider, stamp.providerGeneration, {true}, 1, 1, 2}) == Status::Ok);
            Reconcile(false);
            const auto lease = Install();
            REQUIRE_FALSE(geometry.Retire(retired));

            Advance(true);
            const auto query = report.control.queries[0].query;
            const auto job = geometry.Begin(region, query);
            REQUIRE(job);
            // Deliver the previous provider's response first, while the sole query slot is occupied.
            const std::array replies{late, geometry.Project(*job, Response(query, hall))};
            Advance(false, replies);
            REQUIRE(report.results[0].status == Status::ProviderStale);
            REQUIRE(report.results[0].arrivals.count == 0);
            REQUIRE(report.results[1].status == Status::Ok);
            REQUIRE(report.control.fallbackCount == 0);
            Capture();
            REQUIRE(debug.rejectedResults == 1);
            REQUIRE(debug.sourceCount == 1);
            REQUIRE(debug.sources[0].direct.value == 0.0F);
            return lease;
        }

        void RoundTrip(const AudioRoomId listenerRoom, const bool repeat = false) {
            Advance(true);
            const auto query = report.control.queries[0].query;
            const auto job = geometry.Begin(region, query);
            REQUIRE(job);
            const auto reply = geometry.Project(*job, Response(query, listenerRoom));
            Advance(repeat, {&reply, 1});
            Capture();
            REQUIRE(debug.sourceCount == 1);
            REQUIRE(debug.sources[0].arrivals.count == report.results[0].arrivals.count);
        }
    };

    AudioAutomationParameter Lane(const std::uint64_t bus) {
        return {.address = {.kind = AudioParameterTargetKind::Bus,
                            .owner = MF::Owner,
                            .voice = {},
                            .bus = MF::IdOf<AudioBusId>(bus),
                            .send = {},
                            .effect = {},
                            .bindingGeneration = 1,
                            .parameter = MF::IdOf<AudioParameterId>(1)},
                .initialValue = 1,
                .maximumSampleDelta = 1.0F / (2 * Frames)};
    }

    struct Playback final {
        AudioSampleClock clock{MF::Owner, MF::Scope.epoch, 4, 5, 0, 48000, {}};
        AudioParameterAutomation automation{clock, MF::Scope.scene};
        std::array<AudioAutomationParameter, 2> lanes{Lane(2), Lane(3)};
        std::unique_ptr<MixerRenderPlan> plan = MF::Plan(MF::Asset());
        MF::Block direct, wet, output;
        std::array<MixerVoiceInput, 2> voices{MF::Voice(*plan, direct), MF::Voice(*plan, wet, 3, 2)};
        std::unique_ptr<MixerGraphRuntime> mixer = MF::Runtime();
        AudioCommandStaging staging = MF::Staging();
        AudioCommandRecord swap;
        std::uint64_t request{};
        float previousLeft{Signal};
        float previousRight{Signal};

        Playback() {
            for (const auto &lane : lanes)
                REQUIRE(automation.Bind(lane) == AudioAutomationStatus::Ok);
            REQUIRE(automation.Seal() == AudioAutomationStatus::Ok);
            REQUIRE(plan->BindAutomation(lanes).HasValue());
            direct.Fill(Signal);
            swap = MF::Publish(*mixer, staging, plan);
        }

        void Ramp(const AudioAcousticAppliedValue &directTarget, const bool indirect) {
            const std::array targets{1 - directTarget.value, indirect ? 1.0F : 0.0F};
            for (std::size_t index = 0; index < targets.size(); ++index) {
                const AudioParameterAutomationRequest change{lanes[index].address, ++request,
                                                             clock.generation,     clock.discontinuityRevision,
                                                             clock.sampleFrame,    Frames * directTarget.smoothingUpdates,
                                                             targets[index],       AudioAutomationCurve::Linear};
                REQUIRE(automation.Schedule(change) == AudioAutomationStatus::Ok);
            }
        }

        void Render(AcousticReflectionRenderer &reflections, AmbisonicDecoder &decoder) {
            alignas(64) std::array<std::array<float, Frames>, 4> samples{};
            const std::array planes{samples[0].data(), samples[1].data(), samples[2].data(), samples[3].data()};
            const std::array mono{direct.left.data()};
            const AudioPlanarBlockView source{ViewAudioChannelLayout(reflections.InputFormat().layout), 48000, mono, Frames, Frames};
            AudioPlanarBlockView field{ViewAudioChannelLayout(reflections.OutputFormat().layout), 48000, planes, Frames, Frames};
            auto stereo = wet.View();
            const auto before = Tests::AllocationProbe::Count();
            const auto frees = Tests::AllocationProbe::FreeCount();
            const auto reflected = reflections.Process(source, field);
            const auto decoded = decoder.Process(field, stereo);
            const auto mixed =
                mixer->RenderAutomated(MF::Scope, clock.sampleFrame ? nullptr : &swap, voices, output.View(), {automation, clock});
            const auto after = Tests::AllocationProbe::Count();
            const auto released = Tests::AllocationProbe::FreeCount();
            REQUIRE(before == after);
            REQUIRE(frees == released);
            REQUIRE(reflected.accepted);
            REQUIRE(decoded.accepted);
            REQUIRE(mixed.status == MixerRenderStatus::Rendered);
            float peak{};
            for (std::size_t i = 0; i < Frames; ++i) {
                REQUIRE(std::isfinite(output.left[i]));
                REQUIRE(std::isfinite(output.right[i]));
                peak = std::max({peak, std::abs(output.left[i] - previousLeft), std::abs(output.right[i] - previousRight)});
                previousLeft = output.left[i];
                previousRight = output.right[i];
            }
            REQUIRE(peak <= 2 * Signal * lanes[0].maximumSampleDelta);
            clock.sampleFrame += Frames;
            REQUIRE(automation.Advance(clock) == AudioAutomationStatus::Ok);
        }
    };

    void CheckRecovery(Doorway &scene, Playback &playback, AmbisonicDecoder &decoder, const AudioAcousticPathResult &late,
                       AcousticReflectionProfile profile, const AcousticReflectionCost &cost) {
        const auto lease = scene.ReplaceProvider(late);
        profile.maximumStateBytes = cost.stateBytes;
        profile.maximumTailFrames = cost.tailFrames;
        profile.maximumOperationsPerFrame = cost.operationsPerFrame;
        auto built = AcousticReflectionRenderer::Create(scene.report.results[1].arrivals, profile);
        REQUIRE(built.HasValue());
        auto renderer = std::move(built).Value();
        // Keep the wet return muted through propagation and filter settling on the existing mixer clock.
        for (unsigned block = 0; block < 36; ++block) {
            playback.Render(renderer, decoder);
            REQUIRE(playback.output.left == playback.direct.left);
            REQUIRE(playback.output.right == playback.direct.right);
        }
        playback.Ramp(scene.report.control.results[1].applied, true);
        for (unsigned block = 0; block < 3; ++block)
            playback.Render(renderer, decoder);
        const float reflected = Signal * (profile.quality == AcousticReflectionQuality::ThreeBand ? 1.0F : 0.5F);
        CHECK(playback.previousLeft == Catch::Approx(Signal + reflected * 0.75F));
        CHECK(playback.previousRight == Catch::Approx(Signal + reflected * 0.25F));
        REQUIRE_FALSE(lease.expired());
        REQUIRE(scene.geometry.Retire(scene.stamp));
        REQUIRE(lease.expired());
    }

    /** @brief Let one query expire, verify the fade to dry audio and return its rejected late reply. */
    AudioAcousticPathResult CheckTimeout(Doorway &scene, Playback &playback, AcousticReflectionRenderer &renderer,
                                         AmbisonicDecoder &decoder, const std::weak_ptr<const void> &lease) {
        const auto lost = scene.report.control.queries[0].query;
        scene.Advance(false);
        scene.Capture();
        REQUIRE(scene.debug.deadlineMisses == 1);
        REQUIRE(scene.debug.fallbackCount == 1);
        REQUIRE(scene.report.control.timedOut[0] == lost.id);
        REQUIRE(scene.geometry.Retire(scene.stamp));
        REQUIRE(lease.expired());
        playback.Ramp(scene.report.control.fallbacks[0].target, false);
        for (unsigned block = 0; block < 3; ++block)
            playback.Render(renderer, decoder);
        renderer.Reset();
        playback.Render(renderer, decoder);
        REQUIRE(playback.previousLeft == Signal);
        REQUIRE(playback.previousRight == Signal);
        const auto delayed = scene.Response(lost, scene.lobby);
        scene.Advance(false, {&delayed, 1});
        REQUIRE(scene.report.results[0].status == Status::QueryStale);
        REQUIRE(scene.report.results[0].arrivals.count == 0);
        REQUIRE(scene.report.control.fallbackCount == 0);
        return delayed;
    }

    TEST_CASE("An admitted diffraction response fades to neutral and recovers after provider replacement",
              "[audio][acoustic][qualification]") {
        for (const auto quality : {AcousticReflectionQuality::Broadband, AcousticReflectionQuality::ThreeBand}) {
            CAPTURE(quality);
            Doorway scene;
            const auto lease = scene.Install();
            scene.RoundTrip(scene.lobby, true);
            REQUIRE(scene.debug.sources[0].pathStatus == Status::Ok);
            REQUIRE(scene.debug.sources[0].direct.value == 0.75F);
            REQUIRE(scene.debug.sources[0].arrivals.paths[0].delaySeconds == DelayLimit);
            const bool shaped = quality == AcousticReflectionQuality::ThreeBand;
            const AcousticReflectionProfile profile{.sampleRate = 48000,
                                                    .maximumFrames = Frames,
                                                    .quality = quality,
                                                    .maximumStateBytes = 4096,
                                                    .maximumTailFrames = shaped ? 540U : 49U,
                                                    .maximumOperationsPerFrame = shaped ? 192U : 160U};
            auto built = AcousticReflectionRenderer::Create(scene.report.results[0].arrivals, profile);
            REQUIRE(built.HasValue());
            auto renderer = std::move(built).Value();
            REQUIRE(renderer.Cost().operationsPerFrame <= profile.maximumOperationsPerFrame);
            REQUIRE(renderer.Cost().tailFrames <= profile.maximumTailFrames);
            REQUIRE(renderer.Cost().stateBytes <= profile.maximumStateBytes);
            auto decode = AmbisonicDecoder::CreateSpeakers(
                {AmbisonicConvention::AcnSn3d, renderer.OutputFormat(), {48000, MF::Profile().outputLayout}, {}, Frames});
            REQUIRE(decode.HasValue());
            auto decoder = std::move(decode).Value();
            Playback playback;
            // Fade the unity wet bus down before the 48-frame arrival, then wait for the crossover to settle.
            REQUIRE(playback.automation.Schedule({playback.lanes[1].address, ++playback.request, 4, 5, 0, 32, 0,
                                                  AudioAutomationCurve::Linear}) == AudioAutomationStatus::Ok);
            for (unsigned block = 0; block < 36; ++block)
                playback.Render(renderer, decoder);
            playback.Ramp(scene.report.control.results[0].applied, true);
            for (unsigned block = 0; block < 3; ++block)
                playback.Render(renderer, decoder);
            const float reflected = Signal * (shaped ? 0.5F : 0.25F);
            CHECK(playback.previousLeft == Catch::Approx(Signal * 0.25F + reflected * 0.75F));
            CHECK(playback.previousRight == Catch::Approx(Signal * 0.25F + reflected * 0.25F));

            const auto delayed = CheckTimeout(scene, playback, renderer, decoder, lease);
            CheckRecovery(scene, playback, decoder, delayed, profile, renderer.Cost());
            MF::ShutDown(*playback.mixer, playback.output);
        }
    }

    TEST_CASE("Moving rooms and replacing a portal invalidates outstanding work before a dynamic blocker clears",
              "[audio][acoustic][qualification]") {
        Doorway scene;
        const auto lease = scene.Install();
        scene.RoundTrip(scene.hall);
        REQUIRE(scene.debug.sources[0].direct.value == 0);
        REQUIRE(scene.debug.sources[0].arrivals.paths[0].gains[1] == 0.5F);
        scene.Advance(true);
        const auto query = scene.report.control.queries[0].query;
        const auto pending = scene.Response(query, scene.lobby);
        REQUIRE(pending.occlusion.value == 0.75F);
        const auto oldStamp = scene.stamp;
        {
            const auto job = scene.geometry.Begin(scene.region, query);
            REQUIRE(job);
            scene.door.openness = 0;
            ++scene.stamp.topologyRevision;
            ++scene.stamp.geometryRevision;
            REQUIRE(scene.topology.Update({scene.stamp.scene, scene.stamp.topologyRevision, scene.rooms, {&scene.door, 1}},
                                          scene.snapshot) == AudioRoomStatus::Ok);
            scene.Reconcile(true);
            REQUIRE_FALSE(lease.expired());
            const auto canceled = scene.geometry.Project(*job, pending);
            scene.Advance(false, {&canceled, 1});
            scene.Capture();
            REQUIRE(scene.debug.sourceCount == 0);
            REQUIRE(scene.debug.rejectedResults == 1);
            REQUIRE(scene.debug.topology.portals[0].openness == 0);
            REQUIRE(scene.report.results[0].status == Status::Cancelled);
            REQUIRE_FALSE(scene.geometry.Retire(oldStamp));
        }
        REQUIRE(lease.expired());
        const auto replacement = scene.Install();
        scene.RoundTrip(scene.lobby);
        REQUIRE(scene.debug.sources[0].direct.value == 1);
        REQUIRE(scene.debug.sources[0].pathStatus == Status::ProviderUnavailable);
        REQUIRE(scene.debug.sources[0].arrivals.count == 0);
        ++scene.stamp.geometryRevision;
        scene.Reconcile(false);
        scene.RoundTrip(scene.hall);
        REQUIRE(scene.debug.sources[0].pathStatus == Status::Ok);
        REQUIRE(scene.debug.sources[0].direct.value == 0);
        REQUIRE(scene.debug.sources[0].arrivals.paths[0].gains[1] == 0.5F);
        REQUIRE_FALSE(replacement.expired());
        REQUIRE(scene.topology.Retire(scene.stamp.scene));
        REQUIRE_FALSE(scene.geometry.Pending(scene.region));
        REQUIRE(replacement.expired());
    }

    TEST_CASE("Damaged acoustic payload and restrictive path budgets retain only fresh direct occlusion",
              "[audio][acoustic][qualification]") {
        Doorway scene;
        auto damaged = scene.package.bytes;
        damaged.back() ^= 1;
        const auto ticket = scene.geometry.Pending(scene.region);
        REQUIRE(ticket);
        const auto copy = std::make_shared<const std::vector<std::uint8_t>>(damaged);
        REQUIRE(scene.geometry.Install(*ticket, damaged, copy) == AudioGeometryStatus::InvalidResource);
        REQUIRE(scene.geometry.Pending(scene.region) == ticket);
        scene.Advance(true);
        const auto query = scene.report.control.queries[0].query;
        const auto pending = scene.geometry.Begin(scene.region, query);
        REQUIRE(pending);
        REQUIRE(pending->Mode() == AudioGeometryMode::PendingBake);
        const auto lease = scene.Install();
        const auto late = scene.geometry.Project(*pending, scene.Response(query, scene.lobby));
        scene.Advance(false, {&late, 1});
        scene.Capture();
        REQUIRE(scene.debug.sourceCount == 1);
        REQUIRE(scene.debug.sources[0].direct.value == 0.75F);
        REQUIRE(scene.debug.sources[0].pathStatus == Status::ProviderUnavailable);
        for (const auto limit : {AudioAcousticPathQuality{0, DelayLimit}, AudioAcousticPathQuality{1, std::nextafter(DelayLimit, 0.0F)}}) {
            scene.quality = limit;
            scene.RoundTrip(scene.lobby);
            REQUIRE(scene.debug.sources[0].direct.value == 0.75F);
            REQUIRE(scene.debug.sources[0].pathStatus == Status::BudgetExceeded);
            REQUIRE(scene.debug.sources[0].arrivals.count == 0);
        }
        scene.quality = {1, DelayLimit};
        scene.RoundTrip(scene.lobby);
        REQUIRE(scene.debug.sources[0].arrivals.count == 1);
        REQUIRE(scene.debug.sources[0].arrivals.paths[0].gains[1] == 0.25F);
        REQUIRE_FALSE(lease.expired());
    }
}  // namespace
