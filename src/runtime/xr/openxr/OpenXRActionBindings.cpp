#include "host/OpenXRActionBindings.h"

#include "Horo/Foundation/Utf8.h"

#include <algorithm>
#include <bit>
#include <format>
#include <limits>

namespace Horo::XR::OpenXRInternal {
    const ErrorCodeDescriptor NativeActionSyncUnfocused{.domain = ErrorDomainId{"horo.xr.openxr.action"},
                                                        .code = ErrorCode{"xr.openxr.action.sync_unfocused"},
                                                        .defaultSeverity = ErrorSeverity::Info,
                                                        .summary = "The current OpenXR session is not focused.",
                                                        .remediationHint = {},
                                                        .retryable = true,
                                                        .deprecatedBy = std::nullopt};

    /** @copydoc ValidNativeActionLabel */
    bool ValidNativeActionLabel(const std::string_view label, const std::size_t capacity) noexcept {
        return !label.empty() && label.size() < capacity && label.find('\0') == std::string_view::npos && IsValidUtf8ScalarSequence(label);
    }

    namespace {
        /** @brief Preserves phase and native evidence while translating to Horo-owned error categories. */
        Error NativeFailure(const char *phase, const XrResult result) {
            const auto &descriptor = result == XR_ERROR_PATH_UNSUPPORTED || result == XR_ERROR_FUNCTION_UNSUPPORTED
                                         ? XRErrors::OperationUnsupported
                                         : XRErrors::OperationUnavailable;
            return MakeError(descriptor, std::format("OpenXR {} failed; native result={}", phase, static_cast<std::int32_t>(result)));
        }

        /** @brief Retires a creation prefix in reverse order, keeping the failed and earlier handles available for retry. */
        template <typename Records, typename Destroy>
        Result<void> RetireNativeHandles(Records &records, const Destroy destroy, const char *phase) {
            for (auto record = records.rbegin(); record != records.rend(); ++record) {
                if (record->native == XR_NULL_HANDLE)
                    continue;
                if (const auto result = destroy(record->native); result != XR_SUCCESS)
                    return Result<void>::Failure(NativeFailure(phase, result));
                record->native = XR_NULL_HANDLE;
            }
            return Result<void>::Success();
        }

        /** @brief Resolves only official instance-scoped functions before acquiring any action handle. */
        template <typename GetProc, typename Function>
        Result<void> Load(GetProc getProc, XrInstance instance, const char *name, Function &function) {
            PFN_xrVoidFunction raw{};
            if (const XrResult result = getProc(instance, name, &raw); result != XR_SUCCESS || !raw)
                return Result<void>::Failure(NativeFailure(name, result == XR_SUCCESS ? XR_ERROR_FUNCTION_UNSUPPORTED : result));
            function = std::bit_cast<Function>(raw);
            return Result<void>::Success();
        }

        /** @brief Validates bounded registered native paths without accepting arbitrary user-supplied runtime names. */
        bool Path(const std::string_view path, const std::string_view prefix) {
            return path.starts_with(prefix) && path.size() > prefix.size() && path.size() < XR_MAX_PATH_LENGTH &&
                   path.find('\0') == std::string_view::npos;
        }

        /** @brief Requires bounded host-localized presentation without deriving display text from implementation IDs. */
        Result<void> ValidateLabels(const XRActionBindingSchema &schema, const NativeActionLabels &labels) {
            if (labels.actions.size() != schema.actions.size() || labels.sets.empty() ||
                labels.sets.size() > XRActionBindingLimits::MaximumSets)
                return Result<void>::Failure(
                    MakeError(XRErrors::OperationInvalid, "Provide one localized native label for every action and set."));
            for (std::size_t index = 0; index < labels.sets.size(); ++index) {
                const auto &label = labels.sets[index];
                if (!ValidNativeActionLabel(label.label, XR_MAX_LOCALIZED_ACTION_SET_NAME_SIZE) ||
                    std::ranges::find(schema.actions, label.set, &XRActionDeclaration::set) == schema.actions.end() ||
                    std::ranges::any_of(labels.sets.first(index), [&](const auto &previous) {
                    return previous.set == label.set || previous.label == label.label;
                }))
                    return Result<void>::Failure(
                        MakeError(XRErrors::OperationInvalid, "Native action-set labels must be bounded unique host-localized text."));
            }
            for (std::size_t index = 0; index < labels.actions.size(); ++index) {
                const auto &label = labels.actions[index];
                const auto action = std::ranges::find(schema.actions, label.action, &XRActionDeclaration::action);
                if (action == schema.actions.end() || !ValidNativeActionLabel(label.label, XR_MAX_LOCALIZED_ACTION_NAME_SIZE) ||
                    std::ranges::find(labels.sets, action->set, &NativeActionSetLabel::set) == labels.sets.end())
                    return Result<void>::Failure(
                        MakeError(XRErrors::OperationInvalid,
                                  "Native action labels require registered action/set identities and bounded localized text."));
                if (std::ranges::any_of(labels.actions.first(index), [&](const auto &previous) {
                    const auto previousAction = std::ranges::find(schema.actions, previous.action, &XRActionDeclaration::action);
                    return previous.action == label.action || (previousAction->set == action->set && previous.label == label.label);
                }))
                    return Result<void>::Failure(
                        MakeError(XRErrors::OperationIncompatible, "Native action labels conflict within one action set."));
            }
            return Result<void>::Success();
        }

        /** @brief Checks native catalogs are a bijection with the accepted Horo control registry before native effects. */
        Result<void> ValidatePaths(const std::span<const XRProfileControl> catalog,
                                   const std::span<const NativeInteractionProfilePath> profiles,
                                   const std::span<const NativeActionControlPath> controls) {
            if (profiles.empty() || profiles.size() > XRActionBindingLimits::MaximumProfiles || controls.size() != catalog.size())
                return Result<void>::Failure(
                    MakeError(XRErrors::CapacityExceeded, "Native XR path catalog must exactly cover finite registered controls."));
            for (std::size_t index = 0; index < profiles.size(); ++index) {
                const auto &profile = profiles[index];
                if (!profile.profile.value || !Path(profile.path, "/interaction_profiles/") ||
                    std::ranges::find(catalog, profile.profile, &XRProfileControl::profile) == catalog.end() ||
                    std::ranges::any_of(profiles.first(index), [&](const auto &previous) {
                    return previous.profile == profile.profile || previous.path == profile.path;
                }))
                    return Result<void>::Failure(
                        MakeError(XRErrors::OperationInvalid, "Native XR profile paths must be unique registered catalog entries."));
            }
            for (std::size_t index = 0; index < controls.size(); ++index) {
                const auto &control = controls[index];
                const auto prefix =
                    control.role == XRTrackedDeviceRole::LeftController ? "/user/hand/left/input/" : "/user/hand/right/input/";
                if (!Path(control.path, prefix) ||
                    std::ranges::find(profiles, control.profile, &NativeInteractionProfilePath::profile) == profiles.end() ||
                    std::ranges::none_of(catalog,
                                         [&](const auto &registered) {
                    return registered.profile == control.profile && registered.control == control.control &&
                           registered.role == control.role;
                }) ||
                    std::ranges::any_of(controls.first(index), [&](const auto &previous) {
                    return previous.profile == control.profile &&
                           ((previous.control == control.control && previous.role == control.role) || previous.path == control.path);
                }))
                    return Result<void>::Failure(
                        MakeError(XRErrors::OperationInvalid,
                                  "Native XR component paths require unique exact profile/control/role mappings."));
            }
            return Result<void>::Success();
        }

        /** @brief Maps the admitted existing Input value vocabulary to native action types privately. */
        XrActionType NativeType(Input::ActionValueType type) {
            using enum Input::ActionValueType;
            switch (type) {
                case Digital:
                    return XR_ACTION_TYPE_BOOLEAN_INPUT;
                case Axis1D:
                    return XR_ACTION_TYPE_FLOAT_INPUT;
                case Axis2D:
                    return XR_ACTION_TYPE_VECTOR2F_INPUT;
            }
            return XR_ACTION_TYPE_MAX_ENUM;
        }
    }  // namespace

    /** @copydoc OpenXRActionBindings::OpenXRActionBindings */
    OpenXRActionBindings::OpenXRActionBindings(OpenXRNativeSession &session) noexcept : session_(&session) {}

    /** @copydoc OpenXRActionBindings::~OpenXRActionBindings */
    OpenXRActionBindings::~OpenXRActionBindings() {
        HORO_INVARIANT_MSG(controlThread_ == std::this_thread::get_id(), "OpenXR action owner must retire on its control thread");
        const auto retired = Close();
        HORO_INVARIANT_MSG(retired.HasValue(), "OpenXR action owner requires successful retirement before destruction");
    }

    /** @brief Resolves complete native action lifecycle dispatch before acquiring handles. */
    Result<void> OpenXRActionBindings::Dispatch::Resolve(const NativeActionBindingRequest &request, XrInstance instance) {
        if (!request.getProc)
            return Result<void>::Failure(MakeError(XRErrors::LoaderIncompatible));
        if (auto result = Load(request.getProc, instance, "xrDestroyActionSet", destroySet); result.HasError())
            return result;
        if (auto result = Load(request.getProc, instance, "xrDestroyAction", destroyAction); result.HasError())
            return result;
        if (auto result = Load(request.getProc, instance, "xrStringToPath", stringToPath); result.HasError())
            return result;
        if (auto result = Load(request.getProc, instance, "xrCreateActionSet", createSet); result.HasError())
            return result;
        if (auto result = Load(request.getProc, instance, "xrCreateAction", createAction); result.HasError())
            return result;
        if (auto result = Load(request.getProc, instance, "xrSuggestInteractionProfileBindings", suggest); result.HasError())
            return result;
        if (auto result = Load(request.getProc, instance, "xrAttachSessionActionSets", attach); result.HasError())
            return result;
        if (auto result = Load(request.getProc, instance, "xrGetCurrentInteractionProfile", profile); result.HasError())
            return result;
        if (auto result = Load(request.getProc, instance, "xrSyncActions", sync); result.HasError())
            return result;
        if (auto result = Load(request.getProc, instance, "xrGetActionStateBoolean", booleanState); result.HasError())
            return result;
        if (auto result = Load(request.getProc, instance, "xrGetActionStateFloat", floatState); result.HasError())
            return result;
        if (auto result = Load(request.getProc, instance, "xrGetActionStateVector2f", vectorState); result.HasError())
            return result;
        if (!request.hapticPaths.empty()) {
            if (auto result = Load(request.getProc, instance, "xrEnumerateBoundSourcesForAction", boundHaptics); result.HasError())
                return result;
            if (auto result = Load(request.getProc, instance, "xrApplyHapticFeedback", applyHaptic); result.HasError())
                return result;
            if (auto result = Load(request.getProc, instance, "xrStopHapticFeedback", stopHaptic); result.HasError())
                return result;
        }
        return request.tracking ? ResolveTracking(request, instance) : Result<void>::Success();
    }

    /** @copydoc OpenXRActionBindings::Dispatch::ResolveTracking */
    Result<void> OpenXRActionBindings::Dispatch::ResolveTracking(const NativeActionBindingRequest &request, XrInstance instance) {
        if (auto result = Load(request.getProc, instance, "xrDestroySpace", destroySpace); result.HasError())
            return result;
        if (auto result = Load(request.getProc, instance, "xrCreateReferenceSpace", createReference); result.HasError())
            return result;
        if (request.tracking->base == XRSpaceKind::Stage || request.tracking->alternateReferenceAvailable) {
            if (auto result = Load(request.getProc, instance, "xrGetReferenceSpaceBoundsRect", getBounds); result.HasError())
                return result;
        }
        if (auto result = Load(request.getProc, instance, "xrCreateActionSpace", createSpace); result.HasError())
            return result;
        if (auto result = Load(request.getProc, instance, "xrLocateSpace", locate); result.HasError())
            return result;
        return Load(request.getProc, instance, "xrGetActionStatePose", poseState);
    }

    /** @copydoc OpenXRActionBindings::PreparePresentation */
    Result<void> OpenXRActionBindings::PreparePresentation(NativeOpenXRDispatch dispatch) {
        const auto getProc = dispatch.getProc;
        if (auto lane = ControlLane(); lane.HasError())
            return lane;
        if (sampling_ || !active_ || !getProc || !tracking_.request || tracking_.base == XR_NULL_HANDLE || dispatch_.locateViews)
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        const Operation operation{sampling_};
        auto current = Current(owner_);
        if (current.HasError())
            return Result<void>::Failure(current.ErrorValue());
        PFN_xrLocateViews locate{};
        PFN_xrEnumerateViewConfigurationViews enumerate{};
        if (auto resolved = Load(getProc, current.Value().instance, "xrLocateViews", locate); resolved.HasError())
            return resolved;
        if (auto resolved = Load(getProc, current.Value().instance, "xrEnumerateViewConfigurationViews", enumerate); resolved.HasError())
            return resolved;
        std::uint32_t count{};
        if (const auto counted =
                enumerate(current.Value().instance, current.Value().system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &count, nullptr);
            counted != XR_SUCCESS || count != tracking_.eyeIdentities.size())
            return Result<void>::Failure(MakeError(XRErrors::OperationUnsupported));
        std::array<XrViewConfigurationView, 2> views{};
        for (auto &view : views)
            view.type = XR_TYPE_VIEW_CONFIGURATION_VIEW;
        std::uint32_t written{};
        if (const auto observed = enumerate(current.Value().instance, current.Value().system, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO,
                                            count, &written, views.data());
            observed != XR_SUCCESS || written != count || current.Value().maximumSpaces < tracking_.nextSpaceSlot + count)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));
        for (const auto &view : views)
            if (view.type != XR_TYPE_VIEW_CONFIGURATION_VIEW || view.next || view.recommendedImageRectWidth == 0 ||
                view.recommendedImageRectHeight == 0 || view.maxImageRectWidth < view.recommendedImageRectWidth ||
                view.maxImageRectHeight < view.recommendedImageRectHeight)
                return Result<void>::Failure(MakeError(XRErrors::ViewPlanInvalid));
        if (auto fenced = Current(owner_); fenced.HasError())
            return Result<void>::Failure(fenced.ErrorValue());
        // Cold reserve from the SAME session/space allocator only after real configuration census.
        // Location exposes them only alongside a validated view observation.
        for (auto &eye : tracking_.eyeIdentities)
            eye = {{owner_, {tracking_.nextSpaceSlot++, tracking_.generation}}, XRSpaceKind::View, tracking_.request->origin};
        dispatch_.locateViews = locate;
        return Result<void>::Success();
    }

    /** @brief Creates canonical action sets/actions with generated native names, never user semantic strings. */
    Result<void> OpenXRActionBindings::CreateActions(const XRActionBindingSchema &schema, const NativeActionLabels &labels) {
        std::vector<const XRActionDeclaration *> ordered;
        ordered.reserve(schema.actions.size());
        for (const auto &action : schema.actions) {
            ordered.push_back(&action);
            if (std::ranges::find(sets_, action.set, &Set::id) == sets_.end())
                sets_.push_back({action.set, XR_NULL_HANDLE});
        }
        std::ranges::sort(sets_, {}, &Set::id);
        std::ranges::sort(ordered, {}, [](const auto *action) -> const std::string & {
            return action->action.Value();
        });
        for (auto &set : sets_) {
            XrActionSetCreateInfo info{XR_TYPE_ACTION_SET_CREATE_INFO};
            const auto name = std::format("horo_set_{}", set.id.value);
            std::ranges::copy(name, info.actionSetName);
            const auto label = std::ranges::find(labels.sets, set.id, &NativeActionSetLabel::set);
            std::ranges::copy(label->label, info.localizedActionSetName);
            const auto result = dispatch_.createSet(native_.instance, &info, &set.native);
            if (result != XR_SUCCESS || set.native == XR_NULL_HANDLE)
                return Result<void>::Failure(NativeFailure("create action set", result == XR_SUCCESS ? XR_ERROR_RUNTIME_FAILURE : result));
        }
        for (const auto *action : ordered) {
            const auto set = std::ranges::find(sets_, action->set, &Set::id);
            const std::size_t role = action->role == XRTrackedDeviceRole::LeftController ? 0 : 1;
            XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
            const auto name = std::format("horo_action_{}", actions_.size());
            std::ranges::copy(name, info.actionName);
            const auto label = std::ranges::find(labels.actions, action->action, &NativeActionLabel::action);
            std::ranges::copy(label->label, info.localizedActionName);
            info.actionType = NativeType(action->valueType);
            info.countSubactionPaths = 1;
            info.subactionPaths = &hands_[role];
            actions_.emplace_back(action->action, XR_NULL_HANDLE, action->valueType, action->role);
            const auto result = dispatch_.createAction(set->native, &info, &actions_.back().native);
            if (result != XR_SUCCESS || actions_.back().native == XR_NULL_HANDLE)
                return Result<void>::Failure(NativeFailure("create action", result == XR_SUCCESS ? XR_ERROR_RUNTIME_FAILURE : result));
        }
        return Result<void>::Success();
    }

    /** @copydoc OpenXRActionBindings::SuggestControls */
    Result<std::uint32_t> OpenXRActionBindings::SuggestControls(const Profile &profile,
                                                                const std::span<const XRResolvedActionBinding> bindings,
                                                                const std::span<const NativeActionControlPath> controls,
                                                                const std::span<XrActionSuggestedBinding> suggestions) {
        std::uint32_t count{};
        for (const auto &binding : bindings) {
            if (binding.profile != profile.id)
                continue;
            const auto control = std::ranges::find_if(controls, [&](const auto &candidate) {
                return candidate.profile == binding.profile && candidate.control == binding.control && candidate.role == binding.role;
            });
            const auto action = std::ranges::find(actions_, binding.action, &Action::id);
            const std::string component{control->path};
            XrPath nativePath{};
            if (const auto result = dispatch_.stringToPath(native_.instance, component.c_str(), &nativePath);
                result != XR_SUCCESS || nativePath == XR_NULL_PATH)
                return Result<std::uint32_t>::Failure(
                    NativeFailure("resolve control path", result == XR_SUCCESS ? XR_ERROR_PATH_INVALID : result));
            suggestions[count++] = {action->native, nativePath};
        }
        return Result<std::uint32_t>::Success(count);
    }

    /** @brief Suggests each admitted profile in deterministic ID/action order with exact registered component paths. */
    Result<void> OpenXRActionBindings::Suggest(const XRActionBindingSchema &schema, const std::span<const XRProfileControl> catalog,
                                               const std::span<const XRActionBindingOverride> overrides,
                                               const std::span<const NativeInteractionProfilePath> profiles,
                                               const std::span<const NativeActionControlPath> controls,
                                               const std::span<const NativePoseActionPath> poses) {
        for (auto &profile : profiles_) {
            const auto source = std::ranges::find(profiles, profile.id, &NativeInteractionProfilePath::profile);
            const std::string path{source->path};
            const auto result = dispatch_.stringToPath(native_.instance, path.c_str(), &profile.native);
            if (result != XR_SUCCESS || profile.native == XR_NULL_PATH)
                return Result<void>::Failure(
                    NativeFailure("resolve interaction profile path", result == XR_SUCCESS ? XR_ERROR_PATH_INVALID : result));
            if (std::ranges::find(hands_, profile.native) != hands_.end() ||
                std::ranges::count(profiles_, profile.native, &Profile::native) != 1)
                return Result<void>::Failure(
                    MakeError(XRErrors::OperationIncompatible, "OpenXR interaction profile aliases another profile or controller path."));
        }
        for (const auto &profile : profiles_) {
            const std::array active{XRActiveInteractionProfile{XRTrackedDeviceRole::LeftController, profile.id},
                                    XRActiveInteractionProfile{XRTrackedDeviceRole::RightController, profile.id}};
            auto resolved = ResolveXRActionBindings(schema, catalog, active, overrides);
            if (resolved.HasError())
                return Result<void>::Failure(resolved.ErrorValue());
            std::array<XrActionSuggestedBinding, XRActionBindingLimits::MaximumActions> suggestions{};
            const auto actionCount = SuggestControls(profile, resolved.Value().bindings, controls, suggestions);
            if (actionCount.HasError())
                return Result<void>::Failure(actionCount.ErrorValue());
            std::uint32_t count = actionCount.Value();
            const auto poseCount = tracking_.SuggestPoses(TrackingContext{*this}, profile, poses, std::span{suggestions}.subspan(count));
            if (poseCount.HasError())
                return Result<void>::Failure(poseCount.ErrorValue());
            count += poseCount.Value();
            const auto hapticCount = SuggestHaptics(profile, std::span{suggestions}.subspan(count));
            if (hapticCount.HasError())
                return Result<void>::Failure(hapticCount.ErrorValue());
            count += hapticCount.Value();
            if (count == 0)
                continue;
            const XrInteractionProfileSuggestedBinding info{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING, nullptr, profile.native, count,
                                                            suggestions.data()};
            const auto result = dispatch_.suggest(native_.instance, &info);
            if (result != XR_SUCCESS)
                return Result<void>::Failure(NativeFailure("suggest bindings", result));
        }
        return Result<void>::Success();
    }

    /** @copydoc OpenXRActionBindings::Prepare */
    Result<void> OpenXRActionBindings::Prepare(const NativeActionBindingRequest &request, const std::uint32_t maximumActions) {
        // Snapshot view bounds before any native callback can reenter the caller's request storage.
        const auto &schema = request.schema;
        const auto catalog = request.catalog;
        const auto overrides = request.overrides;
        const auto profiles = request.profiles;
        const auto controls = request.controls;
        const auto labels = request.labels;
        const auto poses = request.posePaths;
        if (auto valid = ValidateXRActionBindings(schema, catalog, overrides); valid.HasError())
            return valid;
        if (maximumActions == 0 || maximumActions > XRActionBindingLimits::MaximumActions || schema.actions.size() > maximumActions)
            return Result<void>::Failure(
                MakeError(XRErrors::CapacityExceeded, "XR action schema exceeds its admitted bounded creation capacity."));
        if (auto valid = ValidatePaths(catalog, profiles, controls); valid.HasError())
            return valid;
        if (auto valid = ValidateLabels(schema, labels); valid.HasError())
            return valid;
        for (const auto &profile : profiles) {
            const std::array active{XRActiveInteractionProfile{XRTrackedDeviceRole::LeftController, profile.profile},
                                    XRActiveInteractionProfile{XRTrackedDeviceRole::RightController, profile.profile}};
            if (auto result = ResolveXRActionBindings(schema, catalog, active, overrides); result.HasError())
                return Result<void>::Failure(result.ErrorValue());
            profiles_.push_back({profile.profile, XR_NULL_PATH});
        }
        std::ranges::sort(profiles_, {}, &Profile::id);
        constexpr std::array hands{"/user/hand/left", "/user/hand/right"};
        for (std::size_t index = 0; index < hands.size(); ++index) {
            const auto result = dispatch_.stringToPath(native_.instance, hands[index], &hands_[index]);
            if (result != XR_SUCCESS || hands_[index] == XR_NULL_PATH)
                return Result<void>::Failure(
                    NativeFailure("resolve controller role", result == XR_SUCCESS ? XR_ERROR_PATH_INVALID : result));
        }
        if (hands_[0] == hands_[1])
            return Result<void>::Failure(
                MakeError(XRErrors::OperationIncompatible, "OpenXR resolved both controllers to the same input path."));
        if (auto result = CreateActions(schema, labels); result.HasError())
            return result;
        if (auto result = tracking_.CreatePoseActions(TrackingContext{*this}, poses); result.HasError())
            return result;
        if (auto result = CreateHapticActions(request.hapticPaths); result.HasError())
            return result;
        if (auto result = tracking_.PrepareGazeAction(TrackingContext{*this}); result.HasError())
            return result;
        if (auto result = Suggest(schema, catalog, overrides, profiles, controls, poses); result.HasError())
            return result;
        if (auto valid = ValidateOwner(); valid.HasError())
            return valid;
        return AttachPreparedSets();
    }

    /** @copydoc OpenXRActionBindings::AttachPreparedSets */
    Result<void> OpenXRActionBindings::AttachPreparedSets() {
        std::array<XrActionSet, XRActionBindingLimits::MaximumSets> sets{};
        std::ranges::transform(sets_, sets.begin(), &Set::native);
        const XrSessionActionSetsAttachInfo info{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO, nullptr, static_cast<std::uint32_t>(sets_.size()),
                                                 sets.data()};
        const auto result = dispatch_.attach(native_.session, &info);
        // A nonnegative result can leave the sets attached, including when session loss is pending.
        if (XR_SUCCEEDED(result))
            attached_ = {native_.session, native_.incarnation, owner_};
        if (result != XR_SUCCESS)
            return Result<void>::Failure(NativeFailure("attach action sets", result));
        if (auto valid = ValidateOwner(); valid.HasError())
            return valid;
        if (auto spaces = tracking_.PrepareSpaces(TrackingContext{*this}); spaces.HasError())
            return spaces;
        return ValidateOwner();
    }

    /** @copydoc OpenXRActionBindings::ControlLane */
    Result<void> OpenXRActionBindings::ControlLane() const {
        if (controlThread_ != std::this_thread::get_id())
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        return Result<void>::Success();
    }

    /** @brief Fences retained identity and complete action publication before native access. */
    Result<NativeSessionBorrow> OpenXRActionBindings::Current(const XRSessionId &session) const {
        if (auto lane = ControlLane(); lane.HasError())
            return Result<NativeSessionBorrow>::Failure(lane.ErrorValue());
        if (!active_)
            return Result<NativeSessionBorrow>::Failure(MakeError(XRErrors::OperationUnavailable));
        if (auto valid = ValidateXRSession(session, owner_); valid.HasError())
            return Result<NativeSessionBorrow>::Failure(valid.ErrorValue());
        return session_->Borrow(session);
    }

    /** @copydoc OpenXRActionBindings::Profiles */
    Result<std::array<XRActiveInteractionProfile, 2>> OpenXRActionBindings::Profiles(const XRSessionId &session) const {
        using Profiles = std::array<XRActiveInteractionProfile, 2>;
        if (auto lane = ControlLane(); lane.HasError())
            return Result<Profiles>::Failure(lane.ErrorValue());
        if (sampling_)
            return Result<Profiles>::Failure(MakeError(XRErrors::OperationUnavailable));
        const Operation operation{sampling_};
        const auto native = Current(session);
        if (native.HasError())
            return Result<Profiles>::Failure(native.ErrorValue());
        auto profiles = dispatch_.ReadProfiles(native.Value().session, hands_, profiles_);
        if (profiles.HasError())
            return profiles;
        if (auto valid = session_->Validate(session); valid.HasError())
            return Result<Profiles>::Failure(valid.ErrorValue());
        return profiles;
    }

    /** @copydoc OpenXRActionBindings::PreparedProfiles */
    Result<std::array<XRActiveInteractionProfile, 2>> OpenXRActionBindings::PreparedProfiles(
        const NativeSessionPreparation &preparation) const {
        using Profiles = std::array<XRActiveInteractionProfile, 2>;
        if (auto lane = ControlLane(); lane.HasError())
            return Result<Profiles>::Failure(lane.ErrorValue());
        if (!preparation_ || !preparation_->complete || active_ || sampling_ || preparation.activeAttempt != preparation_->attempt ||
            preparation.preflight.RuntimeGeneration() != preparation_->preflight.RuntimeGeneration())
            return Result<Profiles>::Failure(MakeError(XRErrors::LoaderPreflightStale));
        const Operation operation{sampling_};
        const auto current = session_->BorrowPreparedSession(preparation);
        if (current.HasError())
            return Result<Profiles>::Failure(current.ErrorValue());
        if (current.Value().session != native_.session || current.Value().incarnation != native_.incarnation)
            return Result<Profiles>::Failure(MakeError(XRErrors::IdentityStale));
        auto profiles = dispatch_.ReadProfiles(native_.session, hands_, profiles_);
        if (profiles.HasError())
            return profiles;
        if (auto validated = ValidateOwner(); validated.HasError())
            return Result<Profiles>::Failure(validated.ErrorValue());
        return profiles;
    }

    /** @copydoc OpenXRActionBindings::Dispatch::ReadProfiles */
    Result<std::array<XRActiveInteractionProfile, 2>> OpenXRActionBindings::Dispatch::ReadProfiles(
        const XrSession session, const std::array<XrPath, 2> &hands, const std::span<const Profile> catalog) const {
        using Profiles = std::array<XRActiveInteractionProfile, 2>;
        Profiles profiles{XRActiveInteractionProfile{XRTrackedDeviceRole::LeftController, {}},
                          XRActiveInteractionProfile{XRTrackedDeviceRole::RightController, {}}};
        for (std::size_t index = 0; index < profiles.size(); ++index) {
            XrInteractionProfileState state{XR_TYPE_INTERACTION_PROFILE_STATE};
            const auto result = profile(session, hands[index], &state);
            if (result != XR_SUCCESS)
                return Result<Profiles>::Failure(NativeFailure("query interaction profile", result));
            if (state.type != XR_TYPE_INTERACTION_PROFILE_STATE || state.next != nullptr)
                return Result<Profiles>::Failure(
                    MakeError(XRErrors::OperationInvalid, "OpenXR interaction-profile publication is malformed."));
            const auto selected = std::ranges::find(catalog, state.interactionProfile, &Profile::native);
            if (selected != catalog.end())
                profiles[index].profile = selected->id;
        }
        return Result<Profiles>::Success(profiles);
    }

    /** @copydoc OpenXRActionBindings::Sync */
    Result<void> OpenXRActionBindings::Sync(const XRSessionId &session) const {
        if (auto lane = ControlLane(); lane.HasError())
            return lane;
        if (sampling_)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable, "OpenXR action sampling is in progress."));
        if (!active_)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));
        if (auto identity = ValidateXRSession(session, owner_); identity.HasError())
            return identity;
        // A failed resynchronization for this owner invalidates its previous unsampled state.
        sampledSequence_ = syncSequence_;
        tracking_.sampledSequence = syncSequence_;
        tracking_.gazeSequence = syncSequence_;
        const Operation operation{sampling_};
        const auto native = Current(session);
        if (native.HasError())
            return Result<void>::Failure(native.ErrorValue());
        std::array<XrActiveActionSet, XRActionBindingLimits::MaximumSets> sets{};
        std::ranges::transform(sets_, sets.begin(), [](const Set &set) {
            return XrActiveActionSet{set.native, XR_NULL_PATH};
        });
        const XrActionsSyncInfo info{XR_TYPE_ACTIONS_SYNC_INFO, nullptr, static_cast<std::uint32_t>(sets_.size()), sets.data()};
        const auto result = dispatch_.sync(native.Value().session, &info);
        if (result == XR_SESSION_NOT_FOCUSED)
            return Result<void>::Failure(WithCause(NativeFailure("synchronize action sets", result), MakeError(NativeActionSyncUnfocused)));
        if (result != XR_SUCCESS)
            return Result<void>::Failure(NativeFailure("synchronize action sets", result));
        if (auto valid = session_->Validate(session); valid.HasError())
            return valid;
        if (syncSequence_ == std::numeric_limits<std::uint64_t>::max())
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable, "OpenXR action synchronization receipt exhausted."));
        ++syncSequence_;
        return Result<void>::Success();
    }

    /** @copydoc OpenXRActionBindings::Close */
    Result<void> OpenXRActionBindings::Close() {
        if (auto lane = ControlLane(); lane.HasError())
            return lane;
        if (sampling_)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable, "OpenXR action sampling is in progress."));
        const Operation operation{sampling_};
        active_ = false;
        if (preparation_)
            preparation_->complete = false;
        if (auto retired = tracking_.CloseSpaces(TrackingContext{*this}); retired.HasError())
            return retired;
        if (auto retired = CloseHaptics(); retired.HasError())
            return retired;
        if (auto retired = tracking_.ClosePoseActions(TrackingContext{*this}); retired.HasError())
            return retired;
        if (auto retired = RetireNativeHandles(actions_, dispatch_.destroyAction, "destroy action"); retired.HasError())
            return retired;
        if (auto retired = RetireNativeHandles(sets_, dispatch_.destroySet, "destroy action set"); retired.HasError())
            return retired;
        actions_.clear();
        sets_.clear();
        profiles_.clear();
        hands_ = {};
        owner_ = {};
        native_ = {};
        dispatch_ = {};
        schemaVersion_ = 0;
        fallbackProfile_ = {};
        syncSequence_ = 0;
        sampledSequence_ = 0;
        preparation_.reset();
        tracking_.ResetRetiredState();
        return Result<void>::Success();
    }
}  // namespace Horo::XR::OpenXRInternal
