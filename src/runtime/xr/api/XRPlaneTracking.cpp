#include "Horo/XR/XRPlaneTracking.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <new>
#include <utility>

namespace Horo::XR {
    /** @brief One grant-owned cutoff. The owner writes it and retained snapshots may read it concurrently. */
    struct XRPlaneSnapshot::EvidenceAuthority final {
        static constexpr std::int64_t Revoked = -1;
        std::atomic<std::int64_t> earliest{}; /**< Earliest retained batch time, or zero before the first publication. */
    };

    namespace {
        /** @brief Validates the application-owned plane clearance and coordinate identity. */
        bool ValidScope(const XRPlaneScope &scope) noexcept {
            return scope.session.IsValid() && scope.grant.IsValid() && scope.space.id.IsValid() &&
                   scope.space.id.session == scope.session && scope.space.kind == XRSpaceKind::World &&
                   scope.space.worldOriginRevision.IsValid() &&
                   scope.space.convention == XRCoordinateConvention::RightHandedYUpNegativeZForward;
        }

        /** @brief Validates channel values without fabricating confidence or spatial dimensions. */
        bool ValidPlane(const XRPlaneObservation &plane, const XRSessionId &session) noexcept {
            return plane.id.IsValid() && plane.id.session == session && Math::IsFinite(plane.centerMeters) &&
                   std::isfinite(plane.extentMeters.x) && plane.extentMeters.x > 0.0F && std::isfinite(plane.extentMeters.y) &&
                   plane.extentMeters.y > 0.0F && plane.classification < XRPlaneClassification::Count &&
                   (plane.confidence == XRTrackingConfidence::Low || plane.confidence == XRTrackingConfidence::High);
        }
    }  // namespace

    /** @copydoc XRPlaneSnapshot::IsAuthorized */
    bool XRPlaneSnapshot::IsAuthorized() const noexcept {
        return GrantActive(authority_.get());
    }

    /** @copydoc XRPlaneSnapshot::IsRetained */
    bool XRPlaneSnapshot::IsRetained() const noexcept {
        return RetainsSample(authority_.get(), sampledAt_);
    }

    /** @copydoc XRPlaneSnapshot::RetainsObservation */
    bool XRPlaneSnapshot::RetainsObservation(const XRRuntimeTime sampledAt) const noexcept {
        return sampledAt.IsValid() && sampledAt <= sampledAt_ && sampledAt_ <= readAt_ &&
               readAt_.Nanoseconds() - sampledAt.Nanoseconds() <= maximumAge_.ToNanoseconds() && RetainsSample(authority_.get(), sampledAt);
    }

    /** @copydoc XRPlaneSnapshot::GrantActive */
    bool XRPlaneSnapshot::GrantActive(const EvidenceAuthority *authority) noexcept {
        return authority && authority->earliest.load(std::memory_order_acquire) != EvidenceAuthority::Revoked;
    }

    /** @copydoc XRPlaneSnapshot::RetainsSample */
    bool XRPlaneSnapshot::RetainsSample(const EvidenceAuthority *authority, XRRuntimeTime sampledAt) noexcept {
        if (!authority)
            return false;
        const auto earliest = authority->earliest.load(std::memory_order_acquire);
        return earliest != EvidenceAuthority::Revoked && sampledAt.Nanoseconds() >= earliest;
    }

    /** @copydoc XRPlanePublication::~XRPlanePublication */
    XRPlanePublication::~XRPlanePublication() {
        Revoke();
    }

    /** @copydoc XRPlanePublication::Activate */
    Result<void> XRPlanePublication::Activate(const XRPlaneScope &scope, const XRPlaneLimits &limits) {
        if (!ValidScope(scope) || limits.maximumPlanes == 0 || limits.minimumUpdateInterval <= Duration{} ||
            limits.maximumAge <= Duration{})
            return Result<void>::Failure(MakeError(XRErrors::OperationInvalid));
        if (limits.maximumPlanes > XRPlaneSnapshot::MaximumPlanes)
            return Result<void>::Failure(MakeError(XRErrors::CapacityExceeded));
        if (active_.grant.IsValid())
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        if (scope.grant <= lastGrant_)
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        try {
            authority_ = std::make_shared<XRPlaneSnapshot::EvidenceAuthority>();
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(MakeError(XRErrors::CapacityExceeded));
        }
        active_ = scope;
        lastGrant_ = scope.grant;
        limits_ = limits;
        return Result<void>::Success();
    }

    /** @copydoc XRPlanePublication::IsDue */
    Result<bool> XRPlanePublication::IsDue(const XRPlaneScope &scope, XRRuntimeTime now) const {
        if (!active_.grant.IsValid())
            return Result<bool>::Failure(MakeError(XRErrors::OperationUnavailable));
        if (scope != active_)
            return Result<bool>::Failure(MakeError(XRErrors::IdentityStale));
        if (!now.IsValid() || (current_ && now < current_->SampledAt()))
            return Result<bool>::Failure(MakeError(XRErrors::TimeDomainIncompatible));
        return Result<bool>::Success(!current_ || now.Nanoseconds() - current_->SampledAt().Nanoseconds() >=
                                                      limits_.minimumUpdateInterval.ToNanoseconds());
    }

    /** @copydoc XRPlanePublication::Publish */
    Result<void> XRPlanePublication::Publish(const XRPlaneScope &scope, XRRuntimeTime sampledAt,
                                             std::span<const XRPlaneObservation> planes) {
        const auto due = IsDue(scope, sampledAt);
        if (due.HasError())
            return Result<void>::Failure(due.ErrorValue());
        if (!due.Value())
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));
        if (planes.size() > limits_.maximumPlanes)
            return Result<void>::Failure(MakeError(XRErrors::CapacityExceeded));

        XRPlaneSnapshot candidate;
        candidate.scope_ = scope;
        candidate.sampledAt_ = sampledAt;
        candidate.maximumAge_ = limits_.maximumAge;
        candidate.authority_ = authority_;
        auto previous = current_ ? current_->Planes() : std::span<const XRPlaneObservation>{};
        for (const auto &plane : planes) {
            // Every validated plane belongs to this session, so slot order also excludes two live generations of one slot.
            if (!ValidPlane(plane, scope.session) ||
                (candidate.count_ != 0 && candidate.planes_[candidate.count_ - 1].id.slot.index >= plane.id.slot.index))
                return Result<void>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
            while (!previous.empty() && previous.front().id.slot.index < plane.id.slot.index)
                previous = previous.subspan(1);
            if (!previous.empty() && previous.front().id.slot.index == plane.id.slot.index &&
                plane.id.slot.generation < previous.front().id.slot.generation)
                return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
            const auto orientation = plane.orientation.TryNormalized();
            if (orientation.HasError())
                return Result<void>::Failure(MakeError(XRErrors::PoseInvalid));
            auto &stored = candidate.planes_[candidate.count_++];
            stored = plane;
            stored.orientation = orientation.Value();
        }
        // A hit or miss describes a complete batch. Plane loss withdraws all earlier batches.
        auto earliest = sampledAt.Nanoseconds();
        if (current_ && !planes.empty() &&
            std::ranges::includes(candidate.Planes(), current_->Planes(), std::ranges::less{}, &XRPlaneObservation::id,
                                  &XRPlaneObservation::id)) {
            // Even unchanged geometry cannot extend the producer's lifetime for an older observation.
            const auto oldestAllowed = sampledAt.Nanoseconds() - limits_.maximumAge.ToNanoseconds();
            earliest = std::max(authority_->earliest.load(std::memory_order_relaxed), oldestAllowed);
        }
        authority_->earliest.store(earliest, std::memory_order_release);
        current_ = std::move(candidate);
        return Result<void>::Success();
    }

    /** @copydoc XRPlanePublication::Read */
    Result<XRPlaneSnapshot> XRPlanePublication::Read(const XRPlaneScope &scope, XRRuntimeTime now) const {
        using Outcome = Result<XRPlaneSnapshot>;
        if (!active_.grant.IsValid())
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        if (scope != active_)
            return Outcome::Failure(MakeError(XRErrors::IdentityStale));
        if (!current_)
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        const auto sample = current_->SampledAt();
        if (!now.IsValid() || now < sample)
            return Outcome::Failure(MakeError(XRErrors::TimeDomainIncompatible));
        if (now.Nanoseconds() - sample.Nanoseconds() > limits_.maximumAge.ToNanoseconds())
            return Outcome::Failure(MakeError(XRErrors::TrackingSnapshotStale));
        auto snapshot = *current_;
        snapshot.readAt_ = now;
        return Outcome::Success(std::move(snapshot));
    }

    /** @copydoc XRPlanePublication::Revoke */
    void XRPlanePublication::Revoke() noexcept {
        if (authority_) {
            authority_->earliest.store(XRPlaneSnapshot::EvidenceAuthority::Revoked, std::memory_order_release);
            authority_.reset();
        }
        current_.reset();
        active_ = {};
        limits_ = {};
    }
}  // namespace Horo::XR
