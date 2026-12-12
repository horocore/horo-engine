#include "Horo/Physics/PhysicsErrors.h"
#include "Horo/Physics/PhysicsWorldSettings.h"
#include "events/PhysicsEventProjection.h"

#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <thread>
#include <vector>

namespace Horo::Physics::Detail {
    namespace {
        constexpr std::array<std::uint8_t, 16> LayerBytes{1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
        constexpr std::array<std::uint8_t, 16> ProfileBytes{2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2};

        [[nodiscard]] PhysicsWorldId World() {
            return PhysicsWorldId::Create(17).Value();
        }

        [[nodiscard]] PhysicsEventEndpoint Endpoint(const std::uint32_t index, const std::uint32_t generation = 1) {
            return {.body = {World(), {index, generation}},
                    .shape = {World(), {index, generation}},
                    .subshape = PhysicsShapeSubresourceId::FromValue(index),
                    .layer = CollisionLayerId::FromBytes(LayerBytes),
                    .profile = CollisionProfileId::FromBytes(ProfileBytes),
                    .filterSchemaGeneration = 1};
        }

        [[nodiscard]] PhysicsContactObservation Observation(const std::uint64_t tick, const std::uint32_t first, const std::uint32_t second,
                                                            const bool sensor = false) {
            return {.simulationTick = tick,
                    .first = Endpoint(first),
                    .second = Endpoint(second),
                    .contact =
                        {.points = {PhysicsContactPoint{.positionOnFirst = {static_cast<float>(first), 0.5F, static_cast<float>(second)},
                                                        .positionOnSecond = {static_cast<float>(first), 0.5F, static_cast<float>(second)},
                                                        .penetrationDepthMeters = 0.02F}},
                         .pointCount = 1},
                    .sensor = sensor};
        }

        bool CaptureOne(PhysicsEventProjection &projection, const std::uint64_t tick, const std::uint32_t first, const std::uint32_t second,
                        const bool sensor = false) {
            projection.BeginTick(tick);
            return projection.TryCapture(Observation(tick, first, second, sensor));
        }

        bool CapturePair(PhysicsEventProjection &projection, const std::uint64_t tick, const std::uint32_t first,
                         const std::uint32_t second, const bool sensor = false) {
            projection.BeginTick(tick);
            return projection.TryCapture(Observation(tick, first, second, sensor)) &&
                   projection.TryCapture(Observation(tick, first + 2, second + 2, sensor));
        }

        void RequireCode(const Result<PhysicsEventProjectionResult> &result, const ErrorCodeDescriptor &expected) {
            REQUIRE(result.HasError());
            REQUIRE(result.ErrorValue().code.Value() == expected.code.Value());
        }
    }  // namespace

    TEST_CASE("Physics event projection emits one canonical solid lifecycle", "[physics][events][projection]") {
        PhysicsEventProjection projection(8, 8, PhysicsEventOverflowPolicy::DropNewest);

        projection.BeginTick(1);
        auto first = Observation(1, 2, 1);
        first.contact.points[0].normal = {1.0F, 0.0F, 0.0F};
        first.contact.points[0].positionOnSecond = {3.0F, 4.0F, 5.0F};
        REQUIRE(projection.TryCapture(first));
        auto completed = projection.CompleteTick(1);
        REQUIRE(completed.HasValue());
        REQUIRE(completed.Value().publishedRecordCount == 1);
        REQUIRE(projection.PublishedEvents()[0].kind == PhysicsEventKind::ContactBegin);
        REQUIRE(projection.PublishedEvents()[0].pair.first.body.slot.index == 1);
        REQUIRE((projection.PublishedEvents()[0].contact.points[0].normal == Math::Vec3{-1.0F, 0.0F, 0.0F}));
        REQUIRE((projection.PublishedEvents()[0].contact.points[0].positionOnFirst == Math::Vec3{3.0F, 4.0F, 5.0F}));
        REQUIRE((projection.PublishedEvents()[0].contact.points[0].positionOnSecond == Math::Vec3{2.0F, 0.5F, 1.0F}));

        projection.BeginTick(2);
        REQUIRE(projection.TryCapture(Observation(2, 1, 2)));
        completed = projection.CompleteTick(2);
        REQUIRE(completed.HasValue());
        REQUIRE(completed.Value().publishedRecordCount == 1);
        REQUIRE(projection.PublishedEvents()[0].kind == PhysicsEventKind::ContactPersist);

        projection.BeginTick(3);
        completed = projection.CompleteTick(3);
        REQUIRE(completed.HasValue());
        REQUIRE(completed.Value().publishedRecordCount == 1);
        REQUIRE(projection.PublishedEvents()[0].kind == PhysicsEventKind::ContactEnd);
    }

    TEST_CASE("Physics event projection treats sensors as enter and exit without persistence", "[physics][events][projection]") {
        PhysicsEventProjection projection(8, 8, PhysicsEventOverflowPolicy::DropNewest);

        REQUIRE(CaptureOne(projection, 1, 1, 2, true));
        REQUIRE(projection.CompleteTick(1).Value().publishedRecordCount == 1);
        REQUIRE(projection.PublishedEvents()[0].kind == PhysicsEventKind::TriggerEnter);

        REQUIRE(CaptureOne(projection, 2, 1, 2, true));
        REQUIRE(projection.CompleteTick(2).Value().publishedRecordCount == 0);
        REQUIRE(projection.PublishedEvents().empty());

        projection.BeginTick(3);
        REQUIRE(projection.CompleteTick(3).Value().publishedRecordCount == 1);
        REQUIRE(projection.PublishedEvents()[0].kind == PhysicsEventKind::TriggerExit);
    }

    TEST_CASE("Quarantine suppresses published and pending contacts without a stale exit", "[physics][events][nonfinite]") {
        PhysicsEventProjection projection(8, 8, PhysicsEventOverflowPolicy::DropNewest);
        REQUIRE(CaptureOne(projection, 1, 1, 2, true));
        REQUIRE(projection.CompleteTick(1).Value().publishedRecordCount == 1);
        projection.BeginTick(2);
        REQUIRE(projection.TryCapture(Observation(2, 1, 2, true)));
        REQUIRE(projection.TryCapture(Observation(2, 3, 4)));
        projection.SuppressBody(Endpoint(1).body);
        REQUIRE(projection.PublishedEvents().empty());
        REQUIRE(projection.CompleteTick(2).Value().publishedRecordCount == 1);
        REQUIRE(projection.PublishedEvents()[0].pair.first.body == Endpoint(3).body);
        projection.BeginTick(3);
        REQUIRE(projection.CompleteTick(3).Value().publishedRecordCount == 1);
        REQUIRE(projection.PublishedEvents()[0].pair.first.body == Endpoint(3).body);
    }

    TEST_CASE("Physics event projection rejects stale observations and reconciles interleaved pairs", "[physics][events][projection]") {
        PhysicsEventProjection projection(8, 8, PhysicsEventOverflowPolicy::DropNewest);

        RequireCode(projection.CompleteTick(1), PhysicsErrors::DescriptorInvalid);
        projection.BeginTick(1);
        RequireCode(projection.CompleteTick(2), PhysicsErrors::DescriptorInvalid);
        projection.AbortTick();

        auto invalid = Observation(1, 1, 2);
        invalid.contact.points[0].normal.x = std::numeric_limits<float>::quiet_NaN();
        projection.BeginTick(1);
        REQUIRE_FALSE(projection.TryCapture(invalid));
        REQUIRE(projection.CompleteTick(1).Value().publishedRecordCount == 0);

        REQUIRE(CapturePair(projection, 2, 1, 2));
        REQUIRE(projection.CompleteTick(2).Value().publishedRecordCount == 2);

        projection.BeginTick(3);
        REQUIRE(projection.TryCapture(Observation(3, 2, 3)));
        const auto completed = projection.CompleteTick(3);
        REQUIRE(completed.HasValue());
        REQUIRE(completed.Value().publishedRecordCount == 3);
        REQUIRE(projection.PublishedEvents()[0].kind == PhysicsEventKind::ContactEnd);
        REQUIRE(projection.PublishedEvents()[1].kind == PhysicsEventKind::ContactBegin);
        REQUIRE(projection.PublishedEvents()[2].kind == PhysicsEventKind::ContactEnd);
    }

    TEST_CASE("Physics event projection emits a bounded transition when a pair changes sensor classification",
              "[physics][events][projection]") {
        PhysicsEventProjection projection(8, 8, PhysicsEventOverflowPolicy::DropNewest);

        REQUIRE(CaptureOne(projection, 1, 1, 2, true));
        REQUIRE(projection.CompleteTick(1).Value().publishedRecordCount == 1);

        REQUIRE(CaptureOne(projection, 2, 1, 2, false));
        const auto completed = projection.CompleteTick(2);
        REQUIRE(completed.HasValue());
        REQUIRE(completed.Value().publishedRecordCount == 2);
        REQUIRE(projection.PublishedEvents()[0].kind == PhysicsEventKind::TriggerExit);
        REQUIRE(projection.PublishedEvents()[1].kind == PhysicsEventKind::ContactBegin);
    }

    TEST_CASE("Physics event projection owns callback values and coalesces duplicate manifolds", "[physics][events][projection]") {
        PhysicsEventProjection projection(8, 8, PhysicsEventOverflowPolicy::DropNewest);
        auto materialBytes = std::array<std::uint8_t, 16>{};
        materialBytes.back() = 9;

        auto observation = Observation(1, 1, 2);
        observation.firstMaterial = PhysicsEventMaterial{.asset = Assets::AssetId::FromBytes(materialBytes),
                                                         .assetGeneration = 4,
                                                         .slot = PhysicsMaterialSlotId::FromValue(7)};
        observation.contact.points[0].normalImpulseEstimateNewtonSeconds = 1.0F;
        auto repeated = observation;
        repeated.contact.points[0].normalImpulseEstimateNewtonSeconds = 2.0F;
        projection.BeginTick(1);
        REQUIRE(projection.TryCapture(observation));
        REQUIRE(projection.TryCapture(repeated));
        observation.contact.points[0].positionOnFirst = {99.0F, 99.0F, 99.0F};

        const auto completed = projection.CompleteTick(1);
        REQUIRE(completed.HasValue());
        REQUIRE(completed.Value().publishedRecordCount == 1);
        REQUIRE((projection.PublishedEvents()[0].contact.points[0].positionOnFirst == Math::Vec3{1.0F, 0.5F, 2.0F}));
        REQUIRE(projection.PublishedEvents()[0].contact.pointCount == 1);
        REQUIRE(projection.PublishedEvents()[0].contact.points[0].normalImpulseEstimateNewtonSeconds == 2.0F);
        REQUIRE(projection.PublishedEvents()[0].firstMaterial->assetGeneration == 4);
    }

    TEST_CASE("Physics contact manifolds retain deterministic bounded point evidence across callbacks", "[physics][events][manifold]") {
        auto lower = Observation(1, 1, 2);
        auto higher = lower;
        lower.contact.pointCount = MaximumPhysicsContactPoints;
        higher.contact.pointCount = MaximumPhysicsContactPoints;
        lower.contact.omittedPointCount = 2;
        for (std::uint32_t index = 0; index < MaximumPhysicsContactPoints; ++index) {
            lower.contact.points[index] = lower.contact.points[0];
            higher.contact.points[index] = higher.contact.points[0];
            lower.contact.points[index].positionOnFirst.x = static_cast<float>(index);
            lower.contact.points[index].positionOnSecond.x = static_cast<float>(index);
            higher.contact.points[index].positionOnFirst.x = static_cast<float>(index + 4);
            higher.contact.points[index].positionOnSecond.x = static_cast<float>(index + 4);
        }
        PhysicsEventProjection first(8, 8, PhysicsEventOverflowPolicy::DropNewest);
        first.BeginTick(1);
        REQUIRE(first.TryCapture(higher));
        REQUIRE(first.TryCapture(lower));
        REQUIRE(first.CompleteTick(1).HasValue());
        PhysicsEventProjection second(8, 8, PhysicsEventOverflowPolicy::DropNewest);
        second.BeginTick(1);
        REQUIRE(second.TryCapture(lower));
        REQUIRE(second.TryCapture(higher));
        REQUIRE(second.CompleteTick(1).HasValue());

        const auto &contact = first.PublishedEvents().front().contact;
        REQUIRE(contact == second.PublishedEvents().front().contact);
        REQUIRE(contact.pointCount == MaximumPhysicsContactPoints);
        REQUIRE(contact.omittedPointCount == 6);
        for (std::uint32_t index = 0; index < contact.pointCount; ++index)
            REQUIRE(contact.points[index].positionOnFirst.x == static_cast<float>(index));
        first.Reset();
        REQUIRE(first.PublishedEvents().empty());
        REQUIRE(first.PublishedTick() == 0);
        REQUIRE(CaptureOne(first, 2, 1, 2));
        REQUIRE(first.CompleteTick(2).HasValue());
        REQUIRE(first.PublishedEvents().front().contact.pointCount == 1);
        REQUIRE(first.PublishedEvents().front().contact.omittedPointCount == 0);
    }

    TEST_CASE("Physics contact observations reject malformed point and impulse evidence", "[physics][events][manifold]") {
        PhysicsEventProjection projection(8, 8, PhysicsEventOverflowPolicy::DropNewest);
        projection.BeginTick(1);
        auto observation = Observation(1, 1, 2);
        observation.contact.pointCount = 0;
        REQUIRE_FALSE(projection.TryCapture(observation));
        observation = Observation(1, 1, 2);
        observation.contact.pointCount = MaximumPhysicsContactPoints + 1;
        REQUIRE_FALSE(projection.TryCapture(observation));
        observation = Observation(1, 1, 2);
        observation.contact.points[0].normal = {};
        REQUIRE_FALSE(projection.TryCapture(observation));
        observation = Observation(1, 1, 2);
        observation.contact.points[0].normalImpulseEstimateNewtonSeconds = -1.0F;
        REQUIRE_FALSE(projection.TryCapture(observation));
        observation.contact.points[0].normalImpulseEstimateNewtonSeconds = 1.5F;
        observation.sensor = true;
        REQUIRE_FALSE(projection.TryCapture(observation));
        observation.sensor = false;
        observation.contact.points[0].penetrationDepthMeters = -0.02F;
        REQUIRE(projection.TryCapture(observation));
        REQUIRE(projection.CompleteTick(1).HasValue());
        REQUIRE(projection.PublishedEvents().front().contact.points[0].normalImpulseEstimateNewtonSeconds == 1.5F);
        REQUIRE(projection.DroppedRecordCount() == 5);
    }

    TEST_CASE("Physics event projection bounds concurrent callback capture and reports drops", "[physics][events][projection]") {
        PhysicsEventProjection projection(8, 16, PhysicsEventOverflowPolicy::DropNewest);
        projection.BeginTick(1);
        std::atomic_bool captureFailed{};
        std::vector<std::thread> callbacks;
        callbacks.reserve(8);
        for (std::uint32_t index = 0; index < 8; ++index)
            callbacks.emplace_back([&projection, &captureFailed, index] {
                if (!projection.TryCapture(Observation(1, index + 1, 100 + index)))
                    captureFailed.store(true, std::memory_order_release);
            });
        for (auto &callback : callbacks)
            callback.join();

        const auto completed = projection.CompleteTick(1);
        REQUIRE(completed.HasValue());
        REQUIRE_FALSE(captureFailed.load(std::memory_order_acquire));
        REQUIRE(completed.Value().publishedRecordCount == 8);
        REQUIRE(completed.Value().droppedRecordCount == 0);
    }

    TEST_CASE("Body event reads apply the output budget only to exact incident records", "[physics][events][projection]") {
        PhysicsEventProjection projection(8, 8, PhysicsEventOverflowPolicy::DropNewest);
        REQUIRE(CaptureOne(projection, 1, 1, 2));
        REQUIRE(projection.TryCapture(Observation(1, 3, 4)));
        REQUIRE(projection.TryCapture(Observation(1, 5, 6)));
        REQUIRE(projection.CompleteTick(1).HasValue());
        std::array<PhysicsEventRecord, 2> records{};
        const std::array selected{Endpoint(3).body, Endpoint(4).body, Endpoint(5).body};
        const auto incident = projection.CopyPublishedBodyEvents(records, 2, selected);
        REQUIRE(incident.recordCount == 2);
        CHECK_FALSE(incident.truncated);
        CHECK(records[0].pair.first.body == Endpoint(3).body);
        CHECK(records[1].pair.second.body == Endpoint(6).body);

        const auto bounded = projection.CopyPublishedBodyEvents(records, 1, selected);
        CHECK(bounded.recordCount == 1);
        CHECK(bounded.truncated);
        CHECK(bounded.omittedRecordCount == 1);
        CHECK(projection.CopyPublishedBodyEvents(records, 2, std::array{Endpoint(4, 2).body}).recordCount == 0);
    }

    TEST_CASE("Contact and event saturation recovers a complete canonical prefix on every tick",
              "[physics][pressure][events][projection]") {
        PhysicsWorldSettingsDescriptor settings;
        settings.budgets.maximumContactPairs = 128;
        settings.budgets.maximumInFlightPairs = 128;
        settings.budgets.maximumEvents = 128;
        const auto budgets = PhysicsWorldSettings::Capture(settings).Value().Values().budgets;
        PhysicsEventProjection projection(budgets.maximumEvents, budgets.maximumInFlightPairs, budgets.eventOverflow);
        for (std::uint64_t tick = 1; tick <= 16; ++tick) {
            CAPTURE(tick);
            projection.BeginTick(tick);
            // Alternate disjoint sets: the outgoing and incoming records compete for the same output budget.
            const std::uint32_t base = tick % 2 == 1 ? 1 : 1001;
            for (auto index = budgets.maximumInFlightPairs; index > 0; --index) {
                const auto first = base + 2 * (index - 1);
                REQUIRE(projection.TryCapture(Observation(tick, first, first + 1)));
            }
            REQUIRE_FALSE(projection.TryCapture(Observation(tick, 2001, 2002)));
            const auto result = projection.CompleteTick(tick);
            REQUIRE(result.HasValue());
            REQUIRE(result.Value().overflowed);
            REQUIRE(result.Value().publishedRecordCount == budgets.maximumEvents);
            REQUIRE(result.Value().droppedRecordCount == (tick == 1 ? 1U : budgets.maximumEvents + 1));
            const auto events = projection.PublishedEvents();
            REQUIRE(events.front().pair.first.body.slot.index == 1);
            REQUIRE(events.back().pair.first.body.slot.index == 2 * budgets.maximumEvents - 1);
            REQUIRE(events.front().kind == (tick % 2 == 1 ? PhysicsEventKind::ContactBegin : PhysicsEventKind::ContactEnd));
        }
    }

    TEST_CASE("Physics event projection applies drop-newest and fail-tick overflow policies", "[physics][events][projection]") {
        SECTION("drop newest retains a coherent bounded lifecycle") {
            PhysicsEventProjection projection(1, 4, PhysicsEventOverflowPolicy::DropNewest);
            REQUIRE(CapturePair(projection, 1, 1, 2));
            REQUIRE(projection.TryCapture(Observation(1, 5, 6)));
            const auto completed = projection.CompleteTick(1);
            REQUIRE(completed.HasValue());
            REQUIRE(completed.Value().overflowed);
            REQUIRE(completed.Value().droppedRecordCount == 2);
            REQUIRE(completed.Value().publishedRecordCount == 1);
            REQUIRE(projection.DroppedRecordCount() == 2);
            std::array<PhysicsEventRecord, 1> copied{};
            const auto omitted = projection.CopyPublishedEvents(copied, 0);
            REQUIRE(omitted.recordCount == 0);
            REQUIRE(omitted.truncated);
            REQUIRE(omitted.omittedRecordCount == 1);
            REQUIRE(omitted.droppedRecordCount == 2);
            const auto retained = projection.CopyPublishedEvents(copied, 1);
            REQUIRE(retained.recordCount == 1);
            REQUIRE_FALSE(retained.truncated);
            REQUIRE(retained.omittedRecordCount == 0);
            REQUIRE(retained.droppedRecordCount == 2);
            const auto filtered = projection.CopyPublishedBodyEvents(copied, 1, std::array{Endpoint(9).body});
            CHECK_FALSE(filtered.truncated);
            CHECK(filtered.droppedRecordCount == 2);

            REQUIRE(CapturePair(projection, 2, 1, 2));
            REQUIRE(projection.CompleteTick(2).Value().publishedRecordCount == 1);
            REQUIRE(projection.PublishedEvents()[0].kind == PhysicsEventKind::ContactPersist);
        }

        SECTION("fail tick does not replace the prior publication") {
            PhysicsEventProjection projection(1, 1, PhysicsEventOverflowPolicy::FailTick);
            projection.BeginTick(1);
            REQUIRE(projection.TryCapture(Observation(1, 1, 2)));
            REQUIRE_FALSE(projection.TryCapture(Observation(1, 3, 4)));
            RequireCode(projection.CompleteTick(1), PhysicsErrors::CapacityExceeded);
            REQUIRE(projection.PublishedTick() == 0);
            REQUIRE(projection.PublishedEvents().empty());

            projection.BeginTick(2);
            REQUIRE(projection.TryCapture(Observation(2, 1, 2)));
            REQUIRE(projection.CompleteTick(2).HasValue());
            REQUIRE(projection.PublishedEvents()[0].kind == PhysicsEventKind::ContactBegin);
        }
    }
}  // namespace Horo::Physics::Detail
