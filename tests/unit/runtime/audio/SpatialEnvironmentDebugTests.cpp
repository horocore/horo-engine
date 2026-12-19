#include "AllocationProbe.h"
#include "Horo/Audio/SpatialEnvironmentDebug.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <type_traits>

namespace Horo::Audio {
    namespace {
        using Status = SpatialEnvironmentDebugStatus;
        static_assert(std::is_trivially_copyable_v<SpatialEnvironmentDebugSnapshot>);
        static_assert(sizeof(SpatialEnvironmentDebugSnapshot) <= 48 * 1024);

        struct Blocker final : IAudioOcclusionQueryPhase {
            std::size_t traces{};

            bool IsCurrent(AudioAcousticProviderId, std::uint64_t, std::uint64_t) const noexcept override {
                return true;
            }

            void Trace(std::span<const AudioAcousticQuery> queries, std::span<AudioRaycastHit> hits) noexcept override {
                ++traces;
                for (std::size_t index = 0; index < queries.size(); ++index)
                    hits[index] = {queries[index].id, AudioRaycastState::Blocked, {}};
            }
        };

        struct Room final {
            AudioRuntimeId owner = AudioRuntimeId::Create(12).Value();
            AudioSceneContextHandle scene{owner, 4, 3};
            AudioSpatialIdentity source{scene, 1, 2};
            AudioSpatialIdentity listener{scene, 2, 1};
            AudioAcousticListenerHandle ears{owner, listener.slot, listener.generation};
            AudioAcousticSourceHandle emitter{owner, source.slot, source.generation};
            AudioRaycastOcclusion rays{owner};
            Blocker wall;
            AudioZoneReport zones;
            SpatialVoiceDebugSnapshot spatial;
            SpatialEnvironmentDebug capture{scene, 5, 2};
            SpatialEnvironmentDebugSnapshot output;
            SpatialEnvironmentDebugPair pair{spatial, &rays, &zones};
            SpatialEnvironmentDebugUpdate update{scene, 5, 2, 11, {&pair, 1}};

            Room() {
                const auto provider = AudioAcousticProviderId::Create(8).Value();
                REQUIRE(rays.ConfigureProvider({1, provider, 2, {true}, 1, 1, 2}) == AudioAcousticStatus::Ok);
                REQUIRE(rays.BindSource(emitter) == AudioAcousticStatus::Ok);
                Tick(1);
                REQUIRE(rays.QueryPhysics(wall) == AudioAcousticStatus::Ok);
                Tick(2);
                spatial = Spatial(1);
                PrepareZones();
            }

            SpatialVoiceDebugSnapshot Spatial(const std::uint32_t slot) const {
                AudioSpatialFrame frame;
                frame.context = scene;
                frame.sequence = update.spatialSequence;
                frame.listenerCount = frame.sourceCount = 1;
                frame.sources[0].identity = {scene, slot, source.generation};
                frame.sources[0].motion.current.position = {3, 0, 0};
                frame.listeners[0].identity = listener;
                SpatialVoiceDebugRequest request{frame.sources[0].identity, listener, {}};
                request.settings.maximumDistance = 5;
                request.settings.innerConeRadians = 0;
                request.settings.outerConeRadians = Math::Pi;
                request.settings.outerConeGain = 0.25F;
                const auto plan = SpatialVoicePlan::Preflight(
                    {.requested = SpatialProviderId::Create(12).Value(),
                     .policy = SpatialVoicePolicy::AllowCoreStereoFallback,
                     .conversion = {AudioResamplerStage::ClipToMix, AudioResamplerQuality::Linear, 48000, 48000, 1, 32}});
                REQUIRE(plan.HasValue());
                const auto result = ExtractSpatialVoiceDebug(frame, request, plan.Value());
                REQUIRE(result.HasValue());
                return result.Value();
            }

            void Tick(const std::uint64_t tick) {
                AudioAcousticReport report;
                const AudioAcousticCandidate query{{emitter, ears, {3, 0, 0}, {}, AudioAcousticFeature::Occlusion, tick, 1}};
                const AudioAcousticUpdate batch{tick, tick * 10, ears, {1, 1, 1, 2}, {}, {&query, 1}};
                REQUIRE(rays.Advance(batch, report) == AudioAcousticStatus::Ok);
            }

            void PrepareZones() {
                AudioAutomationParameter send;
                send.address.kind = AudioParameterTargetKind::Send;
                send.address.bus = AudioBusId::Create(1).Value();
                send.address.send = AudioRouteId::Create(7).Value();
                send.address.parameter = AudioParameterId::Create(1).Value();
                send.address.bindingGeneration = 5;
                send.address.owner = owner;
                send.maximumSampleDelta = 0.125F;
                const AudioZoneTarget target{send.address, 1};
                const AudioZoneShapeHandle shape{owner, 1, 1};
                const AudioZoneRegion region{AudioZoneId::Create(1).Value(), {}, shape, AudioZoneSubject::Source, 1, 2, {&target, 1}};
                const AudioZoneSample sample{region, shape, region.subject, source, update.controlUpdate, 1};
                const AudioSampleClock clock{owner, 1, 2, 3, 0, 48000, {}};
                const AudioZoneTransition transition{clock,
                                                     scene,
                                                     source,
                                                     listener,
                                                     5,
                                                     update.controlUpdate,
                                                     {&sample, 1},
                                                     {&send, 1},
                                                     1,
                                                     8,
                                                     AudioAutomationCurve::Linear};
                ScheduledAudioCommandBatch batch;
                REQUIRE(PrepareAudioZoneTransition(transition, batch, &zones) == AudioZoneStatus::Ok);
            }
        };
    }  // namespace

    TEST_CASE("Spatial and environmental capture joins only the selected generations without executing another query",
              "[audio][spatial][debug]") {
        Room room;
        const auto second = room.Spatial(3);
        const std::array pairs{room.pair, SpatialEnvironmentDebugPair{second}};
        room.update.pairs = pairs;
        const auto allocations = Tests::AllocationProbe::Count();
        const auto frees = Tests::AllocationProbe::FreeCount();
        const auto result = room.capture.Capture(room.update, room.output);
        const auto after = Tests::AllocationProbe::Count();
        const auto released = Tests::AllocationProbe::FreeCount();
        REQUIRE(result == Status::Ok);
        CHECK(after == allocations);
        CHECK(released == frees);
        CHECK(room.wall.traces == 1);
        room.spatial = {};
        room.zones = {};
        REQUIRE(room.output.count == 2);
        const auto &row = room.output.pairs[0];
        CHECK(row.spatial.request.source == room.source);
        CHECK(row.spatial.request.listener == room.listener);
        CHECK(row.spatial.distanceGain == 0.5F);
        CHECK(row.spatial.directivityGain == Catch::Approx(0.25F));
        CHECK(row.spatial.provider.fallback);
        CHECK(row.spatial.provider.selected == CoreStereoProviderId());
        REQUIRE(row.occlusion);
        CHECK(row.occlusion->hit.state == AudioRaycastState::Blocked);
        CHECK(row.occlusion->ray.input.controlUpdate == 1);
        CHECK(row.occlusion->controlUpdate == 2);
        CHECK(row.occlusion->ageUpdates == 1);
        REQUIRE(row.zones);
        CHECK(row.zones->layers[0].coverage == 0.5);
        CHECK(row.zones->targets[0].address.send.Value() == 7);
        CHECK(row.zones->targets[0].value == 0.5F);
        CHECK(room.output.pairs[1].spatial.request.source.slot == 3);
        CHECK_FALSE(room.output.pairs[1].zones);
        CHECK_FALSE(room.output.pairs[1].occlusion);
    }

    TEST_CASE("Cadence gates fallback capture and empty pages clear the preceding overlay", "[audio][spatial][debug]") {
        Room room;
        REQUIRE(room.capture.Capture(room.update, room.output) == Status::Ok);
        room.Tick(3);
        room.update.controlUpdate = 3;
        REQUIRE(room.capture.Capture(room.update, room.output) == Status::Throttled);
        CHECK(room.output.controlUpdate == 2);
        room.Tick(4);
        room.update.controlUpdate = 4;
        room.PrepareZones();
        REQUIRE(room.capture.Capture(room.update, room.output) == Status::Ok);
        const auto &observed = room.output.pairs[0].occlusion;
        REQUIRE(observed);
        CHECK(observed->controlUpdate == 4);
        CHECK_FALSE(observed->ray.id.IsValid());
        CHECK(observed->reason == AudioAcousticStatus::TimedOut);
        room.update.controlUpdate = 6;
        CHECK(room.capture.Capture(room.update, room.output) == Status::InvalidOcclusion);
        CHECK(room.output.controlUpdate == 4);
        room.update.pairs = {};
        room.update.controlUpdate = 7;
        CHECK(room.capture.Capture(room.update, room.output) == Status::Throttled);
        room.update.controlUpdate = std::numeric_limits<std::uint64_t>::max();
        REQUIRE(room.capture.Capture(room.update, room.output) == Status::Ok);
        CHECK(room.output.count == 0);
        CHECK_FALSE(room.output.pairs[0].occlusion);
        room.update.controlUpdate = 1;
        CHECK(room.capture.Capture(room.update, room.output) == Status::Stale);
    }

    TEST_CASE("The page bound and the minimum interval are explicit and fail closed", "[audio][spatial][debug]") {
        Room room;
        SpatialEnvironmentDebug disabled(room.scene, 5, 0);
        CHECK(disabled.Capture(room.update, room.output) == Status::InvalidScope);
        const std::array pairs{room.pair, room.pair, room.pair, room.pair, room.pair};
        static_assert(pairs.size() == MaximumSpatialEnvironmentPairs + 1);
        room.update.pairs = pairs;
        CHECK(room.capture.Capture(room.update, room.output) == Status::Capacity);
        room.update.pairs = std::span(pairs).first(1);
        REQUIRE(room.capture.Capture(room.update, room.output) == Status::Ok);
        room.update.controlUpdate += 2;
        --room.update.spatialSequence;
        CHECK(room.capture.Capture(room.update, room.output) == Status::Stale);
        CHECK(room.output.spatialSequence == 11);
    }

    TEST_CASE("Zone overlays preserve signed DSP values and both send gain limits", "[audio][spatial][debug]") {
        Room room;
        auto &target = room.zones.targets[0];
        SECTION("Signed effect parameter") {
            target.address.kind = AudioParameterTargetKind::DSP;
            target.address.send = {};
            target.address.effect = AudioEffectId::Create(3).Value();
            target.address.parameter = AudioParameterId::Create(2).Value();
            target.value = -6.0F;
        }
        SECTION("Muted send") {
            target.value = 0.0F;
        }
        SECTION("Maximum send") {
            target.value = 16.0F;
        }
        REQUIRE(room.capture.Capture(room.update, room.output) == Status::Ok);
        REQUIRE(room.output.pairs[0].zones);
        CHECK(room.output.pairs[0].zones->targets[0].value == target.value);
    }

    TEST_CASE("A stale second pair cannot partially publish a new page", "[audio][spatial][debug]") {
        Room room;
        room.output.controlUpdate = 1;
        room.output.count = 0;
        auto second = room.Spatial(3);
        auto zones = room.zones;
        zones.source = second.request.source;
        std::array pairs{room.pair, SpatialEnvironmentDebugPair{second, nullptr, &zones}};
        room.update.pairs = pairs;
        auto expected = Status::InvalidZones;
        SECTION("foreign lane") {
            zones.targets[0].address.owner = AudioRuntimeId::Create(99).Value();
        }
        SECTION("missing send identity") {
            zones.targets[0].address.send = {};
        }
        SECTION("missing parameter identity") {
            zones.targets[0].address.parameter = {};
        }
        SECTION("Unknown send parameter") {
            zones.targets[0].address.parameter = AudioParameterId::Create(2).Value();
        }
        SECTION("Negative send gain") {
            zones.targets[0].value = -0.125F;
        }
        SECTION("Excessive send gain") {
            zones.targets[0].value = 16.125F;
        }
        SECTION("old binding") {
            --zones.targets[0].address.bindingGeneration;
        }
        SECTION("other listener") {
            ++zones.listener.generation;
        }
        SECTION("other source") {
            zones.source = room.source;
        }
        SECTION("earlier preparation") {
            --zones.controlUpdate;
        }
        SECTION("oversized prefix") {
            zones.layerCount = zones.layers.size() + 1;
        }
        SECTION("old source revision") {
            second.request.source = room.source;
            ++second.request.source.generation;
            pairs[1].occlusion = &room.rays;
            expected = Status::InvalidOcclusion;
        }
        SECTION("obsolete pose extraction") {
            --second.sequence;
            expected = Status::InvalidPair;
        }
        SECTION("duplicate pair") {
            second = room.spatial;
            expected = Status::InvalidPair;
        }
        SECTION("reloaded scene") {
            ++room.update.scene.generation;
            expected = Status::Stale;
        }
        SECTION("replaced graph") {
            ++room.update.graphGeneration;
            expected = Status::Stale;
        }
        REQUIRE(room.capture.Capture(room.update, room.output) == expected);
        CHECK(room.output.controlUpdate == 1);
        CHECK(room.output.count == 0);
    }
}  // namespace Horo::Audio
