#pragma once

/** @file XRSpatialHitTest.h @brief Bounded World-space hit tests over admitted plane observations. */
#include "Horo/XR/XRPlaneTracking.h"

#include <optional>

namespace Horo::XR {
    /** @brief Exact live plane scope and finite World-space ray segment for one read-only query. */
    struct XRSpatialHitRequest final {
        XRPlaneScope scope;
        Math::Ray ray;
        XRRuntimeTime now;   /**< Consumer's query time. A live host also applies its authoritative tracking cutoff. */
        Duration maximumAge; /**< Consumer age bound, which can only narrow the producer limit. */
        std::uint32_t maximumHits{};
        std::optional<XRRuntimeTime> expectedSampledAt{}; /**< Pins a previously observed sample when validating a placement preview. */
    };

    /** @brief One bounded surface hit. A hit carries no Scene mutation or placement authority. */
    struct XRSpatialHit final {
        XRPlaneId plane;
        Math::RayHit intersection;
        XRPlaneClassification classification{XRPlaneClassification::Unknown};
        XRTrackingConfidence confidence{XRTrackingConfidence::None};
    };

    /** @brief Complete immutable hit batch with the source scope and observation revision. */
    class XRSpatialHits final {
    public:
        XRSpatialHits() = default;

        /** @return Purpose-bound World scope used by each hit. */
        [[nodiscard]] const XRPlaneScope &Source() const noexcept {
            return source_;
        }

        /** @return Exact runtime timestamp of the observed source batch. */
        [[nodiscard]] XRRuntimeTime SampledAt() const noexcept {
            return sampledAt_;
        }

        /** @return True while the original plane grant still authorizes access. */
        [[nodiscard]] bool IsAuthorized() const noexcept {
            return XRPlaneSnapshot::GrantActive(authority_.get());
        }

        /** @return Whether the original observation has survived grant and empty-batch withdrawal. */
        [[nodiscard]] bool IsRetained() const noexcept {
            return XRPlaneSnapshot::RetainsSample(authority_.get(), sampledAt_);
        }

        /** @return Matches ordered by distance and identity, or an empty span after withdrawal.
         * @pre Reacquire the span on use rather than retaining it across a change in owner authority.
         */
        [[nodiscard]] std::span<const XRSpatialHit> Hits() const noexcept {
            if (!IsRetained())
                return {};
            return std::span{hits_}.first(count_);
        }

    private:
        friend Result<XRSpatialHits> QueryXRPlaneHits(const XRPlaneSnapshot &, const XRSpatialHitRequest &);

        /** @brief Retains the publication's exact grant and sample identity for the derived hit batch. */
        explicit XRSpatialHits(const XRPlaneSnapshot &snapshot) noexcept
            : source_(snapshot.Scope()), sampledAt_(snapshot.SampledAt()), authority_(snapshot.authority_) {}

        XRPlaneScope source_;
        XRRuntimeTime sampledAt_;
        std::shared_ptr<const XRPlaneSnapshot::EvidenceAuthority> authority_;
        std::array<XRSpatialHit, XRPlaneSnapshot::MaximumPlanes> hits_{};
        std::uint32_t count_{};
    };

    /** @brief Intersects a validated ray segment with each bounded observed rectangle.
     * @pre The caller revalidates current permission and World scope with the observation owner before obtaining the snapshot.
     * @param snapshot Current immutable observations from the exact host publication.
     * @param request Expected scope and age, geometric ray, and maximum complete hit count.
     * @return Complete ordered hits or typed permission, stale, malformed, or over-capacity failure.
     * @note This operation does not read a native provider or submit a gameplay, Physics, or editor placement. */
    [[nodiscard]] Result<XRSpatialHits> QueryXRPlaneHits(const XRPlaneSnapshot &snapshot, const XRSpatialHitRequest &request);
}  // namespace Horo::XR
