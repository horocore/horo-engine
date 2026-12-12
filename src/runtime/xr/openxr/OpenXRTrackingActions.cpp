#include "host/OpenXRActionBindings.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace Horo::XR::OpenXRInternal {
    namespace {
        /** @brief Preserves the exact failed native tracking operation. */
        Error PoseActionFailure(const char *phase, const XrResult result) {
            return MakeError(XRErrors::OperationUnavailable,
                             std::format("OpenXR {} failed; native result={}", phase, static_cast<std::int32_t>(result)));
        }

        /** @brief Accepts only the registered controller grip/aim vocabulary, never arbitrary runtime paths. */
        bool PosePath(const NativePoseActionPath &path) {
            using enum XRTrackedPoseKind;
            const bool left = path.role == XRTrackedDeviceRole::LeftController;
            if ((!left && path.role != XRTrackedDeviceRole::RightController) || (path.kind != Grip && path.kind != Aim))
                return false;
            if (left) {
                if (path.kind == Grip)
                    return path.path == "/user/hand/left/input/grip/pose";
                return path.path == "/user/hand/left/input/aim/pose";
            }
            if (path.kind == Grip)
                return path.path == "/user/hand/right/input/grip/pose";
            return path.path == "/user/hand/right/input/aim/pose";
        }
    }  // namespace

    /** @copydoc OpenXRActionBindings::Tracking::ValidatePosePaths */
    Result<void> OpenXRActionBindings::Tracking::ValidatePosePaths(const NativeActionBindingRequest &bindingRequest,
                                                                   const std::uint32_t maximumActions) const {
        if (!bindingRequest.tracking && bindingRequest.posePaths.empty())
            return Result<void>::Success();
        if (!bindingRequest.tracking || !bindingRequest.tracking->origin.IsValid() ||
            (bindingRequest.tracking->base != XRSpaceKind::Local && bindingRequest.tracking->base != XRSpaceKind::Stage) ||
            bindingRequest.posePaths.size() > XRActionBindingLimits::MaximumProfiles * 4)
            return Result<void>::Failure(MakeError(XRErrors::OperationInvalid));
        const auto &tracking = *bindingRequest.tracking;
        if (const auto warning = tracking.stageBoundaryWarningMeters;
            warning && (!std::isfinite(*warning) || *warning < 0.0F ||
                        (tracking.base != XRSpaceKind::Stage && !tracking.alternateReferenceAvailable)))
            return Result<void>::Failure(
                MakeError(XRErrors::OperationInvalid, "Stage boundary advisory requires a finite clearance and Stage space."));
        if (tracking.worldFromBase) {
            const auto &worldFromBase = *tracking.worldFromBase;
            const auto rotation = worldFromBase.rotation.TryNormalized();
            if (!Math::IsFinite(worldFromBase.translation) || !Math::IsFinite(worldFromBase.scale) ||
                std::abs(worldFromBase.scale.x - 1.0F) > 0.00001F || std::abs(worldFromBase.scale.y - 1.0F) > 0.00001F ||
                std::abs(worldFromBase.scale.z - 1.0F) > 0.00001F || rotation.HasError())
                return Result<void>::Failure(MakeError(XRErrors::OperationInvalid));
            const auto offset = rotation.Value().Inverse().TryRotate(-worldFromBase.translation);
            if (offset.HasError() || !Math::IsFinite(offset.Value()))
                return Result<void>::Failure(
                    MakeError(XRErrors::OperationInvalid, "World reference calibration has a nonfinite inverse offset."));
        }
        std::size_t unique = 0;
        for (std::size_t index = 0; index < bindingRequest.posePaths.size(); ++index) {
            const auto &path = bindingRequest.posePaths[index];
            const auto previous = bindingRequest.posePaths.first(index);
            if (!PosePath(path) || path.label.empty() || path.label.size() >= XR_MAX_LOCALIZED_ACTION_NAME_SIZE ||
                path.label.find('\0') != std::string_view::npos ||
                std::ranges::find(bindingRequest.profiles, path.profile, &NativeInteractionProfilePath::profile) ==
                    bindingRequest.profiles.end() ||
                std::ranges::find(bindingRequest.schema.actions, path.set, &XRActionDeclaration::set) ==
                    bindingRequest.schema.actions.end() ||
                std::ranges::any_of(previous, [&](const auto &entry) {
                return entry.role == path.role && entry.kind == path.kind &&
                       (entry.profile == path.profile || entry.set != path.set || entry.label != path.label);
            }))
                return Result<void>::Failure(MakeError(XRErrors::OperationInvalid));
            if (std::ranges::none_of(previous, [&](const auto &entry) {
                return entry.role == path.role && entry.kind == path.kind;
            }))
                ++unique;
        }
        if (unique > 4 || bindingRequest.schema.actions.size() + unique > maximumActions)
            return Result<void>::Failure(MakeError(XRErrors::CapacityExceeded));
        return Result<void>::Success();
    }

    /** @copydoc OpenXRActionBindings::Tracking::CreatePoseActions */
    Result<void> OpenXRActionBindings::Tracking::CreatePoseActions(const TrackingContext &context,
                                                                   const std::span<const NativePoseActionPath> paths) {
        for (const auto &path : paths) {
            if (std::ranges::any_of(actions, [&](const auto &entry) {
                return entry.role == path.role && entry.kind == path.kind;
            }))
                continue;
            const auto set = std::ranges::find(context.Sets(), path.set, &Set::id);
            const std::size_t role = path.role == XRTrackedDeviceRole::LeftController ? 0 : 1;
            XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
            const auto name = std::format("horo_pose_{}", actions.size());
            std::ranges::copy(name, info.actionName);
            std::ranges::copy(path.label, info.localizedActionName);
            info.actionType = XR_ACTION_TYPE_POSE_INPUT;
            info.countSubactionPaths = 1;
            info.subactionPaths = &context.Hands()[role];
            actions.emplace_back(path.set, path.role, path.kind);
            const auto result = context.DispatchTable().createAction(set->native, &info, &actions.back().native);
            if (result != XR_SUCCESS || actions.back().native == XR_NULL_HANDLE)
                return Result<void>::Failure(
                    PoseActionFailure("create pose action", result != XR_SUCCESS ? result : XR_ERROR_RUNTIME_FAILURE));
        }
        return Result<void>::Success();
    }

    /** @copydoc OpenXRActionBindings::Tracking::SuggestPoses */
    Result<std::uint32_t> OpenXRActionBindings::Tracking::SuggestPoses(const TrackingContext &context, const Profile &profile,
                                                                       const std::span<const NativePoseActionPath> paths,
                                                                       const std::span<XrActionSuggestedBinding> output) const {
        std::uint32_t count = 0;
        for (const auto &path : paths) {
            if (path.profile != profile.id)
                continue;
            const auto action = std::ranges::find_if(actions, [&](const auto &entry) {
                return entry.role == path.role && entry.kind == path.kind;
            });
            if (count == output.size() || action == actions.end())
                return Result<std::uint32_t>::Failure(MakeError(XRErrors::CapacityExceeded));
            const std::string component{path.path};
            XrPath native{};
            if (const auto result = context.DispatchTable().stringToPath(context.Native().instance, component.c_str(), &native);
                result != XR_SUCCESS || native == XR_NULL_PATH)
                return Result<std::uint32_t>::Failure(
                    PoseActionFailure("resolve pose path", result != XR_SUCCESS ? result : XR_ERROR_PATH_INVALID));
            output[count++] = {action->native, native};
        }
        return Result<std::uint32_t>::Success(count);
    }

    /** @copydoc OpenXRActionBindings::Tracking::PrepareGazeAction */
    Result<void> OpenXRActionBindings::Tracking::PrepareGazeAction(const TrackingContext &context) {
        if (!request || !request->consentedGazeSet)
            return Result<void>::Success();
        const auto set = std::ranges::find(context.Sets(), *request->consentedGazeSet, &Set::id);
        if (set == context.Sets().end())
            return Result<void>::Failure(MakeError(XRErrors::OperationInvalid));

        const auto &native = context.Native();
        const auto &dispatch = context.DispatchTable();
        constexpr char profilePath[] = "/interaction_profiles/ext/eye_gaze_interaction";
        constexpr char inputPath[] = "/user/eyes_ext/input/gaze_ext/pose";
        XrPath profile{XR_NULL_PATH};
        XrPath input{XR_NULL_PATH};
        const auto resolve = [&](const char *path, XrPath &destination) {
            const auto result = dispatch.stringToPath(native.instance, path, &destination);
            return result == XR_SUCCESS && destination == XR_NULL_PATH ? XR_ERROR_PATH_INVALID : result;
        };
        if (const auto result = resolve(profilePath, profile); result != XR_SUCCESS)
            return Result<void>::Failure(PoseActionFailure("resolve gaze interaction profile", result));
        if (const auto result = resolve(inputPath, input); result != XR_SUCCESS)
            return Result<void>::Failure(PoseActionFailure("resolve gaze input", result));

        XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
        constexpr char name[] = "horo_eye_gaze";
        constexpr char label[] = "Eye gaze";
        std::ranges::copy(name, info.actionName);
        std::ranges::copy(label, info.localizedActionName);
        info.actionType = XR_ACTION_TYPE_POSE_INPUT;
        if (const auto result = dispatch.createAction(set->native, &info, &gazeAction);
            result != XR_SUCCESS || gazeAction == XR_NULL_HANDLE)
            return Result<void>::Failure(PoseActionFailure("create gaze action", result == XR_SUCCESS ? XR_ERROR_RUNTIME_FAILURE : result));
        const XrActionSuggestedBinding binding{gazeAction, input};
        const XrInteractionProfileSuggestedBinding suggestion{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING, nullptr, profile, 1, &binding};
        if (const auto result = dispatch.suggest(native.instance, &suggestion); result != XR_SUCCESS)
            return Result<void>::Failure(PoseActionFailure("suggest gaze binding", result));
        return Result<void>::Success();
    }

    /** @copydoc OpenXRActionBindings::Tracking::ClosePoseActions */
    Result<void> OpenXRActionBindings::Tracking::ClosePoseActions(const TrackingContext &context) {
        if (gazeAction != XR_NULL_HANDLE) {
            const auto result = context.DispatchTable().destroyAction(gazeAction);
            if (result != XR_SUCCESS)
                return Result<void>::Failure(PoseActionFailure("destroy gaze action", result));
            gazeAction = XR_NULL_HANDLE;
        }
        for (auto action = actions.rbegin(); action != actions.rend(); ++action) {
            if (action->native == XR_NULL_HANDLE)
                continue;
            const auto result = context.DispatchTable().destroyAction(action->native);
            if (result != XR_SUCCESS)
                return Result<void>::Failure(PoseActionFailure("destroy pose action", result));
            action->native = XR_NULL_HANDLE;
        }
        return Result<void>::Success();
    }
}  // namespace Horo::XR::OpenXRInternal
