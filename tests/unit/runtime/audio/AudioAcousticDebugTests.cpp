#include "AllocationProbe.h"
#include "Horo/Audio/AudioAcousticDebug.h"

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <memory>
#include <type_traits>

namespace Horo::Audio {
    namespace {
        static_assert(std::is_trivially_copyable_v<AudioAcousticDebugSnapshot>);
        static_assert(sizeof(AudioAcousticDebugSnapshot) <= 16 * 1024);

        struct AcousticDebugFixture final {
            AudioRuntimeId owner = AudioRuntimeId::Create(3).Value();
            AudioSceneContextHandle scene{owner, 1, 2};
            AudioRoomId first = AudioRoomId::Create(1).Value();
            AudioRoomId second = AudioRoomId::Create(2).Value();
            std::array<AudioRoom, 2> rooms{{{second, 1}, {first, 2}}};
            AudioPortal portal{AudioPortalId::Create(1).Value(), first, second, 5000};
            AudioRoomTopology model{owner, scene.slot};
            AudioRoomSnapshot topology;
            AudioAcousticGeometry geometry{model};
            AudioAcousticProviderId provider = AudioAcousticProviderId::Create(1).Value();
            AudioAcousticGeometryStamp stamp{scene, 1, provider, 2, 1};
            AudioAcousticBakeIdentity bake{provider, 3, AudioAcousticBakeVersion, 4, {{1}}};
            AudioAcousticProbeReading reading{bake, {AudioAcousticRegionId::Create(5).Value(), first, {40, 100, -90}}, 10};
            AudioAcousticQueryLedger ledger{owner};
            AudioAcousticPathReport report;
            AudioAcousticListenerHandle listener{owner, 1, 1};
            AudioAcousticDebugSnapshot snapshot;
            AudioAcousticDebugInput input{stamp, topology, report, {&reading, 1}, {{17}, {2048}}};

            AcousticDebugFixture() {
                REQUIRE(model.Update({scene, 1, rooms, {&portal, 1}}, topology) == AudioRoomStatus::Ok);
                const AudioAcousticRegionBinding binding{reading.probe.region, bake};
                REQUIRE(geometry.Reconcile(stamp, {&binding, 1}) == AudioGeometryStatus::Ok);
                REQUIRE(ledger.ConfigureProvider({1, provider, 2, {true}, MaximumAudioAcousticSources, 1, 4}) == AudioAcousticStatus::Ok);
            }

            void Settle(const std::size_t count = 1) {
                std::array<AudioAcousticCandidate, MaximumAudioAcousticSources> candidates{};
                std::array<AudioAcousticPathResult, MaximumAudioAcousticSources> responses{};
                for (std::size_t i = 0; i < count; ++i) {
                    auto &query = candidates[i].input;
                    query.source = {owner, static_cast<std::uint32_t>(i + 1), 1};
                    query.listener = listener;
                    query.controlUpdate = 1;
                    REQUIRE(ledger.BindSource(query.source) == AudioAcousticStatus::Ok);
                }
                const AudioAcousticPathQuality quality{2, 0.1F};
                const AudioAcousticPathUpdate issue{1, 10, listener, {}, quality, {}, std::span(candidates).first(count)};
                REQUIRE(AdvanceAudioAcousticPaths(ledger, issue, report) == AudioAcousticStatus::Ok);
                for (std::size_t i = 0; i < count; ++i) {
                    const auto &query = report.control.queries[i].query;
                    auto &response = responses[i];
                    response.occlusion = {query.id,
                                          provider,
                                          2,
                                          query.input.source,
                                          listener,
                                          AudioAcousticFeature::Occlusion,
                                          AudioAcousticResultState::Value,
                                          0.25F};
                    if (i == 0) {
                        response.state = AudioAcousticPathState::Ready;
                        response.arrivals.count = 1;
                        response.arrivals.paths[0] = {0.05F, {0.5F, 0.25F, 0.125F}, {1, 0, 0}};
                    }
                }
                const AudioAcousticPathUpdate tick{2, 35, listener, {}, quality, std::span(responses).first(count), {}};
                REQUIRE(AdvanceAudioAcousticPaths(ledger, tick, report) == AudioAcousticStatus::Ok);
            }
        };
    }  // namespace

    TEST_CASE("Acoustic capture copies admitted evidence without allocating or resolving pending geometry", "[audio][acoustic][debug]") {
        AcousticDebugFixture f;
        f.Settle(2);
        const auto pending = f.geometry.Pending(f.reading.probe.region);
        REQUIRE(pending);
        const auto allocations = Tests::AllocationProbe::Count();
        const auto frees = Tests::AllocationProbe::FreeCount();
        const auto status = CaptureAudioAcousticDebug(f.geometry, f.input, f.snapshot);
        const auto allocated = Tests::AllocationProbe::Count() - allocations;
        const auto freed = Tests::AllocationProbe::FreeCount() - frees;
        REQUIRE(status == AudioAcousticDebugStatus::Ok);
        CHECK(allocated == 0);
        CHECK(freed == 0);
        CHECK(f.geometry.Pending(f.reading.probe.region) == pending);
        f.portal.openness = 0;
        f.topology = {};
        f.reading = {};
        f.report = {};
        CHECK(f.snapshot.topology.rooms[0].id == f.first);
        CHECK(f.snapshot.topology.portals[0].openness == 5000);
        CHECK(f.snapshot.probes[0].bake == f.bake);
        CHECK(f.snapshot.probes[0].probe.centerHalfMillimetres[2] == -90);
        CHECK(f.snapshot.elapsedMilliseconds - f.snapshot.probes[0].sampledMilliseconds == 25);
        CHECK(f.snapshot.oldestValueAgeMilliseconds == 25);
        CHECK(f.snapshot.controlUpdate == 2);
        CHECK(f.snapshot.quality.maximumPaths == 2);
        CHECK(f.snapshot.cost.workerCpuNanoseconds == 17);
        CHECK(f.snapshot.cost.residentBytes == 2048);
        REQUIRE(f.snapshot.sourceCount == 2);
        CHECK(f.snapshot.sources[0].direct.value == 0.25F);
        CHECK(f.snapshot.sources[0].arrivals.paths[0].delaySeconds == 0.05F);
        CHECK(f.snapshot.sources[1].pathStatus == AudioAcousticStatus::ProviderUnavailable);
        CHECK(f.snapshot.sources[1].arrivals.count == 0);
    }

    TEST_CASE("Acoustic debug limits retain bounded prefixes and count discarded observations", "[audio][acoustic][debug]") {
        AcousticDebugFixture f;
        std::array<AudioAcousticProbeReading, MaximumAudioDebugProbes + 1> readings{};
        std::array<AudioAcousticRegionBinding, MaximumAudioDebugProbes> bindings{};
        for (std::size_t i = 0; i < bindings.size(); ++i) {
            readings[i] = f.reading;
            readings[i].probe.region = AudioAcousticRegionId::Create(i + 1).Value();
            bindings[i] = {readings[i].probe.region, f.bake};
        }
        f.input.probes = readings;
        f.input.cost = {};
        ++f.input.stamp.geometryRevision;
        REQUIRE(f.geometry.Reconcile(f.input.stamp, bindings) == AudioGeometryStatus::Ok);
        f.Settle(MaximumAudioAcousticSources);
        REQUIRE(CaptureAudioAcousticDebug(f.geometry, f.input, f.snapshot) == AudioAcousticDebugStatus::Ok);
        CHECK(f.snapshot.sourceCount == MaximumAudioDebugSources);
        CHECK(f.snapshot.omittedSources == MaximumAudioAcousticSources - MaximumAudioDebugSources);
        CHECK(f.snapshot.probeCount == MaximumAudioDebugProbes);
        CHECK(f.snapshot.omittedProbes == 1);
        CHECK_FALSE(f.snapshot.cost.workerCpuNanoseconds);
        CHECK_FALSE(f.snapshot.cost.residentBytes);
    }

    TEST_CASE("Acoustic capture enforces the delay ceiling on every admitted path", "[audio][acoustic][debug]") {
        AcousticDebugFixture f;
        f.Settle();
        auto &arrivals = f.report.results[0].arrivals;
        arrivals.count = 2;
        arrivals.paths[1] = arrivals.paths[0];
        auto &delay = arrivals.paths[1].delaySeconds;
        delay = f.report.quality.maximumDelaySeconds;
        REQUIRE(CaptureAudioAcousticDebug(f.geometry, f.input, f.snapshot) == AudioAcousticDebugStatus::Ok);
        REQUIRE(f.snapshot.sources[0].arrivals.count == 2);

        delay = std::nextafter(delay, MaximumAudioAcousticPathDelaySeconds);
        CHECK(CaptureAudioAcousticDebug(f.geometry, f.input, f.snapshot) == AudioAcousticDebugStatus::InvalidReport);
        CHECK(f.snapshot.sources[0].arrivals.paths[1].delaySeconds == f.report.quality.maximumDelaySeconds);
    }

    TEST_CASE("Acoustic diagnostic ages cannot predate the control clock origin", "[audio][acoustic][debug]") {
        AcousticDebugFixture f;
        f.Settle();
        auto &control = f.report.control;
        const auto elapsed = f.report.elapsedMilliseconds;
        control.oldestValueAgeMilliseconds = elapsed;
        control.deadlineAgeMilliseconds = elapsed;
        REQUIRE(CaptureAudioAcousticDebug(f.geometry, f.input, f.snapshot) == AudioAcousticDebugStatus::Ok);
        SECTION("Oldest value comes from before the clock origin") {
            ++control.oldestValueAgeMilliseconds;
        }
        SECTION("Deadline comes from before the clock origin") {
            ++control.deadlineAgeMilliseconds;
        }
        CHECK(CaptureAudioAcousticDebug(f.geometry, f.input, f.snapshot) == AudioAcousticDebugStatus::InvalidReport);
        CHECK(f.snapshot.oldestValueAgeMilliseconds == elapsed);
        CHECK(f.snapshot.deadlineAgeMilliseconds == elapsed);
    }

    TEST_CASE("Stale acoustic evidence cannot overwrite the last captured frame", "[audio][acoustic][debug]") {
        AcousticDebugFixture f;
        f.Settle();
        REQUIRE(CaptureAudioAcousticDebug(f.geometry, f.input, f.snapshot) == AudioAcousticDebugStatus::Ok);
        auto expected = AudioAcousticDebugStatus::InvalidReport;
        SECTION("Topology changed") {
            REQUIRE(f.model.Update({f.scene, 2, f.rooms, {}}) == AudioRoomStatus::Ok);
            expected = AudioAcousticDebugStatus::StaleGeometry;
        }
        SECTION("Wrong topology revision") {
            ++f.topology.revision;
            expected = AudioAcousticDebugStatus::StaleGeometry;
        }
        SECTION("Geometry retired") {
            REQUIRE(f.geometry.Retire(f.stamp));
            expected = AudioAcousticDebugStatus::StaleGeometry;
        }
        SECTION("Provider superseded") {
            ++f.report.results[0].providerGeneration;
        }
        SECTION("Malformed prefix") {
            f.report.resultCount = MaximumAudioAcousticSources + 1;
        }
        SECTION("Invalid path count") {
            f.report.results[0].arrivals.count = MaximumAudioAcousticPaths + 1;
        }
        SECTION("Future sample") {
            f.reading.sampledMilliseconds = f.report.elapsedMilliseconds + 1;
            expected = AudioAcousticDebugStatus::InvalidProbe;
        }
        SECTION("Stale bake") {
            ++f.reading.bake.digest.bytes[0];
            expected = AudioAcousticDebugStatus::InvalidProbe;
        }
        f.input.cost.workerCpuNanoseconds = 123;
        CHECK(CaptureAudioAcousticDebug(f.geometry, f.input, f.snapshot) == expected);
        CHECK(f.snapshot.cost.workerCpuNanoseconds == 17);
        CHECK(f.snapshot.stamp == f.stamp);
    }

    TEST_CASE("Debug probes bind to installed reference bakes without retaining provider resources", "[audio][acoustic][debug]") {
        AcousticDebugFixture f;
        const AudioAcousticRegion region{f.reading.probe.region, f.first, {0, 0, 0}, {4000, 2000, 3000}};
        const auto materials = AudioAcousticMaterialTable::Prepare({}, 1).Value();
        const auto bake = BakeAudioAcoustics({f.provider, 3, 4}, {&region, 1}, materials);
        REQUIRE(bake.HasValue());
        const auto &artifact = bake.Value();
        const auto probe = ReadAudioAcousticProbe(artifact.bytes, artifact.identity, region.id);
        REQUIRE(probe);
        f.reading = {artifact.identity, *probe, 10};
        const AudioAcousticRegionBinding binding{region.id, artifact.identity};
        ++f.input.stamp.geometryRevision;
        REQUIRE(f.geometry.Reconcile(f.input.stamp, {&binding, 1}) == AudioGeometryStatus::Ok);
        const auto ticket = f.geometry.Pending(region.id);
        REQUIRE(ticket);
        auto resource = std::make_shared<int>(17);
        const std::weak_ptr<int> lease = resource;
        REQUIRE(f.geometry.Install(*ticket, artifact.bytes, std::move(resource)) == AudioGeometryStatus::Ok);
        f.Settle();
        REQUIRE(CaptureAudioAcousticDebug(f.geometry, f.input, f.snapshot) == AudioAcousticDebugStatus::Ok);
        REQUIRE(f.geometry.Retire(f.input.stamp));
        CHECK(lease.expired());
        REQUIRE(f.snapshot.probeCount == 1);
        CHECK(f.snapshot.probes[0].probe == *probe);
        CHECK(f.snapshot.probes[0].bake == artifact.identity);
    }

    TEST_CASE("Room debug evidence advances only with accepted topology", "[audio][acoustic][debug]") {
        AcousticDebugFixture f;
        f.portal.openness = AudioAcousticUnity + 1;
        CHECK(f.model.Update({f.scene, 2, f.rooms, {&f.portal, 1}}, f.topology) == AudioRoomStatus::InvalidPortal);
        CHECK(f.topology.revision == 1);
        CHECK(f.topology.portals[0].openness == 5000);
        REQUIRE(f.model.Update({f.scene, 2, f.rooms, {}}, f.topology) == AudioRoomStatus::Ok);
        CHECK(f.topology.portalCount == 0);
        CHECK_FALSE(f.topology.portals[0].id.IsValid());
    }
}  // namespace Horo::Audio
