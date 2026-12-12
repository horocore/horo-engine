#include "Horo/XR/XRInputProjection.h"

#include "Horo/XR/XRErrors.h"
#include "XRBindingValidation.h"

#include <algorithm>
#include <bitset>

namespace Horo::XR {
    namespace {
        [[nodiscard]] XRTrackedActionKind ActionKind(const Input::ActionValueType type) noexcept {
            using enum Horo::XR::XRTrackedActionKind;
            switch (type) {
                using enum Horo::Input::ActionValueType;
                case Digital:
                    return Boolean;
                case Axis1D:
                    return Scalar;
                case Axis2D:
                    return Vector2;
            }
            return Count;
        }
    }  // namespace

    /** @copydoc XRInputProjection::Create */
    Result<XRInputProjection> XRInputProjection::Create(const Input::InputActionCollection &port, const XRSessionId &session,
                                                        const XRResolvedActionBindings &plan, const std::uint64_t bindingRevision) {
        if (!session.IsValid() || bindingRevision == 0)
            return Result<XRInputProjection>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
        auto prepared = Prepare(port, plan);
        if (prepared.HasError())
            return prepared;
        auto projection = std::move(prepared).Value();
        if (auto bound = projection.Bind(session, bindingRevision); bound.HasError())
            return Result<XRInputProjection>::Failure(bound.ErrorValue());
        return Result<XRInputProjection>::Success(std::move(projection));
    }

    /** @copydoc XRInputProjection::Prepare */
    Result<XRInputProjection> XRInputProjection::Prepare(const Input::InputActionCollection &port, const XRResolvedActionBindings &plan) {
        if (plan.schemaVersion == 0 || plan.bindings.empty())
            return Result<XRInputProjection>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
        if (plan.bindings.size() > XRActionBindingLimits::MaximumActions)
            return Result<XRInputProjection>::Failure(MakeError(XRErrors::CapacityExceeded));
        std::vector<Input::ActionDescriptor> schemas;
        schemas.reserve(plan.bindings.size());
        BindingInternal::SetBudget sets;
        BindingInternal::ProfileBudget profiles;
        for (const auto &binding : plan.bindings) {
            // The snapshot carries binding indices. Reordering here would silently change their meaning.
            if (!BindingInternal::ValidNames(binding.action, binding.context) ||
                (!schemas.empty() && schemas.back().id.Value() >= binding.action.Value()))
                return Result<XRInputProjection>::Failure(
                    MakeError(XRErrors::TrackingSnapshotInvalid, "XR bindings require bounded UTF-8 names and unique actions in canonical order."));
            if (binding.role >= XRTrackedDeviceRole::Count || ActionKind(binding.valueType) == XRTrackedActionKind::Count)
                return Result<XRInputProjection>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
            if (!BindingInternal::Controller(binding.role))
                return Result<XRInputProjection>::Failure(
                    MakeError(XRErrors::OperationUnsupported, "XR bindings support explicit controller roles."));
            if (!binding.set.value || !binding.profile.value || !binding.control.value)
                return Result<XRInputProjection>::Failure(
                    MakeError(XRErrors::TrackingSnapshotInvalid, "Resolved XR bindings require set, profile and control identities."));
            if (!sets.Admit(binding.set) || !profiles.Admit(binding.profile))
                return Result<XRInputProjection>::Failure(MakeError(XRErrors::CapacityExceeded));
            if (BindingInternal::Conflicts(std::span{plan.bindings}.first(schemas.size()), binding))
                return Result<XRInputProjection>::Failure(
                    MakeError(XRErrors::TrackingSnapshotInvalid, "XR bindings conflict on a physical control in one Input context."));
            schemas.push_back({.id = binding.action, .valueType = binding.valueType, .context = binding.context});
        }
        auto registered = port.RegisterSource(schemas);
        if (registered.HasError())
            return Result<XRInputProjection>::Failure(registered.ErrorValue());
        XRInputProjection result{std::move(registered).Value()};
        result.count_ = plan.bindings.size();
        for (std::size_t index = 0; index < result.count_; ++index)
            result.bindings_[index] = {plan.bindings[index].role, ActionKind(plan.bindings[index].valueType)};
        return Result<XRInputProjection>::Success(std::move(result));
    }

    /** @copydoc XRInputProjection::Bind */
    Result<void> XRInputProjection::Bind(const XRSessionId &session, const std::uint64_t bindingRevision) {
        if (!session.IsValid() || bindingRevision == 0)
            return Result<void>::Failure(MakeError(XRErrors::IdentityInvalid));
        if (session_.IsValid())
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        if (auto current = source_.Validate(); current.HasError())
            return current;
        session_ = session;
        bindingRevision_ = bindingRevision;
        return Result<void>::Success();
    }

    /** @copydoc XRInputProjection::Append */
    Result<void> XRInputProjection::Append(const XRTrackingSnapshot &snapshot, const XRSessionId &activeSession,
                                           const XRTrackingSnapshotRevision expectedSnapshotRevision,
                                           const XRWorldOriginRevision activeOriginRevision, const std::uint64_t currentBindingRevision,
                                           const Input::InputCollectionFrame &frame) const {
        if (auto valid = ValidateXRTrackingSnapshot(snapshot, activeSession, expectedSnapshotRevision, activeOriginRevision);
            valid.HasError())
            return valid;
        if (activeSession != session_ || currentBindingRevision != bindingRevision_ || snapshot.BindingRevision() != bindingRevision_)
            return Result<void>::Failure(MakeError(XRErrors::TrackingSnapshotStale));
        std::array<Input::CollectedActionValue, XRActionBindingLimits::MaximumActions> values{};
        std::bitset<XRActionBindingLimits::MaximumActions> selected;
        std::size_t count = 0;
        for (const auto &sample : snapshot.Actions()) {
            if (sample.bindingIndex >= count_ || selected.test(sample.bindingIndex))
                return Result<void>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
            const auto device = std::ranges::find(snapshot.Devices(), sample.device, &XRTrackedDeviceRecord::id);
            if (const auto &binding = bindings_[sample.bindingIndex];
                device == snapshot.Devices().end() || binding.role != device->role || binding.kind != sample.kind)
                return Result<void>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
            selected.set(sample.bindingIndex);
            // A disconnected device reports withdrawal, not a released control that can retain pending presses.
            if (device->state == XRTrackedDeviceState::Disconnected)
                continue;
            values[count++] = {static_cast<std::uint16_t>(sample.bindingIndex), sample.x, sample.y, sample.active};
        }
        return frame.Append(source_, std::span{values}.first(count));
    }

    /** @copydoc XRInputProjection::Reset */
    Result<void> XRInputProjection::Reset() {
        if (auto revoked = source_.Reset(); revoked.HasError())
            return revoked;
        session_ = {};
        bindingRevision_ = 0;
        return Result<void>::Success();
    }
}  // namespace Horo::XR
