#include "Horo/Audio/AudioAcousticGeometry.h"

#include <catch2/catch_test_macros.hpp>

namespace Horo::Audio {
    namespace {
        struct GeometryFixture final {
            AudioRuntimeId owner = AudioRuntimeId::Create(13).Value();
            AudioSceneContextHandle scene{owner, 1, 4};
            AudioRoom room{AudioRoomId::Create(11).Value()};
            AudioRoomTopology topology{owner, 1};
            AudioAcousticGeometry geometry{topology};
            AudioAcousticProviderId provider = AudioAcousticProviderId::Create(3).Value();
            AudioAcousticGeometryStamp stamp{scene, 1, provider, 2, 1};
            AudioAcousticRegionId first = AudioAcousticRegionId::Create(7).Value();
            AudioAcousticRegionId second = AudioAcousticRegionId::Create(9).Value();
            AudioAcousticBake original = Bake(first, 1000);
            AudioAcousticBake other = Bake(second, 1500);
            std::array<AudioAcousticRegionBinding, 2> regions{{{first, original.identity}, {second, other.identity}}};
            AudioAcousticQueryLedger ledger{owner};
            AudioAcousticCandidate source{{{owner, 1, 2}, {owner, 2, 1}, {}, {}, AudioAcousticFeature::Occlusion, 1, 1}};
            AudioAcousticPathReport report;
            AudioAcousticPathUpdate update{1, 10, source.input.listener, {}, {}, {}, {&source, 1}};

            GeometryFixture() {
                REQUIRE(topology.Update({scene, 1, {&room, 1}, {}}) == AudioRoomStatus::Ok);
                REQUIRE(geometry.Reconcile(stamp, regions) == AudioGeometryStatus::Ok);
                REQUIRE(ledger.ConfigureProvider({1, provider, 2, {true}, 2, 1, 4}) == AudioAcousticStatus::Ok);
                REQUIRE(ledger.BindSource(source.input.source) == AudioAcousticStatus::Ok);
            }

            AudioAcousticBake Bake(const AudioAcousticRegionId id, const std::int32_t width) const {
                const auto materials = AudioAcousticMaterialTable::Prepare({}, 1);
                REQUIRE(materials.HasValue());
                const AudioAcousticRegion region{id, room.id, {}, {width, 1000, 1000}};
                auto result = BakeAudioAcoustics({provider, 1, 1}, {&region, 1}, materials.Value());
                REQUIRE(result.HasValue());
                return std::move(result).Value();
            }

            AudioAcousticQuery Issue() {
                REQUIRE(AdvanceAudioAcousticPaths(ledger, update, report) == AudioAcousticStatus::Ok);
                REQUIRE(report.control.queries[0].status == AudioAcousticStatus::Ok);
                return report.control.queries[0].query;
            }

            void Deliver(const AudioAcousticPathResult &result) {
                update.results = {&result, 1};
                update.candidates = {};
                ++update.controlUpdate;
                ++update.elapsedMilliseconds;
                REQUIRE(AdvanceAudioAcousticPaths(ledger, update, report) == AudioAcousticStatus::Ok);
            }

            std::weak_ptr<const void> Install() {
                const auto ticket = geometry.Pending(first);
                REQUIRE(ticket);
                auto resource = std::make_shared<int>(42);
                REQUIRE(geometry.Install(*ticket, original.bytes, resource) == AudioGeometryStatus::Ok);
                REQUIRE_FALSE(geometry.Pending(first));
                return resource;
            }
        };

        AudioAcousticPathResult Reply(const AudioAcousticQuery &query) {
            AudioAcousticPathResult result{{query.id, query.provider, query.providerGeneration, query.input.source, query.input.listener,
                                            query.input.feature, AudioAcousticResultState::Value, 0.5F},
                                           AudioAcousticPathState::Ready,
                                           {}};
            result.arrivals.count = 1;
            result.arrivals.paths[0] = {0.01F, {0.5F, 0.5F, 0.5F}, {0, 0, -1}};
            return result;
        }
    }  // namespace

    TEST_CASE("Changed or removed acoustic dependencies cancel both stale paths and direct response", "[audio][geometry]") {
        GeometryFixture f;
        const auto lease = f.Install();
        const auto query = f.Issue();
        auto job = f.geometry.Begin(f.first, query);
        REQUIRE(job);
        REQUIRE(job->Mode() == AudioGeometryMode::Baked);
        REQUIRE(job->Resource());
        REQUIRE(f.geometry.Project(*job, Reply(query)).arrivals.count == 1);
        ++f.stamp.geometryRevision;
        SECTION("static region change") {
            f.regions[0].bake = f.Bake(f.first, 1100).identity;
            REQUIRE(f.geometry.Reconcile(f.stamp, f.regions) == AudioGeometryStatus::Ok);
            REQUIRE(f.geometry.Pending(f.first));
        }
        SECTION("region removal") {
            REQUIRE(f.geometry.Reconcile(f.stamp, std::span(f.regions).last(1)) == AudioGeometryStatus::Ok);
            REQUIRE_FALSE(f.geometry.Begin(f.first, query));
        }
        SECTION("provider replacement") {
            ++f.stamp.providerGeneration;
            REQUIRE(f.geometry.Reconcile(f.stamp, f.regions) == AudioGeometryStatus::Ok);
            REQUIRE_FALSE(f.geometry.Begin(f.first, query));
        }
        SECTION("door topology changed before reconciliation") {
            REQUIRE(f.topology.Update({f.scene, 2, {&f.room, 1}, {}}) == AudioRoomStatus::Ok);
        }
        SECTION("scene unload") {
            REQUIRE(f.topology.Retire(f.scene));
        }
        SECTION("explicit retirement") {
            REQUIRE(f.geometry.Retire(job->Stamp()));
        }
        REQUIRE_FALSE(f.geometry.IsCurrent(job->Stamp()));
        const auto stale = f.geometry.Project(*job, Reply(query));
        REQUIRE(stale.arrivals.count == 0);
        REQUIRE(stale.occlusion.state == AudioAcousticResultState::Cancelled);
        f.Deliver(stale);
        REQUIRE(f.report.control.results[0].status == AudioAcousticStatus::Cancelled);
        REQUIRE(f.report.results[0].arrivals.count == 0);
        REQUIRE_FALSE(lease.expired());
        job.reset();
        REQUIRE(lease.expired());
    }

    TEST_CASE("A fresh geometry ticket cannot reinstall a probe for a removed room", "[audio][geometry][rooms]") {
        GeometryFixture f;
        const auto lease = f.Install();
        const AudioRoom replacement{AudioRoomId::Create(12).Value()};
        ++f.stamp.topologyRevision;
        ++f.stamp.geometryRevision;
        REQUIRE(f.topology.Update({f.scene, f.stamp.topologyRevision, {&replacement, 1}, {}}) == AudioRoomStatus::Ok);
        REQUIRE(f.geometry.Reconcile(f.stamp, f.regions) == AudioGeometryStatus::Ok);
        REQUIRE(lease.expired());
        const auto pending = f.geometry.Pending(f.first);
        REQUIRE(pending);
        const auto resource = std::make_shared<int>(42);
        CHECK(f.geometry.Install(*pending, f.original.bytes, resource) == AudioGeometryStatus::InvalidResource);
        CHECK(f.geometry.Pending(f.first) == pending);
        const auto query = f.Issue();
        const auto job = f.geometry.Begin(f.first, query);
        REQUIRE(job);
        CHECK(job->Mode() == AudioGeometryMode::PendingBake);
        CHECK_FALSE(job->Resource());
        const auto fallback = f.geometry.Project(*job, Reply(query));
        CHECK(fallback.occlusion.value == 0.5F);
        CHECK(fallback.arrivals.count == 0);
    }

    TEST_CASE("Partial acoustic rebake keeps unchanged work and rejects replay after removal and re-add", "[audio][geometry]") {
        GeometryFixture f;
        const auto initial = f.geometry.Pending(f.first);
        const auto second = f.geometry.Pending(f.second);
        REQUIRE(initial);
        REQUIRE(second);
        auto resource = std::make_shared<int>(3);
        REQUIRE(f.geometry.Install(*initial, f.other.bytes, resource) == AudioGeometryStatus::InvalidResource);
        REQUIRE(f.geometry.Install(*initial, f.original.bytes, {}) == AudioGeometryStatus::InvalidResource);
        REQUIRE(f.geometry.Install(*initial, f.original.bytes, std::shared_ptr<const void>(std::shared_ptr<int>{}, &f)) ==
                AudioGeometryStatus::InvalidResource);
        const auto lease = f.Install();
        ++f.stamp.geometryRevision;
        REQUIRE(f.geometry.Reconcile(f.stamp, std::span(f.regions).last(1)) == AudioGeometryStatus::Ok);
        REQUIRE(lease.expired());
        ++f.stamp.geometryRevision;
        REQUIRE(f.geometry.Reconcile(f.stamp, f.regions) == AudioGeometryStatus::Ok);
        REQUIRE_FALSE(f.geometry.Retire(initial->requestedAt));
        REQUIRE(f.geometry.Pending(f.first) != initial);
        REQUIRE(f.geometry.Install(*initial, f.original.bytes, resource) == AudioGeometryStatus::Stale);
        REQUIRE(f.geometry.Pending(f.second) == second);
        REQUIRE(f.geometry.Install(*second, f.other.bytes, resource) == AudioGeometryStatus::Ok);
        REQUIRE(f.geometry.Install(*second, f.other.bytes, resource) == AudioGeometryStatus::Stale);
        REQUIRE(f.geometry.Matches(f.stamp, f.second, f.other.identity));
        REQUIRE_FALSE(f.geometry.Matches(f.stamp, f.second, f.original.identity));
        std::swap(f.regions[0], f.regions[1]);
        ++f.stamp.geometryRevision;
        REQUIRE(f.geometry.Reconcile(f.stamp, f.regions) == AudioGeometryStatus::Ok);
        REQUIRE_FALSE(f.geometry.Pending(f.second));
        REQUIRE(f.geometry.Pending(f.first));
    }

    TEST_CASE("Pending and dynamically blocked regions retain only fresh scalar occlusion", "[audio][geometry]") {
        GeometryFixture f;
        auto mode = AudioGeometryMode::PendingBake;
        SECTION("pending") {}
        SECTION("temporary blocker bypasses a valid bake") {
            const auto lease = f.Install();
            f.regions.front().blocked = true;
            ++f.stamp.geometryRevision;
            REQUIRE(f.geometry.Reconcile(f.stamp, f.regions) == AudioGeometryStatus::Ok);
            REQUIRE_FALSE(lease.expired());
            mode = AudioGeometryMode::DynamicBlocker;
        }
        const auto query = f.Issue();
        const auto job = f.geometry.Begin(f.first, query);
        REQUIRE(job);
        REQUIRE(job->Mode() == mode);
        REQUIRE_FALSE(job->Resource());
        auto reply = Reply(query);
        ++reply.occlusion.source.generation;
        REQUIRE(f.geometry.Project(*job, reply).occlusion.state == AudioAcousticResultState::Cancelled);
        const auto projected = f.geometry.Project(*job, Reply(query));
        REQUIRE(projected.state == AudioAcousticPathState::Unavailable);
        REQUIRE(projected.arrivals.count == 0);
        f.Deliver(projected);
        REQUIRE(f.report.control.results[0].status == AudioAcousticStatus::Ok);
        REQUIRE(f.report.control.results[0].applied.value == 0.5F);
        REQUIRE(f.report.results[0].arrivals.count == 0);
    }

    TEST_CASE("Temporary blockers invalidate delayed paths and reopening reuses the unchanged bake", "[audio][geometry]") {
        GeometryFixture f;
        const auto lease = f.Install();
        const auto query = f.Issue();
        auto blocked = f.regions;
        blocked[0].blocked = true;
        ++f.stamp.geometryRevision;
        REQUIRE(f.geometry.Reconcile(f.stamp, blocked) == AudioGeometryStatus::Ok);
        const auto old = f.geometry.Begin(f.first, query);
        REQUIRE(old);
        REQUIRE(old->Mode() == AudioGeometryMode::DynamicBlocker);
        ++f.stamp.geometryRevision;
        REQUIRE(f.geometry.Reconcile(f.stamp, f.regions) == AudioGeometryStatus::Ok);
        REQUIRE_FALSE(f.geometry.Pending(f.first));
        REQUIRE_FALSE(lease.expired());
        f.Deliver(f.geometry.Project(*old, Reply(query)));
        REQUIRE(f.report.control.results[0].status == AudioAcousticStatus::Cancelled);
        f.source.input.controlUpdate = 3;
        f.update = {3, 12, f.source.input.listener, {}, {}, {}, {&f.source, 1}};
        const auto nextQuery = f.Issue();
        const auto fresh = f.geometry.Begin(f.first, nextQuery);
        REQUIRE(fresh);
        REQUIRE(fresh->Mode() == AudioGeometryMode::Baked);
        REQUIRE(fresh->Resource() == lease.lock().get());
        f.Deliver(f.geometry.Project(*fresh, Reply(nextQuery)));
        REQUIRE(f.report.control.results[0].status == AudioAcousticStatus::Ok);
        REQUIRE(f.report.results[0].status == AudioAcousticStatus::Ok);
        REQUIRE(f.report.results[0].arrivals.count == 1);
    }

    TEST_CASE("Geometry invalidation cannot revive an earlier provider generation", "[audio][geometry]") {
        GeometryFixture f;
        const auto lease = f.Install();
        SECTION("Room edit before reconciliation") {
            ++f.stamp.topologyRevision;
            REQUIRE(f.topology.Update({f.scene, f.stamp.topologyRevision, {&f.room, 1}, {}}) == AudioRoomStatus::Ok);
        }
        SECTION("Explicit retirement") {
            REQUIRE(f.geometry.Retire(f.stamp));
        }
        SECTION("Invalid geometry edit") {
            ++f.stamp.geometryRevision;
            const std::array duplicate{f.regions.front(), f.regions.front()};
            REQUIRE(f.geometry.Reconcile(f.stamp, duplicate) == AudioGeometryStatus::InvalidRegion);
        }

        ++f.stamp.geometryRevision;
        auto stale = f.stamp;
        --stale.providerGeneration;
        CHECK(f.geometry.Reconcile(stale, f.regions) == AudioGeometryStatus::Stale);
        CHECK(lease.expired());
        CHECK_FALSE(f.geometry.Pending(f.first));
        CHECK_FALSE(f.geometry.IsCurrent(stale));

        // Rejected provider data must not consume the valid replacement's geometry revision.
        REQUIRE(f.geometry.Reconcile(f.stamp, f.regions) == AudioGeometryStatus::Ok);
        REQUIRE(f.geometry.Pending(f.first));
        CHECK_FALSE(f.Install().expired());
    }

    TEST_CASE("A missing provider generation invalidates only a newer geometry publication", "[audio][geometry]") {
        GeometryFixture f;
        const auto lease = f.Install();
        const auto query = f.Issue();
        auto job = f.geometry.Begin(f.first, query);
        REQUIRE(job);
        auto edit = f.stamp;
        edit.providerGeneration = 0;
        CHECK(f.geometry.Reconcile(edit, {}) == AudioGeometryStatus::Stale);
        ++edit.geometryRevision;
        auto delayed = edit;
        delayed.providerGeneration = 1;
        CHECK(f.geometry.Reconcile(delayed, {}) == AudioGeometryStatus::Stale);
        REQUIRE(f.geometry.IsCurrent(f.stamp));

        CHECK(f.geometry.Reconcile(edit, {}) == AudioGeometryStatus::InvalidRegion);
        CHECK_FALSE(f.geometry.IsCurrent(f.stamp));
        CHECK_FALSE(f.geometry.Begin(f.first, query));
        f.Deliver(f.geometry.Project(*job, Reply(query)));
        CHECK(f.report.control.results[0].status == AudioAcousticStatus::Cancelled);
        CHECK(f.report.results[0].arrivals.count == 0);
        job.reset();
        CHECK(lease.expired());

        edit.providerGeneration = f.stamp.providerGeneration;
        CHECK(f.geometry.Reconcile(edit, f.regions) == AudioGeometryStatus::Stale);
        ++edit.geometryRevision;
        CHECK(f.geometry.Reconcile(edit, f.regions) == AudioGeometryStatus::Ok);
        CHECK(f.geometry.Pending(f.first));
    }

    TEST_CASE("Invalid acoustic edits close admission and stale revisions cannot evict current work", "[audio][geometry]") {
        GeometryFixture f;
        const auto lease = f.Install();
        REQUIRE(f.geometry.Reconcile(f.stamp, {}) == AudioGeometryStatus::Stale);
        REQUIRE_FALSE(lease.expired());
        ++f.stamp.geometryRevision;
        auto bindings = std::span<const AudioAcousticRegionBinding>(f.regions);
        auto expected = AudioGeometryStatus::InvalidRegion;
        std::array<AudioAcousticRegionBinding, MaximumAudioAcousticRegions + 1> tooMany{};
        SECTION("duplicate dependency") {
            f.regions[1].id = f.first;
        }
        SECTION("invalid artifact") {
            f.regions[0].bake.digest = {};
        }
        SECTION("incompatible platform") {
            ++f.regions[0].bake.platformProfile;
        }
        SECTION("over capacity") {
            bindings = tooMany;
            expected = AudioGeometryStatus::Capacity;
        }
        REQUIRE(f.geometry.Reconcile(f.stamp, bindings) == expected);
        REQUIRE(lease.expired());
        REQUIRE_FALSE(f.geometry.IsCurrent(f.stamp));
        REQUIRE_FALSE(f.geometry.Begin(f.first, f.Issue()));
        REQUIRE(f.geometry.Reconcile(f.stamp, {}) == AudioGeometryStatus::Stale);
    }
}  // namespace Horo::Audio
