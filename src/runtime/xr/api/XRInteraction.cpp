#include "Horo/XR/XRInteraction.h"

#include <algorithm>
#include <cmath>

namespace Horo::XR {
    namespace {
        template <typename T> Result<T> Reject(const ErrorCodeDescriptor &descriptor) {
            return Result<T>::Failure(MakeError(descriptor));
        }

        /** @brief Confirms the complete committed pose and input provenance. */
        Result<void> ValidateInteractionCutoff(const XRTrackingSnapshot &snapshot, const XRInteractionCutoff &cutoff) {
            if (const auto current = ValidateXRTrackingSnapshot(snapshot, cutoff.session, cutoff.tracking, cutoff.origin);
                current.HasError())
                return current;
            if (snapshot.SampledAt() != cutoff.sampledAt || snapshot.BindingRevision() != cutoff.bindingRevision)
                return Reject<void>(XRErrors::TrackingSnapshotStale);
            return Result<void>::Success();
        }

        /** @brief Checks whether the committed snapshot can supply active interaction evidence. */
        bool InteractionTrackingAvailable(const XRTrackingSnapshot &snapshot) noexcept {
            return snapshot.Focus() == XRTrackingFocusState::Focused && snapshot.Visibility() == XRTrackingVisibilityState::Visible &&
                   snapshot.State() == XRTrackingState::Active;
        }

        /** @brief Validates the current metric Stage bounds and their reference identities. */
        Result<XRStageBounds> ValidateStageReference(const XRReferenceSpaceSnapshot &referenceSpaces, const XRInteractionCutoff &cutoff) {
            if (referenceSpaces.session != cutoff.session)
                return Reject<XRStageBounds>(XRErrors::IdentityStale);
            if (!referenceSpaces.stage)
                return Reject<XRStageBounds>(XRErrors::OperationUnsupported);
            const auto &stage = *referenceSpaces.stage;
            const auto &view = referenceSpaces.view;
            const auto &local = referenceSpaces.local;
            const auto matches = [&](const XRCoordinateSpace &space, XRSpaceKind kind) {
                return space.id.IsValid() && space.id.session == cutoff.session && space.kind == kind &&
                       space.convention == XRCoordinateConvention::RightHandedYUpNegativeZForward;
            };
            // A Stage-based provider can omit its alternate Local reference entirely.
            const bool hasLocal = local != XRCoordinateSpace{};
            if (!matches(view, XRSpaceKind::View) || !matches(stage, XRSpaceKind::Stage) ||
                (hasLocal && !matches(local, XRSpaceKind::Local)))
                return Reject<XRStageBounds>(XRErrors::CoordinateSpaceIncompatible);
            if (view.id.slot.index == stage.id.slot.index ||
                (hasLocal && (local.id.slot.index == view.id.slot.index || local.id.slot.index == stage.id.slot.index)))
                return Reject<XRStageBounds>(XRErrors::CoordinateSpaceIncompatible);
            if (view.worldOriginRevision != cutoff.origin || stage.worldOriginRevision != cutoff.origin ||
                (hasLocal && local.worldOriginRevision != cutoff.origin))
                return Reject<XRStageBounds>(XRErrors::OriginRevisionStale);
            if (!referenceSpaces.stageBounds)
                return Reject<XRStageBounds>(XRErrors::OperationUnavailable);
            const auto bounds = *referenceSpaces.stageBounds;
            if (!std::isfinite(bounds.widthMeters) || !std::isfinite(bounds.depthMeters) || bounds.widthMeters <= 0.0F ||
                bounds.depthMeters <= 0.0F)
                return Reject<XRStageBounds>(XRErrors::OperationInvalid);
            return Result<XRStageBounds>::Success(bounds);
        }

        /** @brief Classifies the shortest horizontal clearance from the measured rectangle. */
        XRStageBoundaryProximity BoundaryProximity(const Math::Vec3 &point, XRStageBounds bounds, float warningDistanceMeters) noexcept {
            const float clearance = std::min(bounds.widthMeters * 0.5F - std::abs(point.x), bounds.depthMeters * 0.5F - std::abs(point.z));
            if (clearance < 0.0F)
                return XRStageBoundaryProximity::Outside;
            return clearance <= warningDistanceMeters ? XRStageBoundaryProximity::Near : XRStageBoundaryProximity::Inside;
        }

        /** @brief Resolves one exact controller pose or hand joint through the canonical snapshot queries. */
        Result<XRPoseSample> ResolvePose(const XRTrackingSnapshot &snapshot, const XRInteractionCutoff &cutoff,
                                         const XRInteractionProbe &probe) {
            if (const auto *controller = std::get_if<XRControllerInteractionPose>(&probe.pose)) {
                using enum XRControllerInteractionPose;
                if (*controller != Aim && *controller != Grip)
                    return Reject<XRPoseSample>(XRErrors::OperationInvalid);
                const auto kind = *controller == Aim ? XRTrackedPoseKind::Aim : XRTrackedPoseKind::Grip;
                return QueryXRTrackedPose(snapshot, probe.device, kind, cutoff.session, cutoff.tracking, cutoff.origin);
            }
            const auto joint =
                QueryXRHandJoint(snapshot, probe.device, std::get<XRHandJoint>(probe.pose), cutoff.session, cutoff.tracking, cutoff.origin);
            if (joint.HasError())
                return Result<XRPoseSample>::Failure(joint.ErrorValue());
            return Result<XRPoseSample>::Success(*joint.Value().sample);
        }

        /** @brief Tracks the one live meaning of a space slot within the already validated session and origin. */
        struct InteractionSpace final {
            Horo::Handle<XRSpaceSlotTag> slot;
            XRSpaceKind kind;

            bool ConflictsWith(const XRCoordinateSpace &space) const noexcept {
                return slot.index == space.id.slot.index && (slot.generation != space.id.slot.generation || kind != space.kind);
            }
        };

        /** @brief Checks explicit bounds and the required position/orientation of a live sample. */
        Result<XRInteractionShape> MakeGeometry(const XRPoseSample &sample, const XRInteractionProbe &probe) {
            const auto &components = sample.Components();
            if (probe.minimumConfidence <= XRTrackingConfidence::None || probe.minimumConfidence >= XRTrackingConfidence::Count)
                return Reject<XRInteractionShape>(XRErrors::OperationInvalid);
            if (!components.positionMeters.value || components.confidence < probe.minimumConfidence)
                return Reject<XRInteractionShape>(XRErrors::OperationUnavailable);
            const auto point = *components.positionMeters.value;
            if (const auto *ray = std::get_if<XRInteractionRayProbe>(&probe.shape)) {
                const auto local = ray->localDirection;
                if (!Math::IsFinite(local) || !std::isfinite(ray->maximumDistanceMeters) || ray->maximumDistanceMeters <= 0)
                    return Reject<XRInteractionShape>(XRErrors::OperationInvalid);
                const float scale = std::max({std::abs(local.x), std::abs(local.y), std::abs(local.z)});
                if (scale == 0.0F)
                    return Reject<XRInteractionShape>(XRErrors::OperationInvalid);
                if (!components.orientation.value)
                    return Reject<XRInteractionShape>(XRErrors::OperationUnavailable);
                // Unit magnitude on the dominant axis keeps normalization stable for every finite direction scale.
                const auto direction = components.orientation.value->Rotate(Math::Normalize(local / scale));
                if (!Math::IsFinite(point + direction * ray->maximumDistanceMeters))
                    return Reject<XRInteractionShape>(XRErrors::OperationInvalid);
                return Result<XRInteractionShape>::Success(Math::Ray{point, direction, 0.0F, ray->maximumDistanceMeters});
            }
            if (const auto *proximity = std::get_if<XRInteractionProximityProbe>(&probe.shape)) {
                const float radius = proximity->radiusMeters;
                const Math::Vec3 extent{radius, radius, radius};
                if (!std::isfinite(radius) || radius <= 0 || !Math::IsFinite(point - extent) || !Math::IsFinite(point + extent))
                    return Reject<XRInteractionShape>(XRErrors::OperationInvalid);
                return Result<XRInteractionShape>::Success(Math::BoundingSphere{point, radius});
            }
            return Result<XRInteractionShape>::Success(point);
        }
    }  // namespace

    /** @copydoc DescribeXRInteractionCutoff */
    XRInteractionCutoff DescribeXRInteractionCutoff(const XRTrackingSnapshot &snapshot) noexcept {
        return {snapshot.Session(), snapshot.Revision(), snapshot.WorldOriginRevision(), snapshot.SampledAt(), snapshot.BindingRevision()};
    }

    /** @copydoc QueryXRStageBoundary */
    Result<XRStageBoundaryProximity> QueryXRStageBoundary(const XRTrackingSnapshot &snapshot, const XRInteractionCutoff &cutoff,
                                                          const XRReferenceSpaceSnapshot &referenceSpaces, float warningDistanceMeters) {
        using Outcome = Result<XRStageBoundaryProximity>;
        if (!std::isfinite(warningDistanceMeters) || warningDistanceMeters < 0.0F)
            return Reject<XRStageBoundaryProximity>(XRErrors::OperationInvalid);
        if (const auto current = ValidateInteractionCutoff(snapshot, cutoff); current.HasError())
            return Outcome::Failure(current.ErrorValue());
        const auto bounds = ValidateStageReference(referenceSpaces, cutoff);
        if (bounds.HasError())
            return Outcome::Failure(bounds.ErrorValue());
        if (!InteractionTrackingAvailable(snapshot))
            return Reject<XRStageBoundaryProximity>(XRErrors::OperationUnavailable);

        const auto found = std::ranges::find_if(snapshot.Poses(), [&](const XRTrackedPoseRecord &pose) {
            return pose.kind == XRTrackedPoseKind::Head && pose.sample.Source() == referenceSpaces.view &&
                   pose.sample.Target() == *referenceSpaces.stage;
        });
        if (found == snapshot.Poses().end() || found->sample.Components().positionMeters.validity != XRPoseComponentValidity::Tracked)
            return Reject<XRStageBoundaryProximity>(XRErrors::OperationUnavailable);
        return Outcome::Success(BoundaryProximity(*found->sample.Components().positionMeters.value, bounds.Value(), warningDistanceMeters));
    }

    /** @copydoc ClassifyXRStageBoundary */
    Result<XRStageBoundaryProximity> ClassifyXRStageBoundary(const XRPoseSample &head, const XRReferenceSpaceSnapshot &referenceSpaces,
                                                             XRRuntimeTime sampledAt, float warningDistanceMeters) {
        using Outcome = Result<XRStageBoundaryProximity>;
        if (!std::isfinite(warningDistanceMeters) || warningDistanceMeters < 0.0F)
            return Reject<XRStageBoundaryProximity>(XRErrors::OperationInvalid);
        if (head.Purpose() != XRPosePurpose::SimulationInput || !sampledAt.IsValid() || head.Time().runtimeSample != sampledAt)
            return Reject<XRStageBoundaryProximity>(XRErrors::TrackingSnapshotStale);
        const XRInteractionCutoff cutoff{.session = head.Session(), .origin = head.Target().worldOriginRevision, .sampledAt = sampledAt};
        const auto bounds = ValidateStageReference(referenceSpaces, cutoff);
        if (bounds.HasError())
            return Outcome::Failure(bounds.ErrorValue());
        if (head.Source() != referenceSpaces.view || head.Target() != *referenceSpaces.stage)
            return Reject<XRStageBoundaryProximity>(XRErrors::CoordinateSpaceIncompatible);
        const auto &position = head.Components().positionMeters;
        if (position.validity != XRPoseComponentValidity::Tracked)
            return Reject<XRStageBoundaryProximity>(XRErrors::OperationUnavailable);
        return Outcome::Success(BoundaryProximity(*position.value, bounds.Value(), warningDistanceMeters));
    }

    /** @copydoc BuildXRInteractionCandidates */
    Result<XRInteractionCandidates> BuildXRInteractionCandidates(const XRTrackingSnapshot &snapshot, const XRInteractionCutoff &cutoff,
                                                                 const std::span<const XRInteractionProbe> probes) {
        using Outcome = Result<XRInteractionCandidates>;
        if (const auto current = ValidateInteractionCutoff(snapshot, cutoff); current.HasError())
            return Outcome::Failure(current.ErrorValue());
        if (probes.size() > XRInteractionCandidates::MaximumProbes)
            return Reject<XRInteractionCandidates>(XRErrors::CapacityExceeded);
        if (!InteractionTrackingAvailable(snapshot))
            return Reject<XRInteractionCandidates>(XRErrors::OperationUnavailable);

        XRInteractionCandidates result;
        result.cutoff_ = cutoff;
        XRSimulationTime simulation;
        std::array<InteractionSpace, XRInteractionCandidates::MaximumProbes> sources{};
        for (const auto &probe : probes) {
            const auto sample = ResolvePose(snapshot, cutoff, probe);
            if (sample.HasError())
                return Outcome::Failure(sample.ErrorValue());
            if (sample.Value().Target().kind != XRSpaceKind::World)
                return Reject<XRInteractionCandidates>(XRErrors::OperationUnsupported);
            if (result.count_ != 0 && sample.Value().Target() != result.values_.front().space)
                return Reject<XRInteractionCandidates>(XRErrors::CoordinateSpaceIncompatible);
            const auto &source = sample.Value().Source();
            const InteractionSpace candidate{source.id.slot, source.kind};
            const auto conflicts = [&source](const InteractionSpace &prior) {
                return prior.ConflictsWith(source);
            };
            if (candidate.ConflictsWith(sample.Value().Target()) || std::ranges::any_of(std::span{sources}.first(result.count_), conflicts))
                return Reject<XRInteractionCandidates>(XRErrors::CoordinateSpaceIncompatible);
            sources[result.count_] = candidate;
            const auto time = *sample.Value().Time().simulation;
            if (result.count_ != 0 && time != simulation)
                return Reject<XRInteractionCandidates>(XRErrors::TimeDomainIncompatible);
            simulation = time;
            const auto shape = MakeGeometry(sample.Value(), probe);
            if (shape.HasError())
                return Outcome::Failure(shape.ErrorValue());
            result.values_[result.count_++] = {probe.device, probe.pose, sample.Value().Target(), sample.Value().Components().confidence,
                                               shape.Value()};
        }
        return Outcome::Success(std::move(result));
    }
}  // namespace Horo::XR
