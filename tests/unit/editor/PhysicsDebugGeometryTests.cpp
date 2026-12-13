#include "PhysicsDebugGeometry.h"
#include "editor/renderer/grid/ViewportOverlayTriangles.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <memory>
#include <span>

namespace Horo::Editor {
    namespace {
        using Category = Physics::PhysicsDebugCategory;
        using Status = PhysicsDebugGeometryStatus;
        using Record = Physics::PhysicsDebugRecord;

        /** @brief Fixed publication and independent marker storage for each debug geometry case. */
        struct DebugFixture {
            Physics::PhysicsWorldId world = Physics::PhysicsWorldId::Create(914).Value();
            Physics::BodyHandle first{world, {0, 1}};
            Physics::BodyHandle second{world, {1, 2}};
            PhysicsDebugGeometryRequest request{.world = world, .published = {.completedTick = 3, .publicationRevision = 4}};
            std::array<Math::Vec3, 2 * PhysicsDebugMarkerVertices> vertices{};

            /** @brief Copies the supplied records through the same bounded public API as a completed tick. */
            std::shared_ptr<const Physics::PhysicsDebugSnapshot> Capture(std::span<const Record> records, std::uint64_t truncated = 0,
                                                                         std::uint64_t dropped = 0) const {
                Physics::PhysicsDebugSource source{.world = world, .simulationTick = 3, .publicationRevision = 4};
                const auto index = static_cast<std::size_t>(request.category);
                source.categories[index] = {Physics::PhysicsDebugAvailability::Available, records, truncated, dropped};
                Physics::PhysicsDebugBudget budget;
                budget.maximumPayloadBytes = Physics::MaximumPhysicsDebugPayloadBytes;
                budget.categories[index] = {Physics::MaximumPhysicsDebugRecords, budget.maximumPayloadBytes};
                const auto result = Physics::CapturePhysicsDebugSnapshot(source, request.published, budget);
                REQUIRE(result.HasValue());
                return result.Value();
            }

            /** @brief Supplies a canonical first-to-second contact. */
            Physics::PhysicsDebugContact Contact() const {
                Physics::PhysicsDebugContact contact;
                contact.event.simulationTick = 3;
                contact.event.pair.first.body = first;
                contact.event.pair.second.body = second;
                contact.event.contact.pointCount = 1;
                contact.event.contact.points[0].positionOnFirst = {3, 4, 5};
                contact.event.contact.points[0].normal = {1, 0, 0};
                return contact;
            }

            /** @brief Supplies a caller-captured hit without normal evidence. */
            Physics::PhysicsDebugQuery Query() const {
                Physics::PhysicsDebugQuery query;
                query.hit.body = first;
                query.hit.shape = {world, {0, 2}};
                query.hit.position = {2, 3, 4};
                return query;
            }
        };
    }  // namespace

    TEST_CASE("Detached contact geometry enters the shared viewport triangle path without a live world",
              "[physics][editor][debug][overlay]") {
        DebugFixture fixture;
        const std::array records{Record{fixture.Contact()}};
        const auto snapshot = fixture.Capture(records);
        const auto result = BuildPhysicsDebugGeometry(*snapshot, fixture.request, fixture.vertices);
        REQUIRE(result.Complete());
        std::array<Render::MeshVertex, PhysicsDebugMarkerVertices> vertices;
        std::size_t count{};
        REQUIRE(BuildViewportOverlayTriangles({result.batch, {}, {1280, 720}, 1.F}, vertices, count));
        REQUIRE(count == PhysicsDebugMarkerVertices);
        for (std::size_t index = 0; index < count; ++index)
            CHECK(vertices[index].position == result.batch.positions[index]);
    }

    TEST_CASE_METHOD(DebugFixture, "Contact geometry uses exact body generations and meter-scale canonical normals",
                     "[physics][debug-geometry]") {
        const auto snapshot = Capture(std::array<Record, 1>{Contact()});
        request.selectedBody = second;
        request.thicknessMeters = 0.5F;
        request.normalLengthMeters = 1.F;
        request.depth = PhysicsDebugDepth::AlwaysVisible;
        const auto geometry = BuildPhysicsDebugGeometry(*snapshot, request, vertices);
        REQUIRE(geometry.Complete());
        CHECK(geometry.depth == PhysicsDebugDepth::AlwaysVisible);
        CHECK(geometry.batch.topology == ViewportGridPrimitiveTopology::Triangles);
        REQUIRE(geometry.batch.positions.size() == PhysicsDebugMarkerVertices);
        CHECK(geometry.batch.positions.data() == vertices.data());
        CHECK(vertices[0] == Math::Vec3{4, 4, 5});
        CHECK(Math::Length(vertices[1] - vertices[2]) > 0.F);
        CHECK(Math::Length(vertices[1] - Math::Vec3{3, 4, 5}) == 0.25F);
        request.selectedBody = Physics::BodyHandle{world, {1, 1}};
        CHECK(BuildPhysicsDebugGeometry(*snapshot, request, vertices).batch.positions.empty());
        request.selectedBody = first;
        CHECK(BuildPhysicsDebugGeometry(*snapshot, request, vertices).requiredVertexCount == PhysicsDebugMarkerVertices);
    }

    TEST_CASE_METHOD(DebugFixture, "Query point markers invent no normal and preserve only complete triangles",
                     "[physics][debug-geometry]") {
        request.category = Category::Query;
        request.thicknessMeters = 0.25F;
        request.normalLengthMeters = 1.F;
        auto hit = Query();
        hit.hit.normal = Math::Vec3{0, -1, 0};
        const auto snapshot = Capture(std::array<Record, 2>{Query(), hit});
        const auto shortOutput = BuildPhysicsDebugGeometry(*snapshot, request, std::span{vertices}.first(vertices.size() - 1));
        CHECK_FALSE(shortOutput.Complete());
        CHECK(shortOutput.requiredVertexCount == vertices.size());
        REQUIRE(shortOutput.batch.positions.size() == PhysicsDebugMarkerVertices);
        for (auto vertex : shortOutput.batch.positions)
            CHECK(Math::Length(vertex - hit.hit.position) == 0.125F);
        CHECK(vertices[PhysicsDebugMarkerVertices] == Math::Vec3{});
        const auto full = BuildPhysicsDebugGeometry(*snapshot, request, vertices);
        REQUIRE(full.Complete());
        CHECK(full.depth == PhysicsDebugDepth::SceneTested);
        CHECK(vertices[PhysicsDebugMarkerVertices] == Math::Vec3{2, 2, 4});
        request.selectedBody = second;
        CHECK(BuildPhysicsDebugGeometry(*snapshot, request, vertices).batch.positions.empty());
    }

    TEST_CASE_METHOD(DebugFixture, "Debug categories distinguish missing evidence from empty and stale publications",
                     "[physics][debug-geometry]") {
        const auto snapshot = Capture({});
        CHECK(BuildPhysicsDebugGeometry(*snapshot, request, vertices).Complete());
        request.category = Category::Query;
        CHECK(BuildPhysicsDebugGeometry(*snapshot, request, vertices).status == Status::Unavailable);
        request.category = Category::Body;
        CHECK(BuildPhysicsDebugGeometry(*snapshot, request, vertices).status == Status::UnsupportedCategory);
        request.category = Category::Contact;
        ++request.published.publicationRevision;
        CHECK(BuildPhysicsDebugGeometry(*snapshot, request, vertices).status == Status::StalePublication);
        --request.published.publicationRevision;
        ++request.published.completedTick;
        CHECK(BuildPhysicsDebugGeometry(*snapshot, request, vertices).status == Status::StalePublication);
        --request.published.completedTick;
        request.world = Physics::PhysicsWorldId::Create(915).Value();
        CHECK(BuildPhysicsDebugGeometry(*snapshot, request, vertices).status == Status::StalePublication);
        request.selectedBody = first;
        CHECK(BuildPhysicsDebugGeometry(*snapshot, request, vertices).status == Status::InvalidRequest);
    }

    TEST_CASE_METHOD(DebugFixture, "Contact loss and malformed evidence cannot overrun or fabricate markers", "[physics][debug-geometry]") {
        auto malformed = Contact();
        malformed.event.contact.pointCount = Physics::MaximumPhysicsContactPoints + 1;
        auto trigger = Contact();
        trigger.event.kind = Physics::PhysicsEventKind::TriggerEnter;
        auto partial = Contact();
        partial.event.kind = Physics::PhysicsEventKind::ContactPersist;
        partial.event.contact.omittedPointCount = 2;
        const auto snapshot = Capture(std::array<Record, 3>{malformed, trigger, partial}, 3, 4);
        const auto geometry = BuildPhysicsDebugGeometry(*snapshot, request, vertices);
        CHECK_FALSE(geometry.Complete());
        CHECK(geometry.invalidSamples == 1);
        CHECK(geometry.requiredVertexCount == PhysicsDebugMarkerVertices);
        CHECK(geometry.omittedContactPoints);
        CHECK(geometry.evidence.truncated == 3);
        CHECK(geometry.evidence.dropped == 4);
    }

    TEST_CASE_METHOD(DebugFixture, "Debug geometry rejects nonfinite and unrepresentable markers", "[physics][debug-geometry]") {
        request.category = Category::Query;
        auto invalid = Query();
        invalid.hit.normal = Math::Vec3{};
        auto overflow = Query();
        overflow.hit.position.x = std::numeric_limits<float>::max();
        auto nonfinite = Query();
        nonfinite.hit.position.z = std::numeric_limits<float>::quiet_NaN();
        const auto snapshot = Capture(std::array<Record, 3>{invalid, overflow, nonfinite});
        const auto geometry = BuildPhysicsDebugGeometry(*snapshot, request, vertices);
        CHECK_FALSE(geometry.Complete());
        CHECK(geometry.invalidSamples == 3);
        CHECK(geometry.batch.positions.empty());
        request.thicknessMeters = 0.F;
        CHECK(BuildPhysicsDebugGeometry(*snapshot, request, vertices).status == Status::InvalidRequest);
        request.thicknessMeters = 0.1F;
        request.normalLengthMeters = std::numeric_limits<float>::infinity();
        CHECK(BuildPhysicsDebugGeometry(*snapshot, request, vertices).status == Status::InvalidRequest);
        request.normalLengthMeters = 1.F;
        request.depth = static_cast<PhysicsDebugDepth>(255);
        CHECK(BuildPhysicsDebugGeometry(*snapshot, request, vertices).status == Status::InvalidRequest);
    }
}  // namespace Horo::Editor
