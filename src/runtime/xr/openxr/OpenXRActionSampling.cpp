#include "host/OpenXRActionBindings.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <memory>

namespace Horo::XR::OpenXRInternal {
    namespace {
        /** @brief Preserves exact native action-query failure evidence at the backend boundary. */
        Error SamplingFailure(const char *phase, const XrResult result) {
            const auto &descriptor = result == XR_ERROR_FUNCTION_UNSUPPORTED || result == XR_ERROR_PATH_UNSUPPORTED
                                         ? XRErrors::OperationUnsupported
                                         : XRErrors::OperationUnavailable;
            return MakeError(descriptor, std::format("OpenXR {} failed; native result={}", phase, static_cast<std::int32_t>(result)));
        }

        /** @brief Clears the operation fence on success, native error and foreign callback exception. */
        struct SamplingGuard final {
            SamplingGuard(const SamplingGuard &) = delete;
            SamplingGuard &operator=(const SamplingGuard &) = delete;

            bool &active;

            explicit SamplingGuard(bool &value) noexcept : active(value) {
                value = true;
            }

            ~SamplingGuard() {
                active = false;
            }
        };

        /** @brief Calls one official scalar query without interpreting undefined inactive payload fields. */
        template <typename State, typename Function>
        Result<State> ReadState(Function function, const XrSession session, const XrActionStateGetInfo &info, const XrStructureType type) {
            State state{type};
            if (const auto result = function(session, &info, &state); result != XR_SUCCESS)
                return Result<State>::Failure(SamplingFailure("sample action", result));
            if (state.type != type || state.next != nullptr || (state.isActive != XR_TRUE && state.isActive != XR_FALSE))
                return Result<State>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
            return Result<State>::Success(state);
        }

        [[nodiscard]] bool Normalized(const XRTrackedActionRecord &record) noexcept {
            return std::isfinite(record.x) && std::isfinite(record.y) && std::abs(record.x) <= 1.0F && std::abs(record.y) <= 1.0F;
        }
    }  // namespace

    /** @copydoc OpenXRActionBindings::ValidateSamplingDevices */
    Result<void> OpenXRActionBindings::ValidateSamplingDevices(const std::span<const XRTrackedDeviceRecord> devices) const {
        for (std::size_t index = 0; index < devices.size(); ++index) {
            const auto &device = devices[index];
            if (auto identity = ValidateXRSessionObject(device.id, owner_); identity.HasError())
                return Result<void>::Failure(identity.ErrorValue());
            // A hot-plug packet cannot bind two roles or generations to the same physical slot.
            const auto conflicts = [&](const XRTrackedDeviceRecord &prior) {
                return prior.id.slot.index == device.id.slot.index ||
                       (device.role != XRTrackedDeviceRole::GenericTracker && prior.role == device.role);
            };
            if (device.role >= XRTrackedDeviceRole::Count || device.state >= XRTrackedDeviceState::Count ||
                std::ranges::any_of(devices.first(index), conflicts))
                return Result<void>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
        }
        return Result<void>::Success();
    }

    /** @copydoc OpenXRActionBindings::PrepareScalarPlan */
    Result<OpenXRActionBindings::ScalarPlan> OpenXRActionBindings::PrepareScalarPlan(
        const XRResolvedActionBindings &plan, const std::span<const XRTrackedDeviceRecord> devices) const {
        if (plan.schemaVersion != schemaVersion_ || plan.bindings.size() > XRActionBindingLimits::MaximumActions ||
            devices.size() > XRTrackingSnapshotHardLimits::MaximumDevices)
            return Result<ScalarPlan>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
        if (auto valid = ValidateSamplingDevices(devices); valid.HasError())
            return Result<ScalarPlan>::Failure(valid.ErrorValue());
        ScalarPlan result;
        for (std::size_t index = 0; index < plan.bindings.size(); ++index) {
            const auto &binding = plan.bindings[index];
            const auto action = std::ranges::find(actions_, binding.action, &Action::id);
            if (action == actions_.end() || action->type != binding.valueType || action->role != binding.role ||
                binding.profile.value == 0 || binding.control.value == 0 ||
                (index > 0 && !(plan.bindings[index - 1].action.Value() < binding.action.Value())))
                return Result<ScalarPlan>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
            const auto device = std::ranges::find(devices, binding.role, &XRTrackedDeviceRecord::role);
            if (device == devices.end() || device->state == XRTrackedDeviceState::Disconnected)
                continue;
            using enum XRTrackedDeviceCapability;
            const bool lostPose = device->state == XRTrackedDeviceState::TrackingLost &&
                                  (device->capabilities.Has(GripPose) || device->capabilities.Has(AimPose)) &&
                                  std::ranges::find(tracking_.actions, binding.role, &PoseAction::role) != tracking_.actions.end();
            // An active native scalar may outlast the attachment's last known grip or aim. Omit
            // that contribution before Input commits. Scalar-only attachments remain eligible.
            if (lostPose)
                continue;
            result.entries[result.count++] = {std::to_address(action), *device, static_cast<std::uint32_t>(index), binding.profile,
                                              binding.fallback};
        }
        return Result<ScalarPlan>::Success(std::move(result));
    }

    /** @copydoc OpenXRActionBindings::ReadBoolean */
    Result<XRTrackedActionRecord> OpenXRActionBindings::ReadBoolean(const XrActionStateGetInfo &info, XRTrackedActionRecord record) const {
        auto state = ReadState<XrActionStateBoolean>(dispatch_.booleanState, native_.session, info, XR_TYPE_ACTION_STATE_BOOLEAN);
        if (state.HasError())
            return Result<XRTrackedActionRecord>::Failure(state.ErrorValue());
        record.kind = XRTrackedActionKind::Boolean;
        record.active = state.Value().isActive == XR_TRUE;
        if (record.active) {
            if (state.Value().currentState != XR_TRUE && state.Value().currentState != XR_FALSE)
                return Result<XRTrackedActionRecord>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
            record.x = state.Value().currentState == XR_TRUE ? 1.0F : 0.0F;
        }
        return Result<XRTrackedActionRecord>::Success(record);
    }

    /** @copydoc OpenXRActionBindings::ReadFloat */
    Result<XRTrackedActionRecord> OpenXRActionBindings::ReadFloat(const XrActionStateGetInfo &info, XRTrackedActionRecord record) const {
        auto state = ReadState<XrActionStateFloat>(dispatch_.floatState, native_.session, info, XR_TYPE_ACTION_STATE_FLOAT);
        if (state.HasError())
            return Result<XRTrackedActionRecord>::Failure(state.ErrorValue());
        record.kind = XRTrackedActionKind::Scalar;
        record.active = state.Value().isActive == XR_TRUE;
        if (record.active)
            record.x = state.Value().currentState;
        return Normalized(record) ? Result<XRTrackedActionRecord>::Success(record)
                                  : Result<XRTrackedActionRecord>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
    }

    /** @copydoc OpenXRActionBindings::ReadVector */
    Result<XRTrackedActionRecord> OpenXRActionBindings::ReadVector(const XrActionStateGetInfo &info, XRTrackedActionRecord record) const {
        auto state = ReadState<XrActionStateVector2f>(dispatch_.vectorState, native_.session, info, XR_TYPE_ACTION_STATE_VECTOR2F);
        if (state.HasError())
            return Result<XRTrackedActionRecord>::Failure(state.ErrorValue());
        record.kind = XRTrackedActionKind::Vector2;
        record.active = state.Value().isActive == XR_TRUE;
        if (record.active) {
            record.x = state.Value().currentState.x;
            record.y = state.Value().currentState.y;
        }
        return Normalized(record) ? Result<XRTrackedActionRecord>::Success(record)
                                  : Result<XRTrackedActionRecord>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
    }

    /** @copydoc OpenXRActionBindings::ReadScalar */
    Result<XRTrackedActionRecord> OpenXRActionBindings::ReadScalar(const Action &action, const XRTrackedDeviceRecord &device,
                                                                   const std::uint32_t bindingIndex) const {
        const auto role = action.role == XRTrackedDeviceRole::LeftController ? 0U : 1U;
        const XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO, nullptr, action.native, hands_[role]};
        const XRTrackedActionRecord record{.device = device.id, .bindingIndex = bindingIndex};
        switch (action.type) {
            using enum Horo::Input::ActionValueType;
            case Digital:
                return ReadBoolean(info, record);
            case Axis1D:
                return ReadFloat(info, record);
            case Axis2D:
                return ReadVector(info, record);
        }
        return Result<XRTrackedActionRecord>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
    }

    /** @copydoc OpenXRActionBindings::ValidateProfileContinuity */
    Result<void> OpenXRActionBindings::ValidateProfileContinuity(const std::array<XRActiveInteractionProfile, 2> &previous,
                                                                 const std::array<XRActiveInteractionProfile, 2> &current) const {
        constexpr std::array roles{XRTrackedDeviceRole::LeftController, XRTrackedDeviceRole::RightController};
        for (std::size_t index = 0; index < roles.size(); ++index) {
            if (previous[index].role != roles[index] || current[index].role != roles[index])
                return Result<void>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
        }
        for (std::size_t index = 0; index < roles.size(); ++index) {
            const auto before = previous[index].profile;
            const auto after = current[index].profile;
            if (before == after || (before.value == 0 && after == fallbackProfile_))
                continue;
            const auto role = roles[index];
            if (haptics_[index].native != XR_NULL_HANDLE || std::ranges::find(actions_, role, &Action::role) != actions_.end() ||
                std::ranges::find(tracking_.actions, role, &PoseAction::role) != tracking_.actions.end())
                return Result<void>::Failure(MakeError(XRErrors::ActionProfileChanged));
        }
        return Result<void>::Success();
    }

    /** @copydoc OpenXRActionBindings::Sample */
    Result<NativeScalarActionSamples> OpenXRActionBindings::Sample(
        const XRSessionId &session, const XRResolvedActionBindings &plan, const std::span<const XRTrackedDeviceRecord> devices,
        const std::optional<std::array<XRActiveInteractionProfile, 2>> previous) const {
        if (auto lane = ControlLane(); lane.HasError())
            return Result<NativeScalarActionSamples>::Failure(lane.ErrorValue());
        if (!active_ || sampling_ || syncSequence_ == 0 || sampledSequence_ == syncSequence_)
            return Result<NativeScalarActionSamples>::Failure(MakeError(XRErrors::OperationUnavailable));
        if (auto identity = ValidateXRSession(session, owner_); identity.HasError())
            return Result<NativeScalarActionSamples>::Failure(identity.ErrorValue());
        // A failed attempt by the current owner cannot be retried against the same synchronization.
        sampledSequence_ = syncSequence_;
        // Snapshot bounded plan/device metadata before any foreign query can mutate caller-owned carriers.
        auto prepared = PrepareScalarPlan(plan, devices);
        if (prepared.HasError())
            return Result<NativeScalarActionSamples>::Failure(prepared.ErrorValue());
        SamplingGuard guard{sampling_};
        const auto native = Current(session);
        if (native.HasError())
            return Result<NativeScalarActionSamples>::Failure(native.ErrorValue());
        const auto profiles = dispatch_.ReadProfiles(native.Value().session, hands_, profiles_);
        if (profiles.HasError())
            return Result<NativeScalarActionSamples>::Failure(profiles.ErrorValue());
        if (auto valid = session_->Validate(session); valid.HasError())
            return Result<NativeScalarActionSamples>::Failure(valid.ErrorValue());
        NativeScalarActionSamples result;
        result.profiles_ = profiles.Value();
        if (previous)
            if (const auto valid = ValidateProfileContinuity(*previous, result.profiles_); valid.HasError())
                return Result<NativeScalarActionSamples>::Failure(valid.ErrorValue());
        for (const auto &candidate : std::span{prepared.Value().entries}.first(prepared.Value().count)) {
            const auto role = candidate.action->role == XRTrackedDeviceRole::LeftController ? 0U : 1U;
            if (const auto profile = profiles.Value()[role].profile;
                candidate.profile != profile && !(profile.value == 0 && candidate.fallback && candidate.profile == fallbackProfile_))
                return Result<NativeScalarActionSamples>::Failure(MakeError(XRErrors::ActionProfileChanged));
            auto sample = ReadScalar(*candidate.action, candidate.device, candidate.bindingIndex);
            if (sample.HasError())
                return Result<NativeScalarActionSamples>::Failure(sample.ErrorValue());
            result.records_[result.count_++] = sample.Value();
        }
        if (auto valid = session_->Validate(session); valid.HasError())
            return Result<NativeScalarActionSamples>::Failure(valid.ErrorValue());
        return Result<NativeScalarActionSamples>::Success(result);
    }
}  // namespace Horo::XR::OpenXRInternal
