#include "OpenXRQualificationInput.h"

#include "Horo/XR/XRErrors.h"

#include <array>
#include <utility>

namespace Horo::AndroidQualification {
    using namespace XR;
    using namespace XR::OpenXRInternal;

    namespace {
        constexpr XRInteractionProfileId OculusTouch{1};
        constexpr XRInteractionProfileId MetaTouchPlus{2};
        constexpr XRActionSetId QualificationSet{1};
        constexpr auto Controller = XRTrackedDeviceRole::RightController;

        /** @brief APK-authored cold qualification action, independent of installed product/gameplay mappings. */
        struct ActionSpec final {
            const char *id;
            const char *label;
            Input::ActionValueType type;
            const char *path;
        };

        constexpr std::array AuthoredActions{ActionSpec{"xr.qualify.primary", "Qualification primary", Input::ActionValueType::Digital,
                                                        "/user/hand/right/input/a/click"},
                                             ActionSpec{"xr.qualify.squeeze", "Qualification squeeze", Input::ActionValueType::Axis1D,
                                                        "/user/hand/right/input/squeeze/value"},
                                             ActionSpec{"xr.qualify.stick", "Qualification stick", Input::ActionValueType::Axis2D,
                                                        "/user/hand/right/input/thumbstick"}};

        /** @brief Gives a finite authored declaration exactly the native shape already consumed by OpenXRActionBindings. */
        struct Catalog final {
            std::array<XRActionDeclaration, AuthoredActions.size()> actions{};
            std::array<NativeActionLabel, AuthoredActions.size()> labels{};
            std::array<XRSuggestedActionBinding, AuthoredActions.size() * 2> suggestions{};
            std::array<XRProfileControl, AuthoredActions.size() * 2> controls{};
            std::array<NativeActionControlPath, AuthoredActions.size() * 2> paths{};
            static constexpr std::array profiles{NativeInteractionProfilePath{OculusTouch, "/interaction_profiles/oculus/touch_controller"},
                                                 NativeInteractionProfilePath{MetaTouchPlus,
                                                                              "/interaction_profiles/meta/touch_controller_plus"}};
            static constexpr std::array poses{NativePoseActionPath{OculusTouch, QualificationSet, Controller, XRTrackedPoseKind::Grip,
                                                                   "/user/hand/right/input/grip/pose", "Qualification grip"},
                                              NativePoseActionPath{MetaTouchPlus, QualificationSet, Controller, XRTrackedPoseKind::Grip,
                                                                   "/user/hand/right/input/grip/pose", "Qualification grip"}};
            static constexpr std::array sets{NativeActionSetLabel{QualificationSet, "OpenXR qualification"}};

            explicit Catalog(const Input::InputContextId &context) {
                for (std::size_t index = 0; index < AuthoredActions.size(); ++index) {
                    const auto &spec = AuthoredActions[index];
                    const Input::ActionId id{spec.id};
                    const XRPhysicalControlId control{static_cast<std::uint32_t>(index + 1)};
                    actions[index] = {id, context, spec.type, QualificationSet, Controller, false};
                    labels[index] = {id, spec.label};
                    for (std::size_t profile = 0; profile < profiles.size(); ++profile) {
                        const std::size_t slot = profile * AuthoredActions.size() + index;
                        const auto profileId = profiles[profile].profile;
                        suggestions[slot] = {id, profileId, control};
                        controls[slot] = {profileId, control, Controller, spec.type};
                        paths[slot] = {profileId, control, Controller, spec.path};
                    }
                }
            }
        };
    }  // namespace

    /** @copydoc OpenXRQualificationInput::OpenXRQualificationInput */
    OpenXRQualificationInput::OpenXRQualificationInput(OpenXRNativeSession &session) : session_(session), native_(session) {}

    /** @copydoc OpenXRQualificationInput::Prepare */
    Result<OpenXRQualificationInputObservation> OpenXRQualificationInput::Prepare(const NativeSessionPreparation &session,
                                                                                  PFN_xrGetInstanceProcAddr getProc) {
        using Outcome = Result<OpenXRQualificationInputObservation>;
        const Input::InputContextId id{"xr.qualification"};
        const Catalog catalog{id};
        std::vector<Input::ActionDescriptor> registered;
        registered.reserve(catalog.actions.size());
        for (const auto &action : catalog.actions)
            registered.push_back({.id = action.action, .valueType = action.valueType, .context = action.context});
        if (const auto declared = router_.SetActionMap(std::move(registered)); declared.HasError())
            return Outcome::Failure(declared.ErrorValue());
        context_ = router_.PushContext(id, Input::InputContextKind::Gameplay);
        const auto collection = router_.ActionCollection(context_);
        if (collection.HasError())
            return Outcome::Failure(collection.ErrorValue());
        const auto plus = session_.ReadExtensionAdmission(session.activeAttempt, XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME);
        if (plus.HasError())
            return Outcome::Failure(plus.ErrorValue());
        const std::size_t profileCount = plus.Value().state == NativeExtensionState::Enabled ? catalog.profiles.size() : 1;
        const auto controlCount = profileCount * catalog.actions.size();
        // The cold current-profile query can be empty before a runtime has made controllers active. The declared
        // legacy Oculus Touch profile is sufficient to reserve this private source without claiming active tracking.
        const XRActionBindingSchema schema{1,  catalog.actions, std::span{catalog.suggestions}.first(controlCount),
                                           {}, OculusTouch,     router_.Actions()};
        const auto controls = std::span{catalog.controls}.first(controlCount);
        const auto origin = XRWorldOriginRevision::Create(session.activeAttempt.Value());
        if (origin.HasError())
            return Outcome::Failure(origin.ErrorValue());
        const NativeActionBindingRequest request{getProc,
                                                 schema,
                                                 controls,
                                                 {},
                                                 std::span{catalog.profiles}.first(profileCount),
                                                 std::span{catalog.paths}.first(controlCount),
                                                 {catalog.labels, catalog.sets},
                                                 std::span{catalog.poses}.first(profileCount),
                                                 NativeTrackingSpaceRequest{.origin = origin.Value()},
                                                 {}};
        constexpr std::uint32_t PoseActions{1};
        if (const auto prepared = native_.PrepareAttempt(session, AuthoredActions.size() + PoseActions, request); prepared.HasError())
            return Outcome::Failure(prepared.ErrorValue());
        const auto profiles = native_.PreparedProfiles(session);
        if (profiles.HasError())
            return Outcome::Failure(profiles.ErrorValue());
        const auto bindings = ResolveXRActionBindings(schema, controls, profiles.Value());
        if (bindings.HasError())
            return Outcome::Failure(bindings.ErrorValue());
        if (bindings.Value().bindings.size() != catalog.actions.size())
            return Outcome::Failure(MakeError(XRErrors::OperationUnsupported));
        auto source = XRInputProjection::Prepare(collection.Value(), bindings.Value());
        if (source.HasError())
            return Outcome::Failure(source.ErrorValue());
        projection_.emplace(std::move(source).Value());
        return Outcome::Success({static_cast<std::uint32_t>(catalog.actions.size()), PoseActions});
    }

    /** @copydoc OpenXRQualificationInput::Bind */
    Result<void> OpenXRQualificationInput::Bind(const XRSessionId &session, NativeOpenXRDispatch dispatch) {
        if (!projection_)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));
        if (auto bound = native_.Bind(session); bound.HasError())
            return bound;
        return native_.PreparePresentation(dispatch);
    }

    /** @copydoc OpenXRQualificationInput::Native */
    OpenXRActionBindings &OpenXRQualificationInput::Native() noexcept {
        return native_;
    }

    /** @copydoc OpenXRQualificationInput::CommitNeutral */
    Result<void> OpenXRQualificationInput::CommitNeutral(const Input::RawInputSnapshot &raw) {
        if (projection_) {
            if (const auto withdrawn = projection_->Reset(); withdrawn.HasError())
                return withdrawn;
            projection_.reset();
        }
        const auto collection = router_.ActionCollection(context_);
        if (collection.HasError())
            return Result<void>::Failure(collection.ErrorValue());
        auto opened = collection.Value().Begin(raw);
        if (opened.HasError())
            return Result<void>::Failure(opened.ErrorValue());
        auto neutral = std::move(opened).Value();
        return neutral.Commit();
    }

    /** @copydoc OpenXRQualificationInput::Close */
    Result<void> OpenXRQualificationInput::Close() {
        if (projection_) {
            if (const auto reset = projection_->Reset(); reset.HasError())
                return reset;
            projection_.reset();
        }
        return native_.Close();
    }
}  // namespace Horo::AndroidQualification
