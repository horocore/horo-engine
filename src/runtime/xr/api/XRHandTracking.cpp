#include "Horo/XR/XRHandTracking.h"

#include "Horo/XR/XRErrors.h"
#include "Horo/XR/XRTrackingSnapshot.h"
#include "XRHandJointSpaces.h"

#include <algorithm>
#include <cmath>

namespace Horo::XR {
    namespace {
        bool ValidJointShape(const XRHandJointRecord &record) noexcept {
            if (record.hand >= XRHandedness::Count || record.joint >= XRHandJoint::Count || !record.sample)
                return false;
            return !record.radiusMeters.has_value() || (std::isfinite(*record.radiusMeters) && *record.radiusMeters >= 0);
        }
    }  // namespace

    /** @copydoc ValidateXRHandJointRecord */
    Result<void> ValidateXRHandJointRecord(const XRHandJointRecord &record, const XRSessionId &session, const XRRuntimeTime sampledAt,
                                           const XRWorldOriginRevision origin) {
        if (auto identity = ValidateXRSessionObject(record.device, session); identity.HasError())
            return identity;
        if (!ValidJointShape(record))
            return Result<void>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
        const auto &sample = *record.sample;
        if (sample.Session() != session || sample.Purpose() != XRPosePurpose::SimulationInput || sample.Time().runtimeSample != sampledAt)
            return Result<void>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
        const auto pose = XRPoseSample::Create({.session = sample.Session(),
                                                .source = sample.Source(),
                                                .target = sample.Target(),
                                                .purpose = sample.Purpose(),
                                                .time = sample.Time(),
                                                .components = sample.Components()},
                                               session, origin);
        if (pose.HasError())
            return Result<void>::Failure(pose.ErrorValue());
        if (HandTrackingInternal::SpaceConflict(sample.Source(), sample.Target()))
            return Result<void>::Failure(MakeError(XRErrors::CoordinateSpaceIncompatible));
        return Result<void>::Success();
    }

    /** @copydoc XRContactPinchGesturePolicy::Classify */
    std::optional<std::pair<XRHandGestureKind, XRTrackingConfidence>> XRContactPinchGesturePolicy::Classify(
        std::span<const XRHandJointRecord> joints) const noexcept {
        if (!HandTrackingInternal::ConsistentHandSpaces(joints))
            return std::nullopt;
        const auto &first = joints.front();
        if (!first.device.IsValid() || first.device.session != first.sample->Session() ||
            first.sample->Purpose() != XRPosePurpose::SimulationInput)
            return std::nullopt;

        const XRHandJointRecord *thumb = nullptr;
        const XRHandJointRecord *index = nullptr;
        for (std::size_t i = 0; i < joints.size(); ++i) {
            const auto &joint = joints[i];
            if (!ValidJointShape(joint) || joint.device != first.device || joint.hand != first.hand ||
                joint.sample->Time() != first.sample->Time() || (i > 0 && joints[i - 1].joint >= joint.joint))
                return std::nullopt;
            if (joint.joint == XRHandJoint::ThumbTip)
                thumb = &joint;
            if (joint.joint == XRHandJoint::IndexTip)
                index = &joint;
        }
        const auto admitsTip = [](const XRHandJointRecord *joint) {
            return joint && joint->radiusMeters && *joint->radiusMeters > 0 &&
                   joint->sample->Components().confidence == XRTrackingConfidence::High &&
                   joint->sample->Components().positionMeters.validity == XRPoseComponentValidity::Tracked;
        };
        if (!admitsTip(thumb) || !admitsTip(index))
            return std::nullopt;
        const auto &thumbPosition = *thumb->sample->Components().positionMeters.value;
        const auto &indexPosition = *index->sample->Components().positionMeters.value;
        // Widen before subtracting and squaring so finite tip geometry cannot underflow or overflow here.
        const double x = static_cast<double>(thumbPosition.x) - indexPosition.x;
        const double y = static_cast<double>(thumbPosition.y) - indexPosition.y;
        const double z = static_cast<double>(thumbPosition.z) - indexPosition.z;
        const double contact = static_cast<double>(*thumb->radiusMeters) + *index->radiusMeters;
        const double contactSquared = contact * contact;
        const double distanceSquared = x * x + y * y + z * z;
        if (!std::isfinite(contactSquared) || !std::isfinite(distanceSquared) || distanceSquared > contactSquared)
            return std::nullopt;
        return std::pair{XRHandGestureKind::Pinch, XRTrackingConfidence::High};
    }

    /** @copydoc DeriveXRHandGestures */
    Result<XRHandGestureCandidates> DeriveXRHandGestures(const XRTrackingSnapshot &snapshot, const XRSessionId &session,
                                                         XRTrackingSnapshotRevision revision, XRWorldOriginRevision origin,
                                                         const IXRHandGesturePolicy &policy) {
        using Outcome = Result<XRHandGestureCandidates>;
        if (auto current = ValidateXRTrackingSnapshot(snapshot, session, revision, origin); current.HasError())
            return Outcome::Failure(current.ErrorValue());
        XRHandGestureCandidates output;
        if (snapshot.Focus() != XRTrackingFocusState::Focused || snapshot.State() != XRTrackingState::Active)
            return Outcome::Success(output);
        const auto published = snapshot.HandJoints();
        // The policy can outlive the current publication during a synchronous owner callback.
        std::array<XRHandJointRecord, XRHandTrackingHardLimits::MaximumJoints> captured;
        std::ranges::copy(published, captured.begin());
        auto joints = std::span<const XRHandJointRecord>{captured}.first(published.size());
        while (!joints.empty()) {
            const auto &source = joints.front();
            const auto end = std::ranges::find_if(joints, [&](const XRHandJointRecord &joint) {
                return joint.device != source.device;
            });
            const auto count = static_cast<std::size_t>(end - joints.begin());
            const auto hand = joints.first(count);
            joints = joints.subspan(count);
            if (std::ranges::all_of(hand, [](const XRHandJointRecord &joint) {
                return joint.sample->Components().loss == XRTrackingLossState::FullyLost;
            }))
                continue;
            if (const auto classified = policy.Classify(hand)) {
                const auto [kind, confidence] = *classified;
                if (kind >= XRHandGestureKind::Count || confidence == XRTrackingConfidence::None ||
                    confidence >= XRTrackingConfidence::Count || output.count_ == output.values_.size())
                    return Outcome::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
                output.values_[output.count_++] = {source.device, source.hand, kind, confidence};
            }
        }
        return Outcome::Success(output);
    }
}  // namespace Horo::XR
