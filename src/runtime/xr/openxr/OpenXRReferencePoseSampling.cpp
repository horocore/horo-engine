#include "host/OpenXRActionBindings.h"

#include <cmath>
#include <utility>

namespace Horo::XR::OpenXRInternal {
    namespace {
        const ErrorDomainId PoseLocationDomain{"horo.xr.openxr.pose_location"};
        const ErrorCodeDescriptor PoseLocationSessionLost{.domain = PoseLocationDomain,
                                                          .code = ErrorCode{"xr.openxr.pose_location.session_lost"},
                                                          .defaultSeverity = ErrorSeverity::Error,
                                                          .summary = "Native pose location lost its OpenXR session.",
                                                          .remediationHint = {},
                                                          .deprecatedBy = std::nullopt};
        const ErrorCodeDescriptor PoseLocationInstanceLost{.domain = PoseLocationDomain,
                                                           .code = ErrorCode{"xr.openxr.pose_location.instance_lost"},
                                                           .defaultSeverity = ErrorSeverity::Error,
                                                           .summary = "Native pose location lost its OpenXR instance.",
                                                           .remediationHint = {},
                                                           .deprecatedBy = std::nullopt};

        /** @brief Retains the exact ownership loss without replacing the existing native diagnostic. */
        Error WithPoseLocationOwnerLoss(Error error, const XrResult result) {
            const auto loss = ClassifyOwnerLoss(result);
            if (loss == NativeOwnerLoss::None)
                return error;
            const auto &cause = loss == NativeOwnerLoss::Instance ? PoseLocationInstanceLost : PoseLocationSessionLost;
            return WithCause(std::move(error), MakeError(cause));
        }

        /** @brief Decodes a fully tracked rigid calibration pose without normalizing invalid native data. */
        Result<Math::Transform> DecodeCalibrationPose(const XrSpaceLocation &location) {
            using Pose = Result<Math::Transform>;
            constexpr XrSpaceLocationFlags complete = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT |
                                                      XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
            if (location.locationFlags != complete)
                return Pose::Failure(MakeError(XRErrors::OperationUnavailable, "OpenXR calibration requires a fully tracked relation."));
            const auto &native = location.pose;
            const Math::Vec3 position{native.position.x, native.position.y, native.position.z};
            const Math::Quaternion orientation{native.orientation.x, native.orientation.y, native.orientation.z, native.orientation.w};
            const auto lengthSquared = Math::LengthSquared(Math::Vec4{orientation.x, orientation.y, orientation.z, orientation.w});
            constexpr float UnitTolerance = 1.0e-4F;
            if (!Math::IsFinite(position) || !std::isfinite(lengthSquared) || std::abs(lengthSquared - 1.0F) > UnitTolerance)
                return Pose::Failure(MakeError(XRErrors::PoseInvalid));
            return Pose::Success({position, orientation});
        }

        /** @brief Checks whether the inset shares the peripheral eye pose for the valid native components. */
        bool SameEyePose(const XrPosef &peripheral, const XrPosef &inset, const XrViewStateFlags flags) noexcept {
            if (const auto &a = peripheral.position, &b = inset.position;
                (flags & XR_VIEW_STATE_POSITION_VALID_BIT) && (a.x != b.x || a.y != b.y || a.z != b.z))
                return false;
            if (!(flags & XR_VIEW_STATE_ORIENTATION_VALID_BIT))
                return true;
            const auto &a = peripheral.orientation;
            const auto &b = inset.orientation;
            return std::array{a.x, a.y, a.z, a.w} == std::array{b.x, b.y, b.z, b.w};
        }

        /** @brief Validates the complete native ABI, independent component flags and asymmetric view ranges. */
        Result<void> ValidatePresentationViews(const NativeProjectionViews &output, const XrViewState &state, std::uint32_t expectedViews) {
            if (constexpr XrViewStateFlags known = XR_VIEW_STATE_ORIENTATION_VALID_BIT | XR_VIEW_STATE_POSITION_VALID_BIT |
                                                   XR_VIEW_STATE_ORIENTATION_TRACKED_BIT | XR_VIEW_STATE_POSITION_TRACKED_BIT;
                state.type != XR_TYPE_VIEW_STATE || state.next || output.count != expectedViews || (state.viewStateFlags & ~known) != 0 ||
                ((state.viewStateFlags & XR_VIEW_STATE_POSITION_TRACKED_BIT) &&
                 !(state.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT)) ||
                ((state.viewStateFlags & XR_VIEW_STATE_ORIENTATION_TRACKED_BIT) &&
                 !(state.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT)))
                return Result<void>::Failure(MakeError(XRErrors::PoseInvalid));
            for (const auto &view : std::span{output.views}.first(output.count)) {
                constexpr float rightAngle = 1.57079632679489661923F;
                if (const auto &fov = view.fov; view.type != XR_TYPE_VIEW || view.next || !std::isfinite(fov.angleLeft) ||
                                                !std::isfinite(fov.angleRight) || !std::isfinite(fov.angleDown) ||
                                                !std::isfinite(fov.angleUp) || fov.angleLeft <= -rightAngle ||
                                                fov.angleRight >= rightAngle || fov.angleDown <= -rightAngle || fov.angleUp >= rightAngle ||
                                                fov.angleLeft >= fov.angleRight || fov.angleDown >= fov.angleUp)
                    return Result<void>::Failure(MakeError(XRErrors::ViewPlanInvalid));
                if ((state.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT) &&
                    !Math::IsFinite(Math::Vec3{view.pose.position.x, view.pose.position.y, view.pose.position.z}))
                    return Result<void>::Failure(MakeError(XRErrors::PoseInvalid));
                if ((state.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) &&
                    Math::Quaternion{view.pose.orientation.x, view.pose.orientation.y, view.pose.orientation.z, view.pose.orientation.w}
                        .TryNormalized()
                        .HasError())
                    return Result<void>::Failure(MakeError(XRErrors::PoseInvalid));
            }
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc PoseLocationOwnerLoss */
    NativeOwnerLoss PoseLocationOwnerLoss(const Error &error) noexcept {
        if (ErrorChainContains(error, PoseLocationDomain, PoseLocationInstanceLost.code))
            return NativeOwnerLoss::Instance;
        return ErrorChainContains(error, PoseLocationDomain, PoseLocationSessionLost.code) ? NativeOwnerLoss::Session
                                                                                           : NativeOwnerLoss::None;
    }

    /** @copydoc OpenXRActionBindings::Tracking::PresentationReference */
    Result<XRPoseDescriptor> OpenXRActionBindings::Tracking::PresentationReference(const TrackingContext &context,
                                                                                   const XRTimeEvidence &time) const {
        XrSpaceVelocity velocity{XR_TYPE_SPACE_VELOCITY};
        XrSpaceLocation reference{XR_TYPE_SPACE_LOCATION, &velocity};
        if (const auto transformed = context.DispatchTable().locate(base, world, time.renderPrediction->Nanoseconds(), &reference);
            transformed != XR_SUCCESS)
            return Result<XRPoseDescriptor>::Failure(
                WithPoseLocationOwnerLoss(PoseFailure("locate presentation reference in World", transformed), transformed));
        if (auto valid = ValidateLocation(reference, velocity); valid.HasError())
            return Result<XRPoseDescriptor>::Failure(valid.ErrorValue());
        return Result<XRPoseDescriptor>::Success(
            {context.Session(), baseIdentity, worldIdentity, XRPosePurpose::PresentationPrediction, time, Components(reference, velocity)});
    }

    /** @copydoc OpenXRActionBindings::Tracking::ValidateCalibrationBinding */
    Result<void> OpenXRActionBindings::Tracking::ValidateCalibrationBinding(const XRCoordinateSpace &reference,
                                                                            const XRCoordinateSpace &target) const {
        if (!request || base == XR_NULL_HANDLE || world == XR_NULL_HANDLE)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));
        if (reference != baseIdentity || target != worldIdentity || reference.worldOriginRevision != request->origin ||
            target.worldOriginRevision != request->origin)
            return Result<void>::Failure(MakeError(XRErrors::IdentityStale));
        return Result<void>::Success();
    }

    /** @copydoc OpenXRActionBindings::ObserveReferenceCalibration */
    Result<NativeReferenceCalibrationObservation> OpenXRActionBindings::ObserveReferenceCalibration(const XRCoordinateSpace reference,
                                                                                                    const XRCoordinateSpace world,
                                                                                                    const XRRuntimeTime now) const {
        using Outcome = Result<NativeReferenceCalibrationObservation>;
        if (const auto lane = ControlLane(); lane.HasError())
            return Outcome::Failure(lane.ErrorValue());
        if (!now.IsValid())
            return Outcome::Failure(MakeError(XRErrors::TimeDomainIncompatible));
        if (sampling_ || !active_ || !dispatch_.locate)
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        if (const auto binding = tracking_.ValidateCalibrationBinding(reference, world); binding.HasError())
            return Outcome::Failure(binding.ErrorValue());

        const Operation operation{sampling_};
        const auto current = Current(reference.id.session);
        if (current.HasError())
            return Outcome::Failure(current.ErrorValue());
        XrSpaceVelocity velocity{XR_TYPE_SPACE_VELOCITY};
        XrSpaceLocation location{XR_TYPE_SPACE_LOCATION, &velocity};
        const auto sampled = dispatch_.locate(tracking_.base, tracking_.world, now.Nanoseconds(), &location);
        if (sampled != XR_SUCCESS)
            return Outcome::Failure(
                WithPoseLocationOwnerLoss(Tracking::PoseFailure("observe calibration reference in World", sampled), sampled));
        const auto fenced = Current(reference.id.session);
        if (fenced.HasError())
            return Outcome::Failure(fenced.ErrorValue());
        if (fenced.Value().incarnation != current.Value().incarnation)
            return Outcome::Failure(MakeError(XRErrors::IdentityStale));
        if (const auto binding = tracking_.ValidateCalibrationBinding(reference, world); binding.HasError())
            return Outcome::Failure(binding.ErrorValue());
        if (const auto valid = Tracking::ValidateLocation(location, velocity); valid.HasError())
            return Outcome::Failure(valid.ErrorValue());
        const auto pose = DecodeCalibrationPose(location);
        return pose.HasError() ? Outcome::Failure(pose.ErrorValue()) : Outcome::Success({reference, world, now, pose.Value()});
    }

    bool ContainsNativeInset(const XrView &peripheral, const XrView &inset, const XrViewStateFlags flags) noexcept {
        const auto &outer = peripheral.fov;
        const auto &inner = inset.fov;
        return SameEyePose(peripheral.pose, inset.pose, flags) && inner.angleLeft >= outer.angleLeft &&
               inner.angleRight <= outer.angleRight && inner.angleDown >= outer.angleDown && inner.angleUp <= outer.angleUp;
    }

    /** @copydoc OpenXRActionBindings::LocatePresentation */
    Result<NativePresentationViews> OpenXRActionBindings::LocatePresentation(const XRSessionId &session, const XRTimeEvidence &time,
                                                                             const std::uint32_t expectedViews) const {
        using Outcome = Result<NativePresentationViews>;
        if (auto lane = ControlLane(); lane.HasError())
            return Outcome::Failure(lane.ErrorValue());
        if (sampling_ || tracking_.world == XR_NULL_HANDLE)
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        if (!time.runtimeSample.IsValid() || !time.renderPrediction || !time.renderPrediction->IsValid() || time.simulation)
            return Outcome::Failure(MakeError(XRErrors::TimeDomainIncompatible));
        const Operation operation{sampling_};
        auto views = LocateBaseViews(session, *time.renderPrediction, expectedViews);
        if (views.HasError())
            return Outcome::Failure(views.ErrorValue());
        auto reference = tracking_.PresentationReference(TrackingContext{*this}, time);
        if (reference.HasError())
            return Outcome::Failure(reference.ErrorValue());
        if (const auto validated = XRPoseSample::Create(reference.Value(), owner_, tracking_.request->origin); validated.HasError())
            return Outcome::Failure(validated.ErrorValue());
        if (auto fenced = Current(session); fenced.HasError())
            return Outcome::Failure(fenced.ErrorValue());
        return Outcome::Success({std::move(views).Value(), std::move(reference).Value()});
    }

    /** @copydoc OpenXRActionBindings::LocateProjectionViews */
    Result<NativeProjectionViews> OpenXRActionBindings::LocateProjectionViews(const XRSessionId &session,
                                                                              const XRRenderPredictionTime prediction,
                                                                              const std::uint32_t expectedViews) const {
        using Outcome = Result<NativeProjectionViews>;
        if (auto lane = ControlLane(); lane.HasError())
            return Outcome::Failure(lane.ErrorValue());
        if (sampling_)
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        if (!prediction.IsValid())
            return Outcome::Failure(MakeError(XRErrors::TimeDomainIncompatible));
        const Operation operation{sampling_};
        return LocateBaseViews(session, prediction, expectedViews);
    }

    /** @copydoc OpenXRActionBindings::LocateBaseViews */
    Result<NativeProjectionViews> OpenXRActionBindings::LocateBaseViews(const XRSessionId &session, const XRRenderPredictionTime prediction,
                                                                        const std::uint32_t expectedViews) const {
        using Outcome = Result<NativeProjectionViews>;
        if (!active_ || !dispatch_.locateViews || !tracking_.request || tracking_.base == XR_NULL_HANDLE)
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        const auto configuration = session_->ProjectionConfiguration(session);
        if (configuration.HasError())
            return Outcome::Failure(configuration.ErrorValue());
        if (expectedViews != configuration.Value().viewCount)
            return Outcome::Failure(MakeError(XRErrors::OperationUnsupported));
        const auto current = Current(session);
        if (current.HasError())
            return Outcome::Failure(current.ErrorValue());
        NativeProjectionViews output;
        for (auto &view : output.views)
            view.type = XR_TYPE_VIEW;
        const XrViewLocateInfo info{XR_TYPE_VIEW_LOCATE_INFO, nullptr, configuration.Value().type, prediction.Nanoseconds(),
                                    tracking_.base};
        XrViewState state{XR_TYPE_VIEW_STATE};
        if (const auto located =
                dispatch_.locateViews(current.Value().session, &info, &state, expectedViews, &output.count, output.views.data());
            located != XR_SUCCESS)
            return Outcome::Failure(WithPoseLocationOwnerLoss(Tracking::PoseFailure("locate primary views", located), located));
        if (auto valid = ValidatePresentationViews(output, state, expectedViews); valid.HasError())
            return Outcome::Failure(valid.ErrorValue());
        if (configuration.Value().type == XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO_WITH_FOVEATED_INSET &&
            (!ContainsNativeInset(output.views[0], output.views[2], state.viewStateFlags) ||
             !ContainsNativeInset(output.views[1], output.views[3], state.viewStateFlags)))
            return Outcome::Failure(MakeError(XRErrors::ViewPlanInvalid));
        if (auto fenced = Current(session); fenced.HasError())
            return Outcome::Failure(fenced.ErrorValue());
        output.flags = state.viewStateFlags;
        for (std::size_t eye = 0; eye < output.eyes.size(); ++eye) {
            const auto &identity = tracking_.eyeIdentities[eye];
            if (!identity.id.IsValid() || identity.id.session != session || identity.worldOriginRevision != tracking_.request->origin)
                return Outcome::Failure(MakeError(XRErrors::IdentityStale));
            output.eyes[eye] = identity;
        }
        output.reference = tracking_.baseIdentity;
        return Outcome::Success(std::move(output));
    }
}  // namespace Horo::XR::OpenXRInternal
