#include "Horo/XR/XRLocomotionPolicy.h"

#include "Horo/XR/XRErrors.h"
#include "XRLocomotionCutoff.h"

#include <algorithm>
#include <cmath>
#include <new>
#include <numbers>
#include <utility>

namespace Horo::XR {
    namespace {
        using Operation = std::optional<XRLocomotionOperation>;
        constexpr double NanosecondsPerSecond = 1'000'000'000.0;
        constexpr Math::Vec3 Up{0.0F, 1.0F, 0.0F};

        /** @brief Preserves typed XR diagnostics at the policy boundary. */
        template <typename T> Result<T> RejectPolicy(const ErrorCodeDescriptor &error) {
            return Result<T>::Failure(MakeError(error));
        }

        /** @brief Tests an authored finite positive bound. */
        bool Positive(float value) noexcept {
            return std::isfinite(value) && value > 0.0F;
        }

        /** @brief Checks the signed normalized action range, including zero. */
        bool UnitAxis(float value) noexcept {
            return std::abs(value) <= 1.0F;
        }

        /** @brief Checks that the current profile has finite values and distinct hysteresis thresholds. */
        bool ValidTurn(const XRSnapTurn &turn) noexcept {
            return Positive(turn.angleRadians) && turn.angleRadians <= std::numbers::pi_v<float> && Positive(turn.engage) &&
                   turn.engage <= 1.0F && turn.release >= 0.0F && turn.release < turn.engage;
        }

        /** @brief Checks authored bounds for modes that consume fresh pose samples. */
        bool ValidPhysicalProfile(float speed, float shapeLimit, std::int64_t trackingGap) noexcept {
            return Positive(speed) && Positive(shapeLimit) && trackingGap > 0;
        }

        /** @brief Checks the complete immutable preference before it can change a live policy. */
        bool ValidComfort(const XRLocomotionComfortSettings &comfort) noexcept {
            return std::isfinite(comfort.maximumVignetteOpacity) && comfort.maximumVignetteOpacity >= 0.0F &&
                   comfort.maximumVignetteOpacity <= 1.0F && std::isfinite(comfort.artificialSpeedCapMetersPerSecond) &&
                   comfort.artificialSpeedCapMetersPerSecond >= 0.0F && std::isfinite(comfort.snapTurnAngleRadians) &&
                   comfort.snapTurnAngleRadians >= 0.0F && comfort.snapTurnAngleRadians <= std::numbers::pi_v<float>;
        }

        /** @brief Applies finite overrides once to the validated profile copy. */
        void ApplyComfortBounds(XRLocomotionProfile &profile) {
            if (profile.turn && profile.comfort.snapTurnAngleRadians > 0.0F)
                profile.turn->angleRadians = profile.comfort.snapTurnAngleRadians;
            const auto cap = profile.comfort.artificialSpeedCapMetersPerSecond;
            if (cap == 0.0F)
                return;
            if (auto *move = std::get_if<XRSmoothMove>(&profile.translation))
                move->maximumSpeed = std::min(move->maximumSpeed, cap);
            if (auto *move = std::get_if<XRArmSwingMove>(&profile.translation))
                move->maximumSpeed = std::min(move->maximumSpeed, cap);
        }

        /** @brief Admits profile settings before replacing previous valid state. */
        bool ValidProfile(const XRLocomotionProfile &profile) {
            if (!ValidComfort(profile.comfort))
                return false;
            if (profile.turn && !ValidTurn(*profile.turn))
                return false;
            if (const auto *move = std::get_if<XRSmoothMove>(&profile.translation))
                return Positive(move->maximumSpeed) && move->deadZone >= 0.0F && move->deadZone < 1.0F;
            if (const auto *move = std::get_if<XRArmSwingMove>(&profile.translation))
                return ValidPhysicalProfile(move->maximumSpeed, move->gain, profile.maximumTrackingGapNanoseconds);
            if (const auto *move = std::get_if<XRRoomScaleMove>(&profile.translation))
                return ValidPhysicalProfile(move->maximumSpeed, move->maximumSampleDistance, profile.maximumTrackingGapNanoseconds);
            return !profile.translation.valueless_by_exception();
        }

        /** @brief Fences optional pose source identities against the current tracking session. */
        bool ValidPoseSources(const XRLocomotionSample &sample) noexcept {
            const auto current = [&](const XRDeviceId &device) {
                return device.IsValid() && device.session == sample.scope.tracking.session;
            };
            if (const auto &head = sample.headSource; head && (!sample.head || !current(*head)))
                return false;
            const auto &hands = sample.handSources;
            if (!hands)
                return true;
            const auto &[left, right] = *hands;
            // A replacement generation of one device cannot supply the other hand at the same cutoff.
            return sample.leftHand && sample.rightHand && current(left) && current(right) && left.slot.index != right.slot.index;
        }

        /** @brief A button can remain active without a pose, but never on a disconnected or replaced source. */
        Result<void> ValidateActionSource(const std::optional<XRDeviceId> &source, bool actionAvailable,
                                          const XRTrackingSnapshot &tracking) {
            if (!source)
                return Result<void>::Success();
            if (!actionAvailable || !source->IsValid() || source->session != tracking.Session())
                return RejectPolicy<void>(XRErrors::OperationInvalid);
            const auto devices = tracking.Devices();
            const auto device = std::ranges::find(devices, *source, &XRTrackedDeviceRecord::id);
            if (device == devices.end())
                return RejectPolicy<void>(XRErrors::IdentityStale);
            if (device->state == XRTrackedDeviceState::Disconnected)
                return RejectPolicy<void>(XRErrors::OperationUnavailable);
            return Result<void>::Success();
        }

        /** @brief Checks committed action values and provided calibrated pose coordinates. */
        bool ValidSample(const XRLocomotionSample &sample) noexcept {
            const auto finite = [](const std::optional<Math::Vec3> &position) {
                return !position || Math::IsFinite(*position);
            };
            const auto validYaw = [](float yaw) {
                return std::abs(yaw) <= std::numbers::pi_v<float>;
            };
            return sample.fixedStepNanoseconds > 0 && UnitAxis(sample.move.x) && UnitAxis(sample.move.y) &&
                   UnitAxis(sample.turn.value_or(0.0F)) && validYaw(sample.gameplayYawRadians) &&
                   validYaw(sample.trackingYawRadians.value_or(0.0F)) && validYaw(sample.trackingToGameplayYawRadians.value_or(0.0F)) &&
                   finite(sample.head) && finite(sample.leftHand) && finite(sample.rightHand) && ValidPoseSources(sample);
        }

        /** @brief Turns off policy emission on focus, visibility or tracking loss. */
        bool Available(const XRTrackingSnapshot &tracking) noexcept {
            return tracking.Focus() == XRTrackingFocusState::Focused && tracking.Visibility() == XRTrackingVisibilityState::Visible &&
                   tracking.State() == XRTrackingState::Active;
        }

        /** @brief Tests whether two observations describe the same calibrated spatial and action binding. */
        bool SameReference(const XRInteractionCutoff &left, const XRInteractionCutoff &right) noexcept {
            return left.session == right.session && left.origin == right.origin && left.bindingRevision == right.bindingRevision;
        }

        /** @brief Preserves the authored speed bound after rounding a float direction. */
        Math::Vec3 BoundVelocity(Math::Vec3 velocity, float limit) noexcept {
            const double length = std::hypot(static_cast<double>(velocity.x), static_cast<double>(velocity.z));
            if (length <= limit)
                return velocity;
            return velocity * static_cast<float>(std::nextafter(limit, 0.0F) / length);
        }

        /** @brief Projects a radial, rescaled stick magnitude onto gameplay heading. */
        Math::Vec3 SmoothVelocity(const XRSmoothMove &policy, Math::Vec2 move, Math::Quaternion heading) noexcept {
            const float magnitude = Math::Length(move);
            if (magnitude <= policy.deadZone)
                return {};
            const float scale = (std::min(magnitude, 1.0F) - policy.deadZone) / (1.0F - policy.deadZone);
            const auto direction = heading.Rotate({move.x / magnitude, 0.0F, -move.y / magnitude});
            return BoundVelocity(direction * (scale * policy.maximumSpeed), policy.maximumSpeed);
        }

        /** @brief Projects one calibrated hand displacement at double precision without a float subtraction overflow. */
        double ForeAft(Math::Vec3 previous, Math::Vec3 current, Math::Vec3 forward) noexcept {
            const double x = static_cast<double>(current.x) - previous.x;
            const double z = static_cast<double>(current.z) - previous.z;
            return x * forward.x + z * forward.z;
        }

        /** @brief Pairs opposite arm movement and bounds its forward speed. */
        Math::Vec3 SwingVelocity(const XRArmSwingMove &policy, Math::Vec3 forward, double left, double right,
                                 std::int64_t elapsed) noexcept {
            if ((left > 0.0) == (right > 0.0))
                return {};
            const double paired = std::min(std::abs(left), std::abs(right));
            const double speed = paired * NanosecondsPerSecond / static_cast<double>(elapsed) * policy.gain;
            return BoundVelocity(forward * static_cast<float>(std::min(speed, static_cast<double>(policy.maximumSpeed))),
                                 policy.maximumSpeed);
        }

        /** @brief Converts one horizontal tracking-space delta into bounded velocity for the destination fixed tick. */
        Math::Vec3 RoomVelocity(const XRRoomScaleMove &policy, Math::Vec3 previous, Math::Vec3 current, std::int64_t tick) noexcept {
            const double x = static_cast<double>(current.x) - previous.x;
            const double z = static_cast<double>(current.z) - previous.z;
            const double distance = std::hypot(x, z);
            if (distance == 0.0 || distance > policy.maximumSampleDistance)
                return {};
            const double speed =
                std::min(distance * NanosecondsPerSecond / static_cast<double>(tick), static_cast<double>(policy.maximumSpeed));
            return BoundVelocity({static_cast<float>(x / distance * speed), 0.0F, static_cast<float>(z / distance * speed)},
                                 policy.maximumSpeed);
        }

        /** @brief Produces one absolute heading on an engage crossing after observed release. */
        std::optional<Math::Quaternion> SnapHeading(const std::optional<XRSnapTurn> &turn, std::optional<float> action, float heading,
                                                    bool &armed) noexcept {
            if (!turn || !action) {
                armed = false;
                return {};
            }
            if (std::abs(*action) <= turn->release)
                armed = true;
            if (std::abs(*action) < turn->engage || !std::exchange(armed, false))
                return {};
            return Math::Quaternion::FromAxisAngle(Up, heading + std::copysign(turn->angleRadians, *action));
        }

        /** @brief Applies the neutral transition without accepting a held action as a new edge. */
        Operation NeutralOperation() {
            return XRLocomotionMotion{.velocityMetersPerSecond = Math::Vec3{}};
        }

        /** @brief Checks that the gameplay query did not return a foreign spatial epoch or malformed placement. */
        bool ValidDestination(const XRLocomotionTeleport &target, const XRInteractionCutoff &cutoff) noexcept {
            const auto &space = target.space;
            const Math::Vec4 heading{target.heading.x, target.heading.y, target.heading.z, target.heading.w};
            return target.destinationRevision != 0 && space.kind == XRSpaceKind::World && LocomotionInternal::MatchesSpace(space, cutoff) &&
                   Math::IsFinite(target.position) && std::abs(Math::LengthSquared(heading) - 1.0F) <= 0.001F;
        }
    }  // namespace

    XRLocomotionPolicy::XRLocomotionPolicy(XRLocomotionProfile profile, XRSessionId session, Input::PlayerId player,
                                           std::uint64_t assignmentRevision, std::weak_ptr<const IXRLocomotionDestinationOwner> destination)
        : profile_(std::move(profile)), session_(session), player_(player), assignmentRevision_(assignmentRevision),
          destination_(std::move(destination)) {}

    /** @copydoc XRLocomotionPolicy::Create */
    Result<XRLocomotionPolicy> XRLocomotionPolicy::Create(XRLocomotionProfile profile, XRSessionId session, Input::PlayerId player,
                                                          std::uint64_t assignmentRevision,
                                                          std::weak_ptr<const IXRLocomotionDestinationOwner> destination) {
        if (!session.IsValid() || assignmentRevision == 0 || !ValidProfile(profile))
            return RejectPolicy<XRLocomotionPolicy>(XRErrors::OperationInvalid);
        ApplyComfortBounds(profile);
        return Result<XRLocomotionPolicy>::Success({std::move(profile), session, player, assignmentRevision, std::move(destination)});
    }

    /** @copydoc XRLocomotionPolicy::SetProfile */
    Result<void> XRLocomotionPolicy::SetProfile(XRLocomotionProfile profile) {
        if (stopped_ || evaluating_)
            return RejectPolicy<void>(XRErrors::OperationUnavailable);
        if (!ValidProfile(profile))
            return RejectPolicy<void>(XRErrors::OperationInvalid);
        ApplyComfortBounds(profile);
        profile_ = std::move(profile);
        history_ = {};
        return Result<void>::Success();
    }

    /** @brief Resolves at most one teleport edge through the installed owner. */
    Result<std::optional<XRLocomotionTeleport>> XRLocomotionPolicy::SelectTeleport(const XRLocomotionSample &sample, History &next) const {
        using Destination = std::optional<XRLocomotionTeleport>;
        const bool explicitTeleport = std::holds_alternative<XRTeleportMove>(profile_.translation);
        const bool useTeleport = explicitTeleport || (profile_.comfort.reducedMotion && profile_.comfort.teleportWhenReduced);
        if (!useTeleport)
            return Result<Destination>::Success({});
        if (!sample.teleportPressed) {
            next.teleportArmed = false;
            return Result<Destination>::Success({});
        }
        if (!*sample.teleportPressed) {
            next.teleportArmed = true;
            return Result<Destination>::Success({});
        }
        if (!std::exchange(next.teleportArmed, false))
            return Result<Destination>::Success({});
        const auto owner = destination_.lock();
        if (!owner)
            return explicitTeleport ? RejectPolicy<Destination>(XRErrors::OperationUnsupported) : Result<Destination>::Success({});
        auto result = owner->Resolve(sample);
        if (result.HasError()) {
            const auto code = result.ErrorValue().code.Value();
            if (!explicitTeleport &&
                (code == XRErrors::OperationUnavailable.code.Value() || code == XRErrors::OperationUnsupported.code.Value()))
                return Result<Destination>::Success({});
            return result;
        }
        if (result.Value() && !ValidDestination(*result.Value(), sample.scope.tracking))
            return RejectPolicy<Destination>(XRErrors::CoordinateSpaceIncompatible);
        return result;
    }

    /** @brief Resolves the selected translation and combines it with the current turn edge. */
    Result<Operation> XRLocomotionPolicy::Select(const XRLocomotionSample &sample, History &next) const {
        const auto elapsed = sample.scope.tracking.sampledAt.Nanoseconds() - lastCutoff_.sampledAt.Nanoseconds();
        auto destination = SelectTeleport(sample, next);
        if (destination.HasError())
            return Result<Operation>::Failure(destination.ErrorValue());
        if (destination.Value()) {
            if (const auto &turn = profile_.turn; turn && sample.turn) {
                const float action = std::abs(*sample.turn);
                next.snapArmed = action <= turn->release || (next.snapArmed && action < turn->engage);
            } else
                next.snapArmed = false;
            return Result<Operation>::Success(*std::move(destination).Value());
        }
        const auto turn = SnapHeading(profile_.turn, sample.turn, sample.gameplayYawRadians, next.snapArmed);
        const auto velocity = Velocity(sample, next, elapsed);
        if (!velocity && !turn)
            return Result<Operation>::Success({});
        return Result<Operation>::Success(XRLocomotionMotion{velocity, turn});
    }

    /** @brief Selects one horizontal translation policy without accumulating an input backlog. */
    std::optional<Math::Vec3> XRLocomotionPolicy::Velocity(const XRLocomotionSample &sample, const History &previous,
                                                           std::int64_t elapsed) const noexcept {
        if (const auto *policy = std::get_if<XRSmoothMove>(&profile_.translation)) {
            if (profile_.comfort.reducedMotion)
                return {};
            const auto heading = Math::Quaternion::FromAxisAngle(Up, sample.gameplayYawRadians);
            return SmoothVelocity(*policy, sample.move, heading);
        }
        const bool fresh = elapsed > 0 && elapsed <= profile_.maximumTrackingGapNanoseconds;
        if (const auto *policy = std::get_if<XRRoomScaleMove>(&profile_.translation)) {
            if (!fresh || !previous.head || !sample.head || previous.headSource != sample.headSource)
                return Math::Vec3{};
            const auto physical = RoomVelocity(*policy, *previous.head, *sample.head, sample.fixedStepNanoseconds);
            if (const auto yaw = sample.trackingToGameplayYawRadians)
                return BoundVelocity(Math::Quaternion::FromAxisAngle(Up, *yaw).Rotate(physical), policy->maximumSpeed);
            return physical;
        }
        if (const auto *policy = std::get_if<XRArmSwingMove>(&profile_.translation); policy && !profile_.comfort.reducedMotion)
            return fresh ? ArmVelocity(*policy, sample, previous, elapsed) : Math::Vec3{};
        return {};
    }

    /** @brief Requires tracked positions from both hands before deriving paired movement. */
    Math::Vec3 XRLocomotionPolicy::ArmVelocity(const XRArmSwingMove &policy, const XRLocomotionSample &sample, const History &previous,
                                               std::int64_t elapsed) noexcept {
        if (!previous.leftHand || !previous.rightHand || !sample.leftHand || !sample.rightHand ||
            previous.handSources != sample.handSources)
            return {};
        constexpr Math::Vec3 forwardAxis{0.0F, 0.0F, -1.0F};
        const auto forward = Math::Quaternion::FromAxisAngle(Up, sample.gameplayYawRadians).Rotate(forwardAxis);
        const auto trackingForward =
            Math::Quaternion::FromAxisAngle(Up, sample.trackingYawRadians.value_or(sample.gameplayYawRadians)).Rotate(forwardAxis);
        return SwingVelocity(policy, forward, ForeAft(*previous.leftHand, *sample.leftHand, trackingForward),
                             ForeAft(*previous.rightHand, *sample.rightHand, trackingForward), elapsed);
    }

    /** @brief Fences owner lifecycle, player assignment and the current host publication. */
    Result<void> XRLocomotionPolicy::ValidateScope(const XRLocomotionScope &scope, const XRInteractionCutoff &current) const {
        if (stopped_ || evaluating_)
            return RejectPolicy<void>(XRErrors::OperationUnavailable);
        if (scope.player != player_ || scope.assignmentRevision != assignmentRevision_)
            return RejectPolicy<void>(XRErrors::IdentityStale);
        if (current.session != session_ || !LocomotionInternal::CurrentOrNewer(current, latestCutoff_))
            return RejectPolicy<void>(XRErrors::TrackingSnapshotStale);
        return Result<void>::Success();
    }

    /** @brief Keeps tentative state private and contains foreign callback failures. */
    Result<Operation> XRLocomotionPolicy::ResolveOperation(const XRLocomotionSample &sample, History &next) {
        if (next.turnSource != sample.turnSource) {
            next.turnSource = sample.turnSource;
            next.snapArmed = false;
        }
        if (next.teleportSource != sample.teleportSource) {
            next.teleportSource = sample.teleportSource;
            next.teleportArmed = false;
        }
        if (next.neutralRequired) {
            next.snapArmed = profile_.turn && sample.turn && std::abs(*sample.turn) <= profile_.turn->release;
            next.teleportArmed = sample.teleportPressed == false;
            return Result<Operation>::Success(NeutralOperation());
        }
        evaluating_ = true;
        try {
            auto operation = Select(sample, next);
            evaluating_ = false;
            return operation;
        } catch (const std::bad_alloc &) {
            evaluating_ = false;
            return RejectPolicy<Operation>(XRErrors::CapacityExceeded);
        } catch (...) {
            // Foreign query owners may throw a non-standard exception.
            evaluating_ = false;
            return RejectPolicy<Operation>(XRErrors::OperationUnavailable);
        }
    }

    /** @brief Updates pose baselines only at a fresh time and withdraws them immediately on source loss or replacement. */
    void XRLocomotionPolicy::Commit(const XRLocomotionSample &sample, History &next) {
        const bool refreshPose = next.neutralRequired || sample.scope.tracking.sampledAt != lastCutoff_.sampledAt;
        if (refreshPose) {
            next.head = sample.head;
            next.headSource = sample.headSource;
        } else if (!sample.head || next.headSource != sample.headSource) {
            next.head.reset();
        }
        if (refreshPose) {
            next.leftHand = sample.leftHand;
            next.rightHand = sample.rightHand;
            next.handSources = sample.handSources;
        } else if (!sample.leftHand || !sample.rightHand || next.handSources != sample.handSources) {
            next.leftHand.reset();
            next.rightHand.reset();
        }
        next.neutralRequired = false;
        history_ = std::move(next);
        RecordAcceptedSample(sample);
    }

    /** @copydoc XRLocomotionPolicy::RecordAcceptedSample */
    void XRLocomotionPolicy::RecordAcceptedSample(const XRLocomotionSample &sample) noexcept {
        lastCutoff_ = sample.scope.tracking;
        tick_ = sample.tick;
        sequence_ = sample.sequence;
    }

    /** @copydoc XRLocomotionPolicy::Evaluate */
    Result<std::optional<XRLocomotionIntent>> XRLocomotionPolicy::Evaluate(const XRLocomotionSample &sample,
                                                                           const XRTrackingSnapshot &tracking) {
        using Intent = Result<std::optional<XRLocomotionIntent>>;
        auto frame = EvaluateFrame(sample, tracking);
        if (frame.HasError())
            return Intent::Failure(frame.ErrorValue());
        return Intent::Success(std::move(frame).Value().intent);
    }

    float XRLocomotionPolicy::VignetteOpacity(const XRLocomotionOperation &operation) const noexcept {
        const auto &comfort = profile_.comfort;
        const auto *motion = std::get_if<XRLocomotionMotion>(&operation);
        if (comfort.reducedMotion || comfort.maximumVignetteOpacity == 0.0F || !motion || !motion->velocityMetersPerSecond)
            return 0.0F;
        float maximumSpeed{};
        if (const auto *smooth = std::get_if<XRSmoothMove>(&profile_.translation))
            maximumSpeed = smooth->maximumSpeed;
        else if (const auto *swing = std::get_if<XRArmSwingMove>(&profile_.translation))
            maximumSpeed = swing->maximumSpeed;
        if (maximumSpeed == 0.0F)
            return 0.0F;
        const auto &velocity = *motion->velocityMetersPerSecond;
        const double magnitude = std::hypot(static_cast<double>(velocity.x), static_cast<double>(velocity.z));
        return comfort.maximumVignetteOpacity * static_cast<float>(std::min(magnitude / maximumSpeed, 1.0));
    }

    /** @copydoc XRLocomotionPolicy::EvaluateFrame */
    Result<XRLocomotionFrame> XRLocomotionPolicy::EvaluateFrame(const XRLocomotionSample &sample, const XRTrackingSnapshot &tracking) {
        using Frame = Result<XRLocomotionFrame>;
        // Keep the accepted Input sample stable across the call to the destination owner.
        const auto admitted = sample;
        const auto current = DescribeXRInteractionCutoff(tracking);
        if (auto valid = ValidateScope(admitted.scope, current); valid.HasError())
            return Frame::Failure(valid.ErrorValue());
        // A delayed action cannot keep an older publication or pre-loss movement history alive.
        latestCutoff_ = current;
        const bool available = Available(tracking);
        if (!available)
            history_ = {};
        if (admitted.tick <= tick_ || admitted.sequence <= sequence_)
            return RejectPolicy<XRLocomotionFrame>(XRErrors::IdentityStale);
        if (admitted.scope.tracking != current)
            return RejectPolicy<XRLocomotionFrame>(XRErrors::TrackingSnapshotStale);
        if (!available) {
            RecordAcceptedSample(admitted);
            return Frame::Success({});
        }
        if (!ValidSample(admitted))
            return RejectPolicy<XRLocomotionFrame>(XRErrors::OperationInvalid);
        if (auto turn = ValidateActionSource(admitted.turnSource, admitted.turn.has_value(), tracking); turn.HasError())
            return Frame::Failure(turn.ErrorValue());
        if (auto teleport = ValidateActionSource(admitted.teleportSource, admitted.teleportPressed.has_value(), tracking);
            teleport.HasError())
            return Frame::Failure(teleport.ErrorValue());
        auto next = SameReference(lastCutoff_, admitted.scope.tracking) ? history_ : History{};
        auto operation = ResolveOperation(admitted, next);
        if (stopped_)
            return RejectPolicy<XRLocomotionFrame>(XRErrors::OperationUnavailable);
        if (operation.HasError())
            return Frame::Failure(operation.ErrorValue());
        Commit(admitted, next);
        if (operation.Value()) {
            const auto opacity = VignetteOpacity(*operation.Value());
            return Frame::Success(
                {XRLocomotionIntent{admitted.scope, admitted.tick, admitted.sequence, *std::move(operation).Value()}, opacity});
        }
        return Frame::Success({});
    }

    /** @copydoc XRLocomotionPolicy::Shutdown */
    void XRLocomotionPolicy::Shutdown() noexcept {
        history_ = {};
        stopped_ = true;
        destination_.reset();
    }
}  // namespace Horo::XR
