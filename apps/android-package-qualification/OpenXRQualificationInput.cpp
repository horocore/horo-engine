#include "OpenXRQualificationInput.h"

#include "Horo/XR/XRErrors.h"

#include <algorithm>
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
    }  // namespace

    /** @brief Gives a finite authored declaration exactly the native shape already consumed by OpenXRActionBindings. */
    struct OpenXRQualificationInput::Catalog final {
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
        std::size_t profileCount{1};

        XRActionBindingSchema Schema(std::span<const Input::ActionDescriptor> registered) const {
            return {1, actions, std::span{suggestions}.first(profileCount * actions.size()), {}, OculusTouch, registered};
        }

        std::span<const XRProfileControl> Controls() const {
            return std::span{controls}.first(profileCount * actions.size());
        }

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

    /** @copydoc OpenXRQualificationInput::OpenXRQualificationInput */
    OpenXRQualificationInput::OpenXRQualificationInput(OpenXRNativeSession &session) : session_(session), native_(session) {}

    /** @copydoc OpenXRQualificationInput::~OpenXRQualificationInput */
    OpenXRQualificationInput::~OpenXRQualificationInput() = default;

    /** @copydoc OpenXRQualificationInput::Prepare */
    Result<OpenXRQualificationInputObservation> OpenXRQualificationInput::Prepare(const NativeSessionPreparation &session,
                                                                                  PFN_xrGetInstanceProcAddr getProc) {
        using Outcome = Result<OpenXRQualificationInputObservation>;
        const auto collection = RegisterActions();
        if (collection.HasError())
            return Outcome::Failure(collection.ErrorValue());
        auto &catalog = *catalog_;
        const auto plus = session_.ReadExtensionAdmission(session.activeAttempt, XR_META_TOUCH_CONTROLLER_PLUS_EXTENSION_NAME);
        if (plus.HasError())
            return Outcome::Failure(plus.ErrorValue());
        catalog.profileCount = plus.Value().state == NativeExtensionState::Enabled ? catalog.profiles.size() : 1;
        const auto controls = catalog.Controls();
        // The cold current-profile query can be empty before a runtime has made controllers active. The declared
        // legacy Oculus Touch profile is sufficient to reserve this private source without claiming active tracking.
        const auto schema = catalog.Schema(router_.Actions());
        const auto origin = XRWorldOriginRevision::Create(session.activeAttempt.Value());
        if (origin.HasError())
            return Outcome::Failure(origin.ErrorValue());
        origin_ = origin.Value();
        const NativeActionBindingRequest request{getProc,
                                                 schema,
                                                 controls,
                                                 {},
                                                 std::span{catalog.profiles}.first(catalog.profileCount),
                                                 std::span{catalog.paths}.first(controls.size()),
                                                 {catalog.labels, catalog.sets},
                                                 std::span{catalog.poses}.first(catalog.profileCount),
                                                 NativeTrackingSpaceRequest{.origin = origin_},
                                                 {}};
        constexpr std::uint32_t PoseActions{1};
        if (const auto prepared = native_.PrepareAttempt(session, AuthoredActions.size() + PoseActions, request); prepared.HasError())
            return Outcome::Failure(prepared.ErrorValue());
        const auto profiles = native_.PreparedProfiles(session);
        if (profiles.HasError())
            return Outcome::Failure(profiles.ErrorValue());
        profiles_ = profiles.Value();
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

    /** @copydoc OpenXRQualificationInput::RegisterActions */
    Result<Input::InputActionCollection> OpenXRQualificationInput::RegisterActions() {
        using Outcome = Result<Input::InputActionCollection>;
        const Input::InputContextId id{"xr.qualification"};
        catalog_ = std::make_unique<Catalog>(id);
        auto &catalog = *catalog_;
        std::vector<Input::ActionDescriptor> registered;
        registered.reserve(catalog.actions.size());
        for (const auto &action : catalog.actions)
            registered.push_back({.id = action.action, .valueType = action.valueType, .context = action.context});
        if (const auto declared = router_.SetActionMap(std::move(registered)); declared.HasError())
            return Outcome::Failure(declared.ErrorValue());
        context_ = router_.PushContext(id, Input::InputContextKind::Gameplay);
        return router_.ActionCollection(context_);
    }

    /** @copydoc OpenXRQualificationInput::Bind */
    Result<void> OpenXRQualificationInput::Bind(const XRSessionId &session, XRSessionLifecycle &lifecycle, const XRFeaturePlan &plan,
                                                NativeOpenXRDispatch dispatch) {
        if (!projection_ || !catalog_)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnavailable));
        if (auto bound = native_.Bind(session); bound.HasError())
            return bound;
        tracking_.emplace(lifecycle);
        if (auto bound = tracking_->Bind(session, {plan.Limits().maximumDevices, 2, plan.Limits().maximumActions}, origin_);
            bound.HasError())
            return bound;
        bindings_.emplace(session, static_cast<IXRBindingNeutralizer &>(*this));
        if (auto updated = bindings_->Update(session, catalog_->Schema(router_.Actions()), catalog_->Controls(), profiles_);
            updated.HasError())
            return updated;
        if (auto bound = projection_->Bind(session, bindings_->Revision()); bound.HasError())
            return bound;
        return native_.PreparePresentation(dispatch);
    }

    /** @copydoc OpenXRQualificationInput::CommitCutoff */
    Result<void> OpenXRQualificationInput::CommitCutoff(const Input::RawInputSnapshot &raw,
                                                        const std::optional<Result<XRTimeEvidence>> &eligibleTime) {
        sampleRefusal_.reset();
        if (tracking_)
            tracking_->Revoke();
        const auto collection = router_.ActionCollection(context_);
        if (collection.HasError())
            return Result<void>::Failure(collection.ErrorValue());
        bool append{};
        if (eligibleTime) {
            if (eligibleTime->HasError()) {
                sampleRefusal_.emplace(eligibleTime->ErrorValue());
            } else {
                const auto admitted = AdmitBinding(collection.Value());
                if (admitted.HasError())
                    sampleRefusal_.emplace(admitted.ErrorValue());
                else
                    append = admitted.Value();
            }
        }
        auto opened = collection.Value().Begin(raw);
        if (opened.HasError())
            return Result<void>::Failure(opened.ErrorValue());
        auto cutoff = std::move(opened).Value();
        if (append) {
            const auto appended = Append(eligibleTime->Value(), cutoff);
            if (appended.HasError()) {
                if (tracking_)
                    tracking_->Revoke();
                sampleRefusal_.emplace(appended.ErrorValue());
            }
        }
        return cutoff.Commit();
    }

    /** @copydoc OpenXRQualificationInput::AdmitBinding */
    Result<bool> OpenXRQualificationInput::AdmitBinding(const Input::InputActionCollection &collection) {
        using Outcome = Result<bool>;
        if (!tracking_ || !bindings_ || !catalog_)
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        const auto session = bindings_->Session();
        const auto observed = native_.Profiles(session);
        if (observed.HasError())
            return Outcome::Failure(observed.ErrorValue());
        const bool rightProfileKnown = observed.Value()[1].profile.value != 0;
        if (projection_) {
            const auto continuity = native_.ValidateProfileContinuity(profiles_, observed.Value());
            if (continuity.HasValue()) {
                profiles_ = observed.Value();
                return Outcome::Success(rightProfileKnown);
            }
            if (!ErrorChainContains(continuity.ErrorValue(), XRErrors::ActionProfileChanged.domain, XRErrors::ActionProfileChanged.code))
                return Outcome::Failure(continuity.ErrorValue());
            if (const auto retired = projection_->Reset(); retired.HasError())
                return Outcome::Failure(retired.ErrorValue());
            projection_.reset();
            return Outcome::Failure(continuity.ErrorValue());  // The caller must commit this withdrawal before sampling again.
        }
        // An unknown profile carries no proof of a physical disconnect or a compatible binding.
        if (!rightProfileKnown)
            return Outcome::Success(false);
        if (const auto updated = bindings_->Update(session, catalog_->Schema(router_.Actions()), catalog_->Controls(), observed.Value());
            updated.HasError())
            return Outcome::Failure(updated.ErrorValue());
        auto source = XRInputProjection::Create(collection, session, *bindings_->Current(), bindings_->Revision());
        if (source.HasError())
            return Outcome::Failure(source.ErrorValue());
        projection_.emplace(std::move(source).Value());
        profiles_ = observed.Value();
        return Outcome::Success(true);
    }

    /** @copydoc OpenXRQualificationInput::Append */
    Result<void> OpenXRQualificationInput::Append(const XRTimeEvidence &time, const Input::InputCollectionFrame &cutoff) {
        using Outcome = Result<void>;
        if (!tracking_ || !bindings_ || !bindings_->Current() || !projection_)
            return Outcome::Failure(MakeError(XRErrors::OperationUnavailable));
        const auto session = bindings_->Session();
        if (const auto synced = native_.Sync(session); synced.HasError())
            return synced;
        const auto poses = native_.ObservePoses(session, time, origin_);
        if (poses.HasError())
            return Outcome::Failure(poses.ErrorValue());
        std::array<XR::RuntimeInternal::TrackingSourceEvidence, 2> sources{};
        const auto nativePoses = poses.Value().Poses();
        if (nativePoses.size() > sources.size())
            return Outcome::Failure(MakeError(XRErrors::CapacityExceeded));
        std::ranges::transform(nativePoses, sources.begin(), [](const auto &pose) {
            return XR::RuntimeInternal::TrackingSourceEvidence{pose.role, pose.kind, pose.active, pose.pose};
        });
        if (auto observed = tracking_->ObserveSources(time, std::span{sources}.first(nativePoses.size())); observed.HasError())
            return observed;
        const auto devices = tracking_->Devices();
        const auto controller = std::ranges::find(devices, Controller, &XRTrackedDeviceRecord::role);
        if (controller == devices.end() || controller->state != XRTrackedDeviceState::Tracked)
            return Outcome::Success();
        const auto actions = native_.Sample(session, *bindings_->Current(), devices, profiles_);
        if (actions.HasError())
            return Outcome::Failure(actions.ErrorValue());
        profiles_ = actions.Value().Profiles();
        std::array<XR::RuntimeInternal::TrackingPoseEvidence, 2> admitted{};
        std::size_t count{};
        for (const auto &pose : nativePoses) {
            const auto device = std::ranges::find(devices, pose.role, &XRTrackedDeviceRecord::role);
            if (pose.active && device != devices.end() && device->state == XRTrackedDeviceState::Tracked)
                admitted[count++] = {device->id, pose.kind, pose.pose};
        }
        if (const auto published = tracking_->Publish({time, origin_, XRTrackingFocusState::Focused, XRTrackingVisibilityState::Visible,
                                                       XRTrackingState::Active, bindings_->Revision(), std::span{admitted}.first(count),
                                                       actions.Value().Actions()});
            published.HasError())
            return published;
        const auto *snapshot = tracking_->Current();
        if (!snapshot)
            return Outcome::Failure(MakeError(XRErrors::TrackingSnapshotStale));
        return projection_->Append(*snapshot, session, snapshot->Revision(), origin_, bindings_->Revision(), cutoff);
    }

    /** @copydoc OpenXRQualificationInput::ReadCommitted */
    Input::ActionValue OpenXRQualificationInput::ReadCommitted(const Input::ActionId &action) {
        return router_.ReadAction(context_, action);
    }

    /** @copydoc OpenXRQualificationInput::SampleRefusal */
    const Error *OpenXRQualificationInput::SampleRefusal() const noexcept {
        return sampleRefusal_ ? &*sampleRefusal_ : nullptr;
    }

    /** @copydoc XR::IXRBindingNeutralizer::Neutralize */
    void OpenXRQualificationInput::Neutralize(const XRSessionId &, std::uint64_t) noexcept {
        if (tracking_)
            tracking_->Revoke();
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
        return CommitCutoff(raw, std::nullopt);
    }

    /** @copydoc OpenXRQualificationInput::Close */
    Result<void> OpenXRQualificationInput::Close() {
        if (projection_) {
            if (const auto reset = projection_->Reset(); reset.HasError())
                return reset;
            projection_.reset();
        }
        bindings_.reset();
        tracking_.reset();
        return native_.Close();
    }
}  // namespace Horo::AndroidQualification
