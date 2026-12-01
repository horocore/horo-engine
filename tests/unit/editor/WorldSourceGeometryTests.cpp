#include "Horo/Editor/WorldSourceGeometry.h"
#include "WorldSourceTestSupport.h"

#include <cmath>
#include <limits>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using WorldSourceTestSupport::ErrorIs;
    using WorldSourceTestSupport::Source;
    namespace WS = WorldStreaming;
    using Point = Math::WorldCoordinate64;

    TEST_CASE("Every supported shape has editable canonical viewport control points", "[editor][world_document][gizmo]") {
        auto source = Source();
        std::size_t handle{};
        Point moved = Point::FromMillimeters(100, 0, 0);
        SECTION("sphere center") {}
        SECTION("sphere radius") {
            handle = 1;
            moved = Point::FromMillimeters(1500, 0, 0);
        }
        SECTION("box corner") {
            source.shape = WS::StreamingSourceBox{{}, Point::FromMillimeters(1000, 1000, 1000)};
        }
        SECTION("path vertex") {
            WS::StreamingSourcePathVolume path{.pointCount = 2, .halfExtentMillimeters = 100};
            path.points[1] = Point::FromMillimeters(1000, 0, 0);
            source.shape = path;
            handle = 1;
        }
        SECTION("path half extent") {
            WS::StreamingSourcePathVolume path{.pointCount = 2, .halfExtentMillimeters = 100};
            path.points[1] = Point::FromMillimeters(1000, 0, 0);
            source.shape = path;
            handle = 2;
        }
        SECTION("frustum plane distance") {
            WS::StreamingSourceFrustum frustum{.maximumExtentMillimeters = 1000};
            const std::array<Math::Vec3, 6> normals{{{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}};
            for (std::size_t index = 0; index < normals.size(); ++index)
                frustum.planes[index] = {normals[index], 500};
            source.shape = frustum;
            handle = 2;
            moved = Point::FromMillimeters(700, 0, 0);
        }
        const auto points = WorldSourceGizmoPoints(source);
        REQUIRE(points.HasValue());
        const auto result = MoveWorldSourceGizmo(source, handle, moved);
        REQUIRE(result.HasValue());
        CHECK(result.Value().id == source.id);
        CHECK(result.Value().revision == source.revision);
        CHECK(WorldSourceGizmoPoints(result.Value()).Value().Points()[handle] == moved);
        ErrorIs(MoveWorldSourceGizmo(source, points.Value().Points().size(), moved), "world_document.invalid");
    }

    TEST_CASE("Large global origin projection and drag preserve millimeters without signed overflow", "[editor][world_document][gizmo]") {
        const auto low = std::numeric_limits<std::int64_t>::min();
        const auto high = std::numeric_limits<std::int64_t>::max();
        for (const auto origin : {Point::FromMillimeters(high - 10000, low + 10000, 9'000'000'000'000'000),
                                  Point::FromMillimeters(low + 10000, high - 10000, -9'000'000'000'000'000)}) {
            const auto originMm = origin.Millimeters();
            const auto point = Point::FromMillimeters(originMm[0] + 1, originMm[1] - 1, originMm[2] + 1001);
            const auto local = WorldSourceViewportPoint(point, origin);
            REQUIRE(local.HasValue());
            CHECK(std::abs(local.Value().x - 0.001F) < 0.000001F);
            CHECK(WorldSourceViewportGlobal(origin, local.Value()).Value() == point);
            auto source = Source();
            source.shape = WS::StreamingSourceSphere{origin, 1};
            CHECK(WorldSourceGizmoPoints(source).Value().Points()[1].Millimeters()[0] == originMm[0] + 1);
        }
        ErrorIs(WorldSourceViewportPoint(Point::FromMillimeters(high, 0, 0), Point::FromMillimeters(low, 0, 0)),
                "world_document.unsupported");
        ErrorIs(WorldSourceViewportPoint(Point::FromMillimeters(low, 0, 0), Point::FromMillimeters(high, 0, 0)),
                "world_document.unsupported");
        ErrorIs(WorldSourceViewportGlobal(Point::FromMillimeters(high, 0, 0), {0.001F, 0, 0}), "world_document.invalid");
        ErrorIs(WorldSourceViewportGlobal(Point::FromMillimeters(low, 0, 0), {-0.001F, 0, 0}), "world_document.invalid");
        ErrorIs(WorldSourceViewportGlobal({}, {std::numeric_limits<float>::infinity(), 0, 0}), "world_document.unsupported");
    }

    TEST_CASE("Full path capacity and no-op quantized frustum handles preserve exact source values", "[editor][world_document][gizmo]") {
        auto source = Source();
        SECTION("every admitted path vertex is editable") {
            WS::StreamingSourcePathVolume path{.pointCount = WS::StreamingSourceRangeLimits::MaximumPathPointCount,
                                               .halfExtentMillimeters = 100};
            for (std::size_t index = 0; index < path.pointCount; ++index)
                path.points[index] = Point::FromMillimeters(static_cast<std::int64_t>(index) * 1000, 0, 0);
            source.shape = path;
            const auto points = WorldSourceGizmoPoints(source);
            REQUIRE(points.HasValue());
            CHECK(points.Value().Points().size() == path.pointCount + 1);
            const auto moved = MoveWorldSourceGizmo(source, path.pointCount - 1, Point::FromMillimeters(15001, 1, 0));
            REQUIRE(moved.HasValue());
            CHECK(std::get<WS::StreamingSourcePathVolume>(moved.Value().shape).points[path.pointCount - 1] ==
                  Point::FromMillimeters(15001, 1, 0));
            path.pointCount = path.points.size() + 1;
            source.shape = path;
            CHECK(WorldSourceGizmoPoints(source).HasError());
        }
        SECTION("non-axis-aligned planes do not drift when the pointer does not move") {
            WS::StreamingSourceFrustum frustum{.maximumExtentMillimeters = 2000};
            const auto diagonal = Math::TryNormalize(Math::Vec3{1, 1, 0}).Value();
            const auto perpendicular = Math::TryNormalize(Math::Vec3{1, -1, 0}).Value();
            const std::array<Math::Vec3, 6> normals{diagonal,       -diagonal,           perpendicular,
                                                    -perpendicular, Math::Vec3{0, 0, 1}, Math::Vec3{0, 0, -1}};
            for (std::size_t index = 0; index < normals.size(); ++index)
                frustum.planes[index] = {normals[index], 1000.25F};
            source.shape = frustum;
            const auto handles = WorldSourceGizmoPoints(source);
            REQUIRE(handles.HasValue());
            for (std::size_t index = 0; index < handles.Value().Points().size(); ++index) {
                const auto moved = MoveWorldSourceGizmo(source, index, handles.Value().Points()[index]);
                REQUIRE(moved.HasValue());
                CHECK(moved.Value() == source);
            }
        }
    }
}  // namespace
