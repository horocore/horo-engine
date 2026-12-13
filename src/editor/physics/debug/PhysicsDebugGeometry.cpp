#include "PhysicsDebugGeometry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <variant>

namespace Horo::Editor {
    namespace {
        using Category = Physics::PhysicsDebugCategory;
        using Status = PhysicsDebugGeometryStatus;

        /** @brief Tests presentation inputs independently of publication freshness. */
        [[nodiscard]] bool ValidRequest(const PhysicsDebugGeometryRequest &request) noexcept {
            return request.world.IsValid() && request.depth <= PhysicsDebugDepth::AlwaysVisible &&
                   (!request.selectedBody || (request.selectedBody->IsValid() && request.selectedBody->world == request.world)) &&
                   std::isfinite(request.thicknessMeters) && request.thicknessMeters * 0.5F > 0 &&
                   std::isfinite(request.normalLengthMeters) && request.normalLengthMeters > request.thicknessMeters * 0.5F;
        }

        /** @brief Rejects non-unit directions and collapsed or overflowing faces before writing a marker. */
        void AppendMarker(const Math::Vec3 point, const std::optional<Math::Vec3> normal, const PhysicsDebugGeometryRequest &request,
                          std::span<Math::Vec3> output, PhysicsDebugGeometry &geometry) noexcept {
            const auto axis = normal.value_or(Math::Vec3{0, 1, 0});
            if (!Math::IsFinite(point) || !Math::IsFinite(axis) || std::abs(Math::Dot(axis, axis) - 1.F) > 1.0e-4F) {
                ++geometry.invalidSamples;
                return;
            }
            const float radius = request.thicknessMeters * 0.5F;
            const auto reference = std::abs(axis.y) < 0.9F ? Math::Vec3{0, 1, 0} : Math::Vec3{1, 0, 0};
            const auto u = Math::Normalize(Math::Cross(axis, reference)) * radius;
            const auto v = Math::Cross(axis, u);
            const std::array ring{point + u, point + v, point - u, point - v};
            const auto tip = point + axis * (normal ? request.normalLengthMeters : radius);
            const auto base = point - axis * radius;
            std::array<Math::Vec3, PhysicsDebugMarkerVertices> vertices;
            for (std::size_t i = 0; i < ring.size(); ++i) {
                const auto a = ring[i];
                const auto b = ring[(i + 1) % ring.size()];
                const std::array faces{tip, a, b, base, b, a};
                std::copy(faces.begin(), faces.end(), vertices.data() + i * faces.size());
            }
            for (std::size_t i = 0; i < vertices.size(); i += 3) {
                const auto cross = Math::Cross(vertices[i + 1] - vertices[i], vertices[i + 2] - vertices[i]);
                const float volume = Math::Dot(cross, vertices[i] - point);
                if (!std::isfinite(volume) || volume <= 0.F) {
                    ++geometry.invalidSamples;
                    return;
                }
            }
            const auto offset = geometry.requiredVertexCount;
            geometry.requiredVertexCount += vertices.size();
            if (geometry.requiredVertexCount <= output.size()) {
                std::copy(vertices.begin(), vertices.end(), output.data() + offset);
                geometry.batch.positions = output.first(geometry.requiredVertexCount);
            }
        }

        /** @brief Uses the first canonical surface and its normal toward the second, regardless of filter ordering. */
        void AppendContact(const Physics::PhysicsEventRecord &event, const PhysicsDebugGeometryRequest &request,
                           std::span<Math::Vec3> output, PhysicsDebugGeometry &geometry) noexcept {
            if (request.selectedBody && event.pair.first.body != *request.selectedBody && event.pair.second.body != *request.selectedBody)
                return;
            if (event.kind != Physics::PhysicsEventKind::ContactBegin && event.kind != Physics::PhysicsEventKind::ContactPersist) {
                if (event.kind > Physics::PhysicsEventKind::TriggerExit)
                    ++geometry.invalidSamples;
                return;
            }
            const auto &contact = event.contact;
            if (contact.pointCount > contact.points.size()) {
                ++geometry.invalidSamples;
                return;
            }
            geometry.omittedContactPoints |= contact.omittedPointCount != 0;
            for (const auto &point : std::span{contact.points}.first(contact.pointCount))
                AppendMarker(point.positionOnFirst, point.normal, request, output, geometry);
        }
    }  // namespace

    /** @copydoc BuildPhysicsDebugGeometry */
    PhysicsDebugGeometry BuildPhysicsDebugGeometry(const Physics::PhysicsDebugSnapshot &snapshot,
                                                   const PhysicsDebugGeometryRequest &request, std::span<Math::Vec3> output) noexcept {
        PhysicsDebugGeometry geometry;
        if (!ValidRequest(request))
            return geometry;
        if (!snapshot.Matches(request.world, request.published))
            return {.status = Status::StalePublication};
        const auto category = request.category;
        if (category != Category::Contact && category != Category::Query)
            return {.status = Status::UnsupportedCategory};
        geometry.evidence = snapshot.Evidence(category);
        if (geometry.evidence.availability != Physics::PhysicsDebugAvailability::Available)
            return {.status = Status::Unavailable};
        geometry.status = Status::Ready;
        geometry.depth = request.depth;
        geometry.batch.topology = ViewportGridPrimitiveTopology::Triangles;
        geometry.batch.color = category == Category::Contact ? Math::Vec3{1.F, 0.55F, 0.1F} : Math::Vec3{0.1F, 0.85F, 1.F};
        for (const auto &record : snapshot.Records(category)) {
            if (const auto *contact = std::get_if<Physics::PhysicsDebugContact>(&record))
                AppendContact(contact->event, request, output, geometry);
            else if (const auto *query = std::get_if<Physics::PhysicsDebugQuery>(&record)) {
                if (!request.selectedBody || query->hit.body == *request.selectedBody)
                    AppendMarker(query->hit.position, query->hit.normal, request, output, geometry);
            }
        }
        return geometry;
    }
}  // namespace Horo::Editor
