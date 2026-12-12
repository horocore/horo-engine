#include "Horo/XR/XRSpatialHitTest.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <tuple>
#include <utility>

namespace Horo::XR {
    namespace {
        /** @brief Distinguishes retired geometry from a retired grant and a verified miss. */
        const ErrorCodeDescriptor *ObservationFailure(const XRPlaneSnapshot &snapshot) noexcept {
            if (snapshot.IsRetained())
                return nullptr;
            return snapshot.IsAuthorized() ? &XRErrors::TrackingSnapshotStale : &XRErrors::PermissionDenied;
        }

        /** @brief Keeps the unrounded distance until ordering is complete. The plane belongs to the queried snapshot. */
        struct PlaneIntersection final {
            double distance;
            Math::Vec3 position;
            Math::Vec3 normal;
            const XRPlaneObservation *plane;
        };

        /** @brief Restricts an infinite plane hit to the observation's finite local X/Z rectangle. */
        Result<std::optional<PlaneIntersection>> Intersect(const Math::Ray &ray, const XRPlaneObservation &plane) {
            using Outcome = Result<std::optional<PlaneIntersection>>;
            const auto normalized = Math::TryNormalize(plane.orientation.Rotate({0.0F, 1.0F, 0.0F}));
            if (normalized.HasError())
                return Outcome::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
            const auto normal = normalized.Value();
            const auto projectDirection = [&](const Math::Vec3 axis) {
                return static_cast<double>(ray.direction.x) * axis.x + static_cast<double>(ray.direction.y) * axis.y +
                       static_cast<double>(ray.direction.z) * axis.z;
            };
            const auto denominator = projectDirection(normal);
            // The finite ray range bounds shallow intersections as well as steep ones.
            if (denominator == 0.0)
                return Outcome::Success(std::nullopt);

            // Work in the observed plane's frame to avoid overflow in an absolute float plane equation.
            const double x = static_cast<double>(ray.origin.x) - plane.centerMeters.x;
            const double y = static_cast<double>(ray.origin.y) - plane.centerMeters.y;
            const double z = static_cast<double>(ray.origin.z) - plane.centerMeters.z;
            const auto projectOrigin = [&](const Math::Vec3 axis) {
                return x * axis.x + y * axis.y + z * axis.z;
            };
            const auto distance = -projectOrigin(normal) / denominator;
            if (distance < ray.minimumDistance || distance > ray.maximumDistance)
                return Outcome::Success(std::nullopt);
            const auto axisX = plane.orientation.Rotate({1.0F, 0.0F, 0.0F});
            const auto axisZ = plane.orientation.Rotate({0.0F, 0.0F, 1.0F});
            const auto localX = projectOrigin(axisX) + distance * projectDirection(axisX);
            const auto localZ = projectOrigin(axisZ) + distance * projectDirection(axisZ);
            if (std::abs(localX) > plane.extentMeters.x * 0.5 || std::abs(localZ) > plane.extentMeters.y * 0.5)
                return Outcome::Success(std::nullopt);

            // Rounding the distance before evaluating the ray can move a placement preview off its surface.
            const double worldX = ray.origin.x + distance * ray.direction.x;
            const double worldY = ray.origin.y + distance * ray.direction.y;
            const double worldZ = ray.origin.z + distance * ray.direction.z;
            constexpr auto limit = std::numeric_limits<float>::max();
            if (std::abs(worldX) > limit || std::abs(worldY) > limit || std::abs(worldZ) > limit)
                return Outcome::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
            const Math::Vec3 position{static_cast<float>(worldX), static_cast<float>(worldY), static_cast<float>(worldZ)};
            return Outcome::Success(PlaneIntersection{distance, position, normal, &plane});
        }
    }  // namespace

    /** @copydoc QueryXRPlaneHits */
    Result<XRSpatialHits> QueryXRPlaneHits(const XRPlaneSnapshot &snapshot, const XRSpatialHitRequest &request) {
        using Outcome = Result<XRSpatialHits>;
        if (request.scope != snapshot.Scope())
            return Outcome::Failure(MakeError(XRErrors::IdentityStale));
        if (const auto *failure = ObservationFailure(snapshot))
            return Outcome::Failure(MakeError(*failure));
        if (request.expectedSampledAt && *request.expectedSampledAt != snapshot.SampledAt())
            return Outcome::Failure(MakeError(XRErrors::TrackingSnapshotStale));
        if (!snapshot.SampledAt().IsValid() || !snapshot.ReadAt().IsValid() || !request.now.IsValid() || request.now < snapshot.ReadAt() ||
            request.maximumAge <= Duration{})
            return Outcome::Failure(MakeError(XRErrors::TimeDomainIncompatible));
        const auto maximumAge = std::min(request.maximumAge, snapshot.MaximumAge());
        if (request.now.Nanoseconds() - snapshot.SampledAt().Nanoseconds() > maximumAge.ToNanoseconds())
            return Outcome::Failure(MakeError(XRErrors::TrackingSnapshotStale));
        if (request.maximumHits == 0 || request.maximumHits > XRPlaneSnapshot::MaximumPlanes)
            return Outcome::Failure(MakeError(XRErrors::CapacityExceeded));
        const auto &segment = request.ray;
        const auto ray = Math::TryMakeRay(segment.origin, segment.direction, segment.minimumDistance, segment.maximumDistance);
        if (ray.HasError() || !Math::IsFinite(ray.Value().origin + ray.Value().direction * ray.Value().maximumDistance))
            return Outcome::Failure(MakeError(XRErrors::OperationInvalid));

        std::array<PlaneIntersection, XRPlaneSnapshot::MaximumPlanes> intersections{};
        std::size_t count{};
        for (const auto &plane : snapshot.Planes()) {
            const auto hit = Intersect(ray.Value(), plane);
            if (hit.HasError())
                return Outcome::Failure(hit.ErrorValue());
            if (!hit.Value())
                continue;
            if (count == request.maximumHits)
                return Outcome::Failure(MakeError(XRErrors::CapacityExceeded));
            intersections[count++] = *hit.Value();
        }
        const auto ordered = std::span{intersections}.first(count);
        std::ranges::sort(ordered, [](const PlaneIntersection &lhs, const PlaneIntersection &rhs) {
            return std::tie(lhs.distance, lhs.plane->id) < std::tie(rhs.distance, rhs.plane->id);
        });
        XRSpatialHits result{snapshot};
        for (const auto &hit : ordered) {
            const auto &plane = *hit.plane;
            const Math::RayHit intersection{static_cast<float>(hit.distance), hit.position, hit.normal};
            result.hits_[result.count_++] = {plane.id, intersection, plane.classification, plane.confidence};
        }
        if (const auto *failure = ObservationFailure(snapshot))
            return Outcome::Failure(MakeError(*failure));
        return Outcome::Success(std::move(result));
    }
}  // namespace Horo::XR
