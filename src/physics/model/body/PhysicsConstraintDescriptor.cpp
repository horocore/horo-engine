#include "Horo/Physics/PhysicsConstraintDescriptor.h"

#include "Horo/Physics/PhysicsCapabilities.h"
#include "PhysicsConstraintParametersInternal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace Horo::Physics {
    namespace {
        /** @brief Validates a body-local anchor without resolving or retaining the body. */
        Result<void> ValidateBodyAnchor(const PhysicsBodyAnchor &anchor, const PhysicsWorldId world) {
            if (const auto owner = ValidatePhysicsHandleOwner(anchor.body, world); owner.HasError())
                return owner;
            return ValidatePhysicsPose(anchor.localFrame);
        }

        /** @brief Validates the explicit second endpoint and rejects self-constraints. */
        Result<void> ValidateSecondAnchor(const PhysicsConstraintDescriptor &descriptor, const PhysicsWorldId world) {
            const auto *body = std::get_if<PhysicsBodyAnchor>(&descriptor.second);
            if (body == nullptr)
                return ValidatePhysicsPose(std::get<PhysicsWorldAnchor>(descriptor.second).frame);
            if (const auto valid = ValidateBodyAnchor(*body, world); valid.HasError())
                return valid;
            if (body->body == descriptor.first.body)
                return Result<void>::Failure(
                    MakeError(PhysicsErrors::DescriptorInvalid, "Constraint endpoints must name distinct bodies."));
            return Result<void>::Success();
        }

        /** @brief Checks finite non-negative ordered distance limits without clamping. */
        Result<void> ValidateDistance(const PhysicsDistanceConstraint &distance) {
            if (const std::array bounds{distance.minimumMeters, distance.maximumMeters}; !std::ranges::all_of(bounds,
                                                                                                              [](const float value) {
                return std::isfinite(value);
            }) || distance.minimumMeters < 0 || distance.maximumMeters < distance.minimumMeters)
                return Result<void>::Failure(
                    MakeError(PhysicsErrors::DescriptorInvalid, "Constraint distances must be finite with 0 <= minimum <= maximum."));
            return Result<void>::Success();
        }

        /** @brief Checks the finite hinge interval supported by the canonical solver. */
        Result<void> ValidateHinge(const PhysicsHingeConstraint &hinge) {
            if (!std::isfinite(hinge.minimumRadians) || !std::isfinite(hinge.maximumRadians) ||
                hinge.minimumRadians < -std::numbers::pi_v<float> || hinge.minimumRadians > 0.0F || hinge.maximumRadians < 0.0F ||
                hinge.maximumRadians > std::numbers::pi_v<float>)
                return Result<void>::Failure(
                    MakeError(PhysicsErrors::DescriptorInvalid, "Hinge limits must be finite with -pi <= minimum <= 0 <= maximum <= pi."));
            return Result<void>::Success();
        }

        /** @brief Checks the finite slider interval supported by the canonical solver. */
        Result<void> ValidateSlider(const PhysicsSliderConstraint &slider) {
            if (!std::isfinite(slider.minimumMeters) || !std::isfinite(slider.maximumMeters) || slider.minimumMeters > 0.0F ||
                slider.maximumMeters < 0.0F)
                return Result<void>::Failure(
                    MakeError(PhysicsErrors::DescriptorInvalid, "Slider limits must be finite with minimum <= 0 <= maximum in meters."));
            return Result<void>::Success();
        }

        /** @brief Rejects angular ranges that the pinned solver would silently convert to locked or free. */
        Result<void> ValidateAngularRange(float lower, float upper, bool allowEndpoints) {
            constexpr float pi = std::numbers::pi_v<float>;
            constexpr float locked = 0.5F * (pi / 180.0F);
            constexpr float freeAngle = 179.5F * (pi / 180.0F);
            if (!std::isfinite(lower) || !std::isfinite(upper) || lower < -pi || lower > 0 || upper < 0 || upper > pi)
                return Result<void>::Failure(
                    MakeError(PhysicsErrors::DescriptorInvalid, "Angular bounds must bracket zero within [-pi, pi]."));
            if ((lower == 0 && upper == 0) || (lower == -pi && upper == pi)) {
                if (allowEndpoints)
                    return Result<void>::Success();
                return Result<void>::Failure(
                    MakeError(PhysicsErrors::DescriptorInvalid, "Use a locked or free axis for this angular range."));
            }
            if ((lower > -locked && upper < locked) || (lower < -freeAngle && upper > freeAngle))
                return Result<void>::Failure(
                    MakeError(PhysicsErrors::OperationUnsupported, "Angular limits fall within the solver's lock or free tolerance."));
            return Result<void>::Success();
        }

        /** @brief Checks swing and twist independently before native creation. */
        Result<void> ValidateCone(const PhysicsConeTwistConstraint &cone) {
            for (float angle : {cone.swingYHalfAngleRadians, cone.swingZHalfAngleRadians})
                if (auto valid = ValidateAngularRange(-angle, angle, true); valid.HasError())
                    return valid;
            return ValidateAngularRange(cone.minimumTwistRadians, cone.maximumTwistRadians, true);
        }

        /** @brief Checks explicit mobility and rejects ambiguous or inactive bounds. */
        Result<void> ValidateAxes(const std::array<PhysicsJointAxis, 3> &axes, bool angular) {
            for (const auto &axis : axes) {
                if (axis.motion == PhysicsAxisMotion::Free || axis.motion == PhysicsAxisMotion::Locked) {
                    if (axis.minimum != 0 || axis.maximum != 0)
                        return Result<void>::Failure(MakeError(PhysicsErrors::DescriptorInvalid, "Only limited joint axes accept bounds."));
                    continue;
                }
                if (axis.motion != PhysicsAxisMotion::Limited || !std::isfinite(axis.minimum) || !std::isfinite(axis.maximum) ||
                    axis.minimum > 0 || axis.maximum < 0 || axis.minimum >= axis.maximum)
                    return Result<void>::Failure(MakeError(PhysicsErrors::DescriptorInvalid,
                                                           "Expected a joint axis with a nonempty finite interval containing zero."));
                if (angular) {
                    if (auto valid = ValidateAngularRange(axis.minimum, axis.maximum, false); valid.HasError())
                        return valid;
                } else if (axis.minimum == std::numeric_limits<float>::lowest() && axis.maximum == std::numeric_limits<float>::max())
                    return Result<void>::Failure(MakeError(PhysicsErrors::DescriptorInvalid, "Use a free axis for unbounded translation."));
            }
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc Detail::ValidateCanonicalConstraintParameters */
    Result<void> Detail::ValidateCanonicalConstraintParameters(const decltype(PhysicsConstraintDescriptor::parameters) &parameters,
                                                               PhysicsJointCollisionPolicy policy) {
        if (policy != PhysicsJointCollisionPolicy::DisableBetweenBodies && policy != PhysicsJointCollisionPolicy::AllowBetweenBodies)
            return Result<void>::Failure(MakeError(PhysicsErrors::DescriptorInvalid, "Unknown joint collision policy."));
        if (const auto *distance = std::get_if<PhysicsDistanceConstraint>(&parameters))
            return ValidateDistance(*distance);
        if (const auto *hinge = std::get_if<PhysicsHingeConstraint>(&parameters))
            return ValidateHinge(*hinge);
        if (const auto *slider = std::get_if<PhysicsSliderConstraint>(&parameters))
            return ValidateSlider(*slider);
        if (const auto *cone = std::get_if<PhysicsConeTwistConstraint>(&parameters))
            return ValidateCone(*cone);
        if (const auto *joint = std::get_if<PhysicsSixDofConstraint>(&parameters)) {
            if (auto valid = ValidateAxes(joint->translationMeters, false); valid.HasError())
                return valid;
            return ValidateAxes(joint->rotationRadians, true);
        }
        return Result<void>::Success();
    }

    /** @copydoc ValidatePhysicsConstraintDescriptor */
    Result<void> ValidatePhysicsConstraintDescriptor(const PhysicsConstraintDescriptor &descriptor, const PhysicsWorldId expectedWorld) {
        if (const auto first = ValidateBodyAnchor(descriptor.first, expectedWorld); first.HasError())
            return first;
        if (const auto second = ValidateSecondAnchor(descriptor, expectedWorld); second.HasError())
            return second;
        return Detail::ValidateCanonicalConstraintParameters(descriptor.parameters, descriptor.collisionPolicy);
    }

    /** @copydoc AdmitPhysicsConstraintDescriptor */
    Result<void> AdmitPhysicsConstraintDescriptor(const PhysicsConstraintDescriptor &descriptor, const PhysicsWorldId expectedWorld,
                                                  const PhysicsCapabilities &capabilities, const std::uint64_t expectedRevision) {
        if (const auto validation = ValidatePhysicsConstraintDescriptor(descriptor, expectedWorld); validation.HasError())
            return validation;
        return RequirePhysicsCapability(capabilities, PhysicsCapability::Constraints, expectedRevision);
    }
}  // namespace Horo::Physics
