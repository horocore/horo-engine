#include "host/OpenXRActionBindings.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace Horo::XR::OpenXRInternal {
    namespace {
        /** @brief Lookup slot only after matching one of the baseline controller roles. */
        std::optional<std::size_t> HapticHand(const XRTrackedDeviceRole role) noexcept {
            if (role == XRTrackedDeviceRole::LeftController)
                return 0;
            if (role == XRTrackedDeviceRole::RightController)
                return 1;
            return std::nullopt;
        }

        constexpr std::array HapticPaths{"/user/hand/left/output/haptic", "/user/hand/right/output/haptic"};
        constexpr std::array HapticNames{"horo_vibration_left", "horo_vibration_right"};

        /** @brief Preserves native output diagnostics, including positive no-submission results. */
        Error HapticFailure(const char *phase, const XrResult result) {
            const auto &code = result == XR_ERROR_PATH_UNSUPPORTED ? XRErrors::OperationUnsupported : XRErrors::OperationUnavailable;
            return MakeError(code, std::format("OpenXR {} returned native result={}", phase, static_cast<std::int32_t>(result)));
        }

        /** @brief Stops could not reach hardware and no command may be sent during parent retirement. */
        bool OutputUnavailable(const XrResult result) noexcept {
            return result == XR_SESSION_NOT_FOCUSED || result == XR_SESSION_LOSS_PENDING || result == XR_ERROR_SESSION_LOST ||
                   result == XR_ERROR_INSTANCE_LOST;
        }
    }  // namespace

    /** @copydoc OpenXRActionBindings::ValidateHapticPaths */
    Result<std::uint32_t> OpenXRActionBindings::ValidateHapticPaths(const NativeActionBindingRequest &request,
                                                                    const std::uint32_t maximumActions) const {
        using Count = Result<std::uint32_t>;
        if (request.hapticPaths.size() > NativeHapticActionPath::MaximumRoutes)
            return Count::Failure(MakeError(XRErrors::CapacityExceeded));
        std::array<const NativeHapticActionPath *, HapticPaths.size()> routes{};
        std::uint32_t count{};
        for (std::size_t index = 0; index < request.hapticPaths.size(); ++index) {
            const auto &path = request.hapticPaths[index];
            const auto hand = HapticHand(path.role);
            if (!hand || path.path != HapticPaths[*hand] || path.label.empty() || path.label.size() >= XR_MAX_LOCALIZED_ACTION_NAME_SIZE ||
                path.label.find('\0') != std::string_view::npos ||
                std::ranges::find(request.profiles, path.profile, &NativeInteractionProfilePath::profile) == request.profiles.end() ||
                std::ranges::find(request.schema.actions, path.set, &XRActionDeclaration::set) == request.schema.actions.end())
                return Count::Failure(MakeError(XRErrors::OperationInvalid, "Invalid registered OpenXR vibration route."));
            const auto *previous = routes[*hand];
            if (previous) {
                if (previous->set != path.set || previous->label != path.label ||
                    std::ranges::any_of(request.hapticPaths.first(index), [&](const auto &candidate) {
                    return candidate.role == path.role && candidate.profile == path.profile;
                }))
                    return Count::Failure(MakeError(XRErrors::OperationInvalid, "Conflicting OpenXR vibration routes."));
            } else {
                routes[*hand] = &path;
                ++count;
            }
        }
        if (count > maximumActions || request.schema.actions.size() > maximumActions - count)
            return Count::Failure(MakeError(XRErrors::CapacityExceeded));
        return Count::Success(count);
    }

    /** @copydoc OpenXRActionBindings::CreateHapticActions */
    Result<void> OpenXRActionBindings::CreateHapticActions(const std::span<const NativeHapticActionPath> paths) {
        for (const auto &path : paths) {
            const auto hand = *HapticHand(path.role);
            auto &action = haptics_[hand];
            action.profiles[action.profileCount++] = path.profile;
            if (action.native != XR_NULL_HANDLE)
                continue;
            const auto result = dispatch_.stringToPath(native_.instance, HapticPaths[hand], &action.source);
            if (result != XR_SUCCESS || action.source == XR_NULL_PATH)
                return Result<void>::Failure(
                    HapticFailure("resolve vibration path", result == XR_SUCCESS ? XR_ERROR_PATH_INVALID : result));

            const auto set = std::ranges::find(sets_, path.set, &Set::id);
            XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
            std::ranges::copy(std::string_view{HapticNames[hand]}, info.actionName);
            std::ranges::copy(path.label, info.localizedActionName);
            info.actionType = XR_ACTION_TYPE_VIBRATION_OUTPUT;
            info.countSubactionPaths = 1;
            info.subactionPaths = &hands_[hand];
            const auto created = dispatch_.createAction(set->native, &info, &action.native);
            if (created != XR_SUCCESS || action.native == XR_NULL_HANDLE)
                return Result<void>::Failure(
                    HapticFailure("create vibration action", created == XR_SUCCESS ? XR_ERROR_RUNTIME_FAILURE : created));
        }
        return Result<void>::Success();
    }

    /** @copydoc OpenXRActionBindings::SuggestHaptics */
    Result<std::uint32_t> OpenXRActionBindings::SuggestHaptics(const Profile &profile,
                                                               const std::span<XrActionSuggestedBinding> output) const {
        std::uint32_t count{};
        for (const auto &action : haptics_) {
            const auto catalog = std::span{action.profiles}.first(action.profileCount);
            if (std::ranges::find(catalog, profile.id) == catalog.end())
                continue;
            if (count == output.size())
                return Result<std::uint32_t>::Failure(MakeError(XRErrors::CapacityExceeded));
            output[count++] = {action.native, action.source};
        }
        return Result<std::uint32_t>::Success(count);
    }

    /** @copydoc OpenXRActionBindings::ValidateHapticSource */
    Result<void> OpenXRActionBindings::ValidateHapticSource(const std::size_t hand) {
        const auto &action = haptics_[hand];
        if (action.native == XR_NULL_HANDLE)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnsupported, "No vibration output is admitted for this controller."));
        XrInteractionProfileState observed{XR_TYPE_INTERACTION_PROFILE_STATE};
        if (const auto result = dispatch_.profile(native_.session, hands_[hand], &observed); result != XR_SUCCESS) {
            ObserveHapticSessionStatus(result);
            return Result<void>::Failure(HapticFailure("observe vibration profile", result));
        }
        if (observed.type != XR_TYPE_INTERACTION_PROFILE_STATE || observed.next != nullptr)
            return Result<void>::Failure(MakeError(XRErrors::OperationInvalid, "OpenXR vibration profile observation is malformed."));
        const auto profile = std::ranges::find(profiles_, observed.interactionProfile, &Profile::native);
        const auto catalog = std::span{action.profiles}.first(action.profileCount);
        if (profile == profiles_.end() || std::ranges::find(catalog, profile->id) == catalog.end())
            return Result<void>::Failure(
                MakeError(XRErrors::OperationUnsupported, "The current interaction profile has no admitted vibration."));
        if (auto current = ValidateOwner(); current.HasError())
            return current;
        const XrBoundSourcesForActionEnumerateInfo request{XR_TYPE_BOUND_SOURCES_FOR_ACTION_ENUMERATE_INFO, nullptr, action.native};
        std::uint32_t count{};
        // OpenXR bound source values are opaque. The dedicated action already scopes the query to one hand.
        const auto result = dispatch_.boundHaptics(native_.session, &request, 0, &count, nullptr);
        if (result != XR_SUCCESS) {
            ObserveHapticSessionStatus(result);
            return Result<void>::Failure(HapticFailure("observe bound vibration output", result));
        }
        if (count > 1)
            return Result<void>::Failure(MakeError(XRErrors::CapacityExceeded, "Vibration output has multiple bound native sources."));
        if (count == 0)
            return Result<void>::Failure(
                MakeError(XRErrors::OperationUnsupported, "The admitted vibration output is not bound by the runtime."));
        return ValidateOwner();
    }

    /** @copydoc OpenXRActionBindings::ObserveHapticSessionStatus */
    void OpenXRActionBindings::ObserveHapticSessionStatus(const XrResult result) noexcept {
        if (result == XR_SESSION_NOT_FOCUSED) {
            // A focus refusal cannot create an effect, but can precede the event that revokes both existing outputs.
            for (auto &action : haptics_)
                action.stopRequested |= action.submitted;
            return;
        }
        if (result != XR_SESSION_LOSS_PENDING && result != XR_ERROR_SESSION_LOST && result != XR_ERROR_INSTANCE_LOST)
            return;
        hapticSessionLost_ = true;
        RequestHapticCancellation();
    }

    /** @copydoc OpenXRActionBindings::ApplyHaptic */
    Result<void> OpenXRActionBindings::ApplyHaptic(const XRSessionId &session, const XRTrackedDeviceRole role,
                                                   const NativeHapticVibration vibration) {
        if (auto lane = ControlLane(); lane.HasError())
            return lane;
        if (sampling_)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));
        const Operation operation{sampling_};
        const auto hand = HapticHand(role);
        if (!hand || !std::isfinite(vibration.amplitude) || vibration.amplitude < 0.0F || vibration.amplitude > 1.0F ||
            vibration.duration.ToNanoseconds() <= 0)
            return Result<void>::Failure(MakeError(XRErrors::OperationInvalid));
        auto &action = haptics_[*hand];
        // The first owner check can itself deliver a focus or device cancellation.
        const Operation submission{action.submitting};
        const auto current = Current(session);
        if (current.HasError())
            return Result<void>::Failure(current.ErrorValue());
        if (hapticSessionLost_)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable, "The OpenXR vibration session is retiring."));
        if (action.stopRequested)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable, "Previous vibration cancellation is pending."));
        if (auto available = ValidateHapticSource(*hand); available.HasError()) {
            // A lost binding can precede the device event. Retire the old effect before accepting a rebound source.
            action.stopRequested |= action.submitted;
            return available;
        }
        if (action.stopRequested)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable, "Vibration admission was revoked."));
        const XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO, nullptr, action.native, hands_[*hand]};
        const XrHapticVibration effect{XR_TYPE_HAPTIC_VIBRATION, nullptr, vibration.duration.ToNanoseconds(), XR_FREQUENCY_UNSPECIFIED,
                                       vibration.amplitude};
        const auto result = dispatch_.applyHaptic(native_.session, &info, reinterpret_cast<const XrHapticBaseHeader *>(&effect));
        // An unexpected positive result does not confirm the command, but may have changed the output.
        if (XR_SUCCEEDED(result) && result != XR_SESSION_NOT_FOCUSED) {
            action.submitted = true;
            action.stopRequested |= result != XR_SUCCESS;
        }
        if (result != XR_SUCCESS) {
            // The route can disappear between enumeration and submission. Only an earlier accepted pulse needs a stop.
            if (result == XR_ERROR_PATH_UNSUPPORTED)
                action.stopRequested |= action.submitted;
            ObserveHapticSessionStatus(result);
            return Result<void>::Failure(HapticFailure("submit vibration", result));
        }
        // An accepted native effect remains ours to stop if final host validation revokes its owner.
        if (!action.stopRequested) {
            if (auto valid = ValidateOwner(); valid.HasError()) {
                action.stopRequested = true;
                return valid;
            }
        }
        if (action.stopRequested)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable, "Vibration cancellation is pending."));
        return Result<void>::Success();
    }

    /** @copydoc OpenXRActionBindings::StopNativeHaptic */
    Result<XrResult> OpenXRActionBindings::StopNativeHaptic(const std::size_t hand) {
        auto &action = haptics_[hand];
        if (!action.submitted) {
            action.stopRequested = false;
            return Result<XrResult>::Success(XR_SUCCESS);
        }
        action.stopRequested = true;
        const XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO, nullptr, action.native, hands_[hand]};
        const auto result = dispatch_.stopHaptic(native_.session, &info);
        ObserveHapticSessionStatus(result);
        if (result == XR_SUCCESS) {
            action.submitted = false;
            action.stopRequested = false;
        } else if (!OutputUnavailable(result)) {
            return Result<XrResult>::Failure(HapticFailure("stop vibration", result));
        }
        return Result<XrResult>::Success(result);
    }

    /** @copydoc OpenXRActionBindings::StopHaptic */
    Result<void> OpenXRActionBindings::StopHaptic(const XRSessionId &session, const XRTrackedDeviceRole role) {
        if (auto lane = ControlLane(); lane.HasError())
            return lane;
        if (sampling_)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));
        const Operation operation{sampling_};
        const auto current = Current(session);
        if (current.HasError())
            return Result<void>::Failure(current.ErrorValue());
        const auto hand = HapticHand(role);
        if (!hand)
            return Result<void>::Failure(MakeError(XRErrors::OperationInvalid));
        if (haptics_[*hand].native == XR_NULL_HANDLE)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnsupported));
        const auto stopped = StopNativeHaptic(*hand);
        if (stopped.HasError())
            return Result<void>::Failure(stopped.ErrorValue());
        if (stopped.Value() != XR_SUCCESS)
            return Result<void>::Failure(HapticFailure("stop vibration", stopped.Value()));
        return ValidateOwner();
    }

    /** @copydoc OpenXRActionBindings::RequestHapticCancellation */
    void OpenXRActionBindings::RequestHapticCancellation(const std::optional<XRTrackedDeviceRole> role) noexcept {
        if (controlThread_ != std::this_thread::get_id())
            return;
        const auto request = [](HapticAction &action) {
            action.stopRequested |= action.submitting || action.submitted;
        };
        if (!role)
            std::ranges::for_each(haptics_, request);
        else if (const auto hand = HapticHand(*role))
            request(haptics_[*hand]);
    }

    /** @copydoc OpenXRActionBindings::ProgressHapticCancellation */
    Result<void> OpenXRActionBindings::ProgressHapticCancellation(const XRSessionId &session) {
        if (auto lane = ControlLane(); lane.HasError())
            return lane;
        if (std::ranges::none_of(haptics_, &HapticAction::stopRequested))
            return Result<void>::Success();
        if (sampling_)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));
        const Operation operation{sampling_};
        const auto current = Current(session);
        if (current.HasError())
            return Result<void>::Failure(current.ErrorValue());
        std::optional<Error> failure;
        for (std::size_t hand = 0; hand < haptics_.size(); ++hand) {
            if (!haptics_[hand].stopRequested)
                continue;
            if (auto stopped = StopNativeHaptic(hand); stopped.HasError() && !failure)
                failure = std::move(stopped).ErrorValue();
            if (auto stillCurrent = ValidateOwner(); stillCurrent.HasError())
                return stillCurrent;
        }
        return failure ? Result<void>::Failure(std::move(*failure)) : Result<void>::Success();
    }

    /** @copydoc OpenXRActionBindings::CloseHaptics */
    Result<void> OpenXRActionBindings::CloseHaptics() {
        std::optional<Error> failure;
        for (std::size_t hand = 0; hand < haptics_.size(); ++hand)
            if (auto stopped = StopNativeHaptic(hand); stopped.HasError() && !failure)
                failure = std::move(stopped).ErrorValue();
        if (failure)
            return Result<void>::Failure(std::move(*failure));
        for (auto &action : haptics_) {
            if (action.native == XR_NULL_HANDLE)
                continue;
            const auto result = dispatch_.destroyAction(action.native);
            if (result != XR_SUCCESS)
                return Result<void>::Failure(HapticFailure("destroy vibration action", result));
            action.native = XR_NULL_HANDLE;
        }
        haptics_ = {};
        hapticSessionLost_ = false;
        return Result<void>::Success();
    }
}  // namespace Horo::XR::OpenXRInternal
