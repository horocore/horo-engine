#include "host/OpenXRActionBindings.h"

#include <algorithm>
#include <format>

namespace Horo::XR::OpenXRInternal {
    namespace {
        /** @brief Validates bounded runtime-issued source provenance before the first native callback. */
        Result<void> ValidateDevices(const std::span<const XRTrackedDeviceRecord> devices, const XRSessionId &owner) {
            for (std::size_t index = 0; index < devices.size(); ++index) {
                if (auto valid = ValidateXRSessionObject(devices[index].id, owner); valid.HasError())
                    return Result<void>::Failure(valid.ErrorValue());
                if (devices[index].role >= XRTrackedDeviceRole::Count || devices[index].state >= XRTrackedDeviceState::Count ||
                    std::ranges::find(devices.first(index), devices[index].role, &XRTrackedDeviceRecord::role) !=
                        devices.first(index).end())
                    return Result<void>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
            }
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc OpenXRActionBindings::Tracking::PoseFailure */
    Error OpenXRActionBindings::Tracking::PoseFailure(const char *phase, const XrResult result) {
        const auto &descriptor = result == XR_SESSION_LOSS_PENDING || result == XR_ERROR_SESSION_LOST || result == XR_ERROR_INSTANCE_LOST
                                     ? XRErrors::RuntimeUnavailable
                                     : XRErrors::OperationUnavailable;
        return MakeError(descriptor, std::format("OpenXR {} failed; native result={}", phase, static_cast<std::int32_t>(result)));
    }

    /** @copydoc OpenXRActionBindings::Tracking::Components */
    XRPoseComponents OpenXRActionBindings::Tracking::Components(const XrSpaceLocation &location, const XrSpaceVelocity &velocity) {
        using enum Horo::XR::XRPoseComponentValidity;
        const auto flags = location.locationFlags;
        const bool position = (flags & XR_SPACE_LOCATION_POSITION_VALID_BIT) != 0;
        const bool orientation = (flags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) != 0;
        const bool positionTracked = (flags & XR_SPACE_LOCATION_POSITION_TRACKED_BIT) != 0;
        const bool orientationTracked = (flags & XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT) != 0;
        XRPoseComponents result;
        if (position)
            result.positionMeters = {{Math::Vec3{location.pose.position.x, location.pose.position.y, location.pose.position.z}},
                                     positionTracked ? Tracked : Inferred};
        if (orientation)
            result.orientation = {{Math::Quaternion{location.pose.orientation.x, location.pose.orientation.y, location.pose.orientation.z,
                                                    location.pose.orientation.w}},
                                  orientationTracked ? Tracked : Inferred};
        if (position && (velocity.velocityFlags & XR_SPACE_VELOCITY_LINEAR_VALID_BIT) != 0)
            result.linearVelocityMetersPerSecond = {{Math::Vec3{velocity.linearVelocity.x, velocity.linearVelocity.y,
                                                                velocity.linearVelocity.z}},
                                                    Inferred};
        if (orientation && (velocity.velocityFlags & XR_SPACE_VELOCITY_ANGULAR_VALID_BIT) != 0)
            result.angularVelocityRadiansPerSecond = {{Math::Vec3{velocity.angularVelocity.x, velocity.angularVelocity.y,
                                                                  velocity.angularVelocity.z}},
                                                      Inferred};
        if (position || orientation)
            result.confidence = positionTracked && orientationTracked ? XRTrackingConfidence::High : XRTrackingConfidence::Low;
        if (position && orientation)
            result.loss = XRTrackingLossState::None;
        else if (position)
            result.loss = XRTrackingLossState::OrientationLost;
        else if (orientation)
            result.loss = XRTrackingLossState::PositionLost;
        return result;
    }

    /** @copydoc OpenXRActionBindings::Tracking::ValidateLocation */
    Result<void> OpenXRActionBindings::Tracking::ValidateLocation(const XrSpaceLocation &location, const void *chain) {
        constexpr XrSpaceLocationFlags known = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT |
                                               XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
        if (location.type != XR_TYPE_SPACE_LOCATION || location.next != chain || (location.locationFlags & ~known) != 0 ||
            ((location.locationFlags & XR_SPACE_LOCATION_POSITION_TRACKED_BIT) != 0 &&
             (location.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) == 0) ||
            ((location.locationFlags & XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT) != 0 &&
             (location.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) == 0))
            return Result<void>::Failure(MakeError(XRErrors::PoseInvalid));
        return Result<void>::Success();
    }

    /** @copydoc OpenXRActionBindings::Tracking::ValidateLocation */
    Result<void> OpenXRActionBindings::Tracking::ValidateLocation(const XrSpaceLocation &location, const XrSpaceVelocity &velocity) {
        constexpr XrSpaceVelocityFlags known = XR_SPACE_VELOCITY_LINEAR_VALID_BIT | XR_SPACE_VELOCITY_ANGULAR_VALID_BIT;
        if (velocity.type != XR_TYPE_SPACE_VELOCITY || velocity.next || (velocity.velocityFlags & ~known) != 0)
            return Result<void>::Failure(MakeError(XRErrors::PoseInvalid));
        return ValidateLocation(location, &velocity);
    }

    /** @copydoc OpenXRActionBindings::Tracking::ResetRetiredState */
    void OpenXRActionBindings::Tracking::ResetRetiredState() noexcept {
        actions.clear();
        request.reset();
        sampledSequence = 0;
        gazeSequence = 0;
        gazeLastCutoff = {};
        gazeLastSample = {};
        gazeLastLoss = {};
    }

    /** @copydoc OpenXRActionBindings::Tracking::Locate */
    Result<XRPoseDescriptor> OpenXRActionBindings::Tracking::Locate(const TrackingContext &context, const XrSpace source,
                                                                    const XRCoordinateSpace &identity, const LocationTarget &target,
                                                                    const XRTimeEvidence &time) const {
        XrSpaceVelocity velocity{XR_TYPE_SPACE_VELOCITY};
        XrSpaceLocation location{XR_TYPE_SPACE_LOCATION, &velocity};
        if (const auto result = context.DispatchTable().locate(source, target.space, time.runtimeSample.Nanoseconds(), &location);
            result != XR_SUCCESS)
            return Result<XRPoseDescriptor>::Failure(PoseFailure("locate tracking space", result));
        if (auto valid = ValidateLocation(location, velocity); valid.HasError())
            return Result<XRPoseDescriptor>::Failure(valid.ErrorValue());
        const XRPoseDescriptor descriptor{context.Session(),
                                          identity,
                                          target.identity,
                                          XRPosePurpose::SimulationInput,
                                          time,
                                          Components(location, velocity)};
        const auto validated = XRPoseSample::Create(descriptor, context.Session(), request->origin);
        return validated.HasError() ? Result<XRPoseDescriptor>::Failure(validated.ErrorValue())
                                    : Result<XRPoseDescriptor>::Success(descriptor);
    }

    /** @copydoc OpenXRActionBindings::HasCurrentGazeConsent */
    bool OpenXRActionBindings::HasCurrentGazeConsent() const noexcept {
        return std::this_thread::get_id() == controlThread_ && active_ && tracking_.gazeSpace != XR_NULL_HANDLE &&
               tracking_.gazeObservationRevision == session_->observationRevision_ &&
               tracking_.gazeObservationRevision != std::numeric_limits<std::uint64_t>::max();
    }

    /** @copydoc OpenXRActionBindings::SampleConsentedGaze */
    Result<std::optional<XRPoseSample>> OpenXRActionBindings::SampleConsentedGaze(const XRSessionId &session, const XRTimeEvidence &cutoff,
                                                                                  const Duration ageLimit, const bool &consent) const {
        using Outcome = Result<std::optional<XRPoseSample>>;
        if (auto lane = ControlLane(); lane.HasError())
            return Outcome::Failure(lane.ErrorValue());
        if (sampling_)
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        const Operation operation{sampling_};
        if (const auto current = Current(session); current.HasError())
            return Outcome::Failure(current.ErrorValue());
        if (!tracking_.request || tracking_.gazeSpace == XR_NULL_HANDLE)
            return Outcome::Failure(MakeError(XRErrors::OperationUnsupported));
        const auto authorized = [this, &consent] {
            if (!consent)
                tracking_.gazeObservationRevision = std::numeric_limits<std::uint64_t>::max();
            return HasCurrentGazeConsent();
        };
        if (!authorized())
            return Outcome::Failure(MakeError(XRErrors::PermissionDenied));
        if (syncSequence_ == 0 || tracking_.gazeSequence == syncSequence_)
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        if (!cutoff.runtimeSample.IsValid() || !cutoff.simulation || !cutoff.simulation->IsValid() || cutoff.renderPrediction ||
            ageLimit <= Duration{})
            return Outcome::Failure(MakeError(XRErrors::TimeDomainIncompatible));
        if (cutoff.runtimeSample < tracking_.gazeLastCutoff)
            return Outcome::Failure(MakeError(XRErrors::TrackingSnapshotStale));
        const auto markTrackingLoss = [&] {
            tracking_.gazeLastLoss = std::max(tracking_.gazeLastLoss, cutoff.runtimeSample);
        };
        const auto gazeFailure = [&](const char *phase, XrResult result) {
            if (result == XR_ERROR_PERMISSION_INSUFFICIENT) {
                markTrackingLoss();
                return MakeError(XRErrors::PermissionDenied);
            }
            return Tracking::PoseFailure(phase, result);
        };
        tracking_.gazeLastCutoff = cutoff.runtimeSample;
        tracking_.gazeSequence = syncSequence_;
        const XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO, nullptr, tracking_.gazeAction, XR_NULL_PATH};
        XrActionStatePose state{XR_TYPE_ACTION_STATE_POSE};
        const auto queried = dispatch_.poseState(native_.session, &info, &state);
        if (!authorized())
            return Outcome::Failure(MakeError(XRErrors::PermissionDenied));
        if (queried != XR_SUCCESS)
            return Outcome::Failure(gazeFailure("query gaze activity", queried));
        if (state.type != XR_TYPE_ACTION_STATE_POSE || state.next || state.isActive > XR_TRUE)
            return Outcome::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
        if (state.isActive == XR_FALSE) {
            markTrackingLoss();
            return Outcome::Success(std::nullopt);
        }
        if (const auto current = ValidateOwner(); current.HasError())
            return Outcome::Failure(current.ErrorValue());
        if (!authorized())
            return Outcome::Failure(MakeError(XRErrors::PermissionDenied));

        XrEyeGazeSampleTimeEXT sampleTime{XR_TYPE_EYE_GAZE_SAMPLE_TIME_EXT};
        XrSpaceLocation location{XR_TYPE_SPACE_LOCATION, &sampleTime};
        const auto located = dispatch_.locate(tracking_.gazeSpace, tracking_.base, cutoff.runtimeSample.Nanoseconds(), &location);
        if (!authorized())
            return Outcome::Failure(MakeError(XRErrors::PermissionDenied));
        if (located != XR_SUCCESS)
            return Outcome::Failure(gazeFailure("locate gaze space", located));
        if (sampleTime.type != XR_TYPE_EYE_GAZE_SAMPLE_TIME_EXT || sampleTime.next)
            return Outcome::Failure(MakeError(XRErrors::PoseInvalid));
        if (auto valid = Tracking::ValidateLocation(location, &sampleTime); valid.HasError())
            return Outcome::Failure(valid.ErrorValue());
        constexpr auto position = XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
        constexpr auto orientation = XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
        const auto tracked = location.locationFlags & (position | orientation);
        if (tracked != (position | orientation)) {
            markTrackingLoss();
            return tracked == 0 ? Outcome::Success(std::nullopt) : Outcome::Failure(MakeError(XRErrors::PoseInvalid));
        }
        const auto when = XRRuntimeTime::Create(sampleTime.time);
        if (when.HasError() || when.Value() > cutoff.runtimeSample || when.Value() < tracking_.gazeLastSample ||
            when.Value() <= tracking_.gazeLastLoss ||
            cutoff.runtimeSample.Nanoseconds() - when.Value().Nanoseconds() > ageLimit.ToNanoseconds())
            return Outcome::Failure(MakeError(XRErrors::TrackingSnapshotStale));
        if (const auto current = ValidateOwner(); current.HasError())
            return Outcome::Failure(current.ErrorValue());
        if (!authorized())
            return Outcome::Failure(MakeError(XRErrors::PermissionDenied));
        // Gaze velocity is not part of the granted pointing purpose.
        const auto components = Tracking::Components(location, XrSpaceVelocity{XR_TYPE_SPACE_VELOCITY});
        auto sample = XRPoseSample::Create({session,
                                            tracking_.gazeIdentity,
                                            tracking_.baseIdentity,
                                            XRPosePurpose::SimulationInput,
                                            {when.Value(), cutoff.simulation, {}},
                                            components},
                                           session, tracking_.request->origin);
        if (sample.HasError())
            return Outcome::Failure(sample.ErrorValue());
        tracking_.gazeLastSample = when.Value();
        return Outcome::Success(std::move(sample).Value());
    }

    /** @copydoc OpenXRActionBindings::Tracking::LocateAction */
    Result<NativePoseObservation> OpenXRActionBindings::Tracking::LocateAction(const TrackingContext &context, const PoseAction &action,
                                                                               const LocationTarget &target,
                                                                               const XRTimeEvidence &time) const {
        using Outcome = Result<NativePoseObservation>;
        const std::size_t role = action.role == XRTrackedDeviceRole::LeftController ? 0 : 1;
        const XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO, nullptr, action.native, context.Hands()[role]};
        XrActionStatePose state{XR_TYPE_ACTION_STATE_POSE};
        if (const auto result = context.DispatchTable().poseState(context.Native().session, &info, &state); result != XR_SUCCESS)
            return Outcome::Failure(PoseFailure("query pose action", result));
        if (state.type != XR_TYPE_ACTION_STATE_POSE || state.next != nullptr || (state.isActive != XR_TRUE && state.isActive != XR_FALSE))
            return Outcome::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
        XRPoseDescriptor descriptor{context.Session(), action.identity, target.identity, XRPosePurpose::SimulationInput, time, {}};
        const bool active = state.isActive == XR_TRUE;
        if (active) {
            auto pose = Locate(context, action.space, action.identity, target, time);
            if (pose.HasError())
                return Outcome::Failure(pose.ErrorValue());
            descriptor = pose.Value();
        }
        return Outcome::Success({action.role, action.kind, active, descriptor});
    }

    /** @copydoc OpenXRActionBindings::Tracking::ObserveStageBoundary */
    Result<std::optional<XRStageBoundaryProximity>> OpenXRActionBindings::Tracking::ObserveStageBoundary(const TrackingContext &context,
                                                                                                         const XRTimeEvidence &time) const {
        using Outcome = Result<std::optional<XRStageBoundaryProximity>>;
        if (!request->stageBoundaryWarningMeters || !stageBounds)
            return Outcome::Success(std::nullopt);
        const bool baseIsStage = request->base == XRSpaceKind::Stage;
        const auto stage = baseIsStage ? LocationTarget{base, baseIdentity} : LocationTarget{alternate, alternateIdentity};
        if (!stage.identity.id.IsValid() || stage.space == XR_NULL_HANDLE)
            return Outcome::Success(std::nullopt);
        const auto location = Locate(context, view, viewIdentity, stage, time);
        if (location.HasError()) {
            const auto &failure = location.ErrorValue();
            if (ErrorChainContains(failure, XRErrors::RuntimeUnavailable.domain, XRErrors::RuntimeUnavailable.code))
                return Outcome::Failure(failure);
            return Outcome::Success(std::nullopt);
        }
        const auto sample = XRPoseSample::Create(location.Value(), context.Session(), request->origin);
        if (sample.HasError())
            return Outcome::Success(std::nullopt);
        const XRReferenceSpaceSnapshot references{context.Session(), viewIdentity, baseIsStage ? alternateIdentity : baseIdentity,
                                                  stage.identity, stageBounds};
        const auto proximity =
            ClassifyXRStageBoundary(sample.Value(), references, time.runtimeSample, *request->stageBoundaryWarningMeters);
        return Outcome::Success(proximity.HasValue() ? std::optional{proximity.Value()} : std::nullopt);
    }

    /** @copydoc OpenXRActionBindings::Tracking::AppendHeadObservation */
    Result<void> OpenXRActionBindings::Tracking::AppendHeadObservation(const TrackingContext &context, const LocationTarget &target,
                                                                       const XRTimeEvidence &time, NativePoseObservations &samples) const {
        auto pose = Locate(context, view, viewIdentity, target, time);
        if (pose.HasError())
            return Result<void>::Failure(pose.ErrorValue());
        const auto &components = pose.Value().components;
        const bool observed = components.positionMeters.validity != XRPoseComponentValidity::Invalid ||
                              components.orientation.validity != XRPoseComponentValidity::Invalid;
        samples.records_[samples.count_++] = {XRTrackedDeviceRole::Head, XRTrackedPoseKind::Head, observed, pose.Value()};
        return Result<void>::Success();
    }

    namespace {
        /** @brief Filters only the retained issuer-owned device generation and capability before native sampling. */
        bool AdmitsTrackingSource(const std::span<const XRTrackedDeviceRecord> devices, const bool filter, const XRTrackedDeviceRole role,
                                  const XRTrackedDeviceCapability capability) {
            if (!filter)
                return true;
            const auto device = std::ranges::find(devices, role, &XRTrackedDeviceRecord::role);
            return device != devices.end() && device->state != XRTrackedDeviceState::Disconnected && device->capabilities.Has(capability);
        }
    }  // namespace

    /** @copydoc OpenXRActionBindings::CollectPoseObservations */
    Result<NativePoseObservations> OpenXRActionBindings::CollectPoseObservations(
        const XRSessionId &session, const XRTimeEvidence &time, const XRWorldOriginRevision origin,
        const std::optional<std::span<const XRTrackedDeviceRecord>> devices, const PoseReference reference) const {
        using Outcome = Result<NativePoseObservations>;
        if (auto lane = ControlLane(); lane.HasError())
            return Outcome::Failure(lane.ErrorValue());
        if (!active_ || sampling_ || !tracking_.request || syncSequence_ == 0 || tracking_.sampledSequence == syncSequence_)
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        if (auto identity = ValidateXRSession(session, owner_); identity.HasError())
            return Outcome::Failure(identity.ErrorValue());
        tracking_.sampledSequence = syncSequence_;
        if (!time.runtimeSample.IsValid() || !time.simulation || !time.simulation->IsValid() || time.renderPrediction)
            return Outcome::Failure(MakeError(XRErrors::TimeDomainIncompatible));
        if (origin != tracking_.request->origin)
            return Outcome::Failure(MakeError(XRErrors::OriginRevisionStale));
        if (devices && devices->size() > XRTrackingSnapshotHardLimits::MaximumDevices)
            return Outcome::Failure(MakeError(XRErrors::CapacityExceeded));
        std::array<XRTrackedDeviceRecord, XRTrackingSnapshotHardLimits::MaximumDevices> retained{};
        if (devices)
            std::ranges::copy(*devices, retained.begin());
        const auto currentDevices = std::span{retained}.first(devices ? devices->size() : 0);
        if (auto valid = ValidateDevices(currentDevices, owner_); valid.HasError())
            return Outcome::Failure(valid.ErrorValue());
        const Operation operation{sampling_};
        if (const auto current = Current(session); current.HasError())
            return Outcome::Failure(current.ErrorValue());
        const auto target = reference == PoseReference::CalibratedWorld ? Tracking::LocationTarget{tracking_.world, tracking_.worldIdentity}
                                                                        : Tracking::LocationTarget{tracking_.base, tracking_.baseIdentity};
        if (target.space == XR_NULL_HANDLE || !target.identity.id.IsValid())
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        NativePoseObservations samples;
        if (AdmitsTrackingSource(currentDevices, devices.has_value(), XRTrackedDeviceRole::Head, XRTrackedDeviceCapability::HeadPose)) {
            if (auto observed = tracking_.AppendHeadObservation(TrackingContext{*this}, target, time, samples); observed.HasError())
                return Outcome::Failure(observed.ErrorValue());
            if (reference == PoseReference::CalibratedWorld) {
                const auto advisory = tracking_.ObserveStageBoundary(TrackingContext{*this}, time);
                if (advisory.HasError())
                    return Outcome::Failure(advisory.ErrorValue());
                samples.stageBoundary_ = advisory.Value();
            }
        }
        for (const auto &action : tracking_.actions) {
            if (const auto capability =
                    action.kind == XRTrackedPoseKind::Grip ? XRTrackedDeviceCapability::GripPose : XRTrackedDeviceCapability::AimPose;
                !AdmitsTrackingSource(currentDevices, devices.has_value(), action.role, capability))
                continue;
            auto pose = tracking_.LocateAction(TrackingContext{*this}, action, target, time);
            if (pose.HasError())
                return Outcome::Failure(pose.ErrorValue());
            samples.records_[samples.count_++] = pose.Value();
        }
        if (auto valid = session_->Validate(session); valid.HasError())
            return Outcome::Failure(valid.ErrorValue());
        return Outcome::Success(samples);
    }

    /** @copydoc OpenXRActionBindings::ObservePoses */
    Result<NativePoseObservations> OpenXRActionBindings::ObservePoses(const XRSessionId &session, const XRTimeEvidence &time,
                                                                      const XRWorldOriginRevision origin) const {
        return CollectPoseObservations(session, time, origin, std::nullopt, PoseReference::Natural);
    }

    /** @copydoc OpenXRActionBindings::ObserveWorldPoses */
    Result<NativePoseObservations> OpenXRActionBindings::ObserveWorldPoses(const XRSessionId &session, const XRTimeEvidence &time,
                                                                           const XRWorldOriginRevision origin) const {
        return CollectPoseObservations(session, time, origin, std::nullopt, PoseReference::CalibratedWorld);
    }

    /** @copydoc OpenXRActionBindings::SamplePoses */
    Result<NativePoseSamples> OpenXRActionBindings::SamplePoses(const XRSessionId &session, const XRTimeEvidence &time,
                                                                const XRWorldOriginRevision origin,
                                                                const std::span<const XRTrackedDeviceRecord> devices) const {
        if (auto lane = ControlLane(); lane.HasError())
            return Result<NativePoseSamples>::Failure(lane.ErrorValue());
        // Retain the exact caller-issued generations before any native callback can reenter its publication owner.
        std::array<XRTrackedDeviceRecord, XRTrackingSnapshotHardLimits::MaximumDevices> retained{};
        if (devices.size() <= retained.size())
            std::ranges::copy(devices, retained.begin());
        const auto observed = CollectPoseObservations(session, time, origin, devices, PoseReference::Natural);
        if (observed.HasError())
            return Result<NativePoseSamples>::Failure(observed.ErrorValue());
        const auto currentDevices = std::span{retained}.first(devices.size());
        NativePoseSamples result;
        for (const auto &pose : observed.Value().Poses()) {
            const auto device = std::ranges::find(currentDevices, pose.role, &XRTrackedDeviceRecord::role);
            if (device == currentDevices.end())
                return Result<NativePoseSamples>::Failure(MakeError(XRErrors::TrackingSnapshotStale));
            result.records_[result.count_++] = {device->id, pose.kind, pose.pose};
        }
        return Result<NativePoseSamples>::Success(result);
    }

}  // namespace Horo::XR::OpenXRInternal
