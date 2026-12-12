#include "Horo/Physics/PhysicsCapabilities.h"
#include "Horo/Physics/PhysicsConstraintDescriptor.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <type_traits>

namespace Horo::Physics {
    namespace {
        /** @brief Creates a valid structural request without registering or allocating a world/body. */
        PhysicsConstraintDescriptor MakeConstraint() {
            PhysicsConstraintDescriptor descriptor;
            descriptor.first.body = {PhysicsWorldId::Create(31).Value(), {0, 1}};
            return descriptor;
        }

        /** @brief Creates coherent available constraint capability evidence for admission tests. */
        PhysicsCapabilities MakeCapabilities() {
            PhysicsCapabilities capabilities;
            capabilities.revision = 7;
            capabilities.availability = PhysicsAvailability::Available;
            capabilities.features.fill(PhysicsCapabilitySupport::Unsupported);
            capabilities.features[static_cast<std::size_t>(PhysicsCapability::Constraints)] = PhysicsCapabilitySupport::Available;
            return capabilities;
        }

        /** @brief Checks a structural rejection retains the expected stable error identity. */
        void RequireConstraintError(const PhysicsConstraintDescriptor &descriptor, const PhysicsWorldId world,
                                    const ErrorCodeDescriptor &error) {
            const auto result = ValidatePhysicsConstraintDescriptor(descriptor, world);
            REQUIRE(result.HasError());
            REQUIRE(result.ErrorValue().code.Value() == error.code.Value());
        }

        TEST_CASE("Multi-axis joint descriptors reject ambiguous, nonfinite and unrepresentable ranges",
                  "[physics][constraint][multi-axis]") {
            auto joint = MakeConstraint();
            const auto world = joint.first.body.world;
            constexpr float pi = std::numbers::pi_v<float>;
            constexpr float nan = std::numeric_limits<float>::quiet_NaN();
            joint.parameters = PhysicsConeTwistConstraint{0, pi, -pi, pi};
            REQUIRE(ValidatePhysicsConstraintDescriptor(joint, world).HasValue());
            for (const auto &bad : {PhysicsConeTwistConstraint{-0.1F}, PhysicsConeTwistConstraint{0, nan},
                                    PhysicsConeTwistConstraint{0, pi + 0.1F}, PhysicsConeTwistConstraint{0, 0, 0.2F, 0.3F}}) {
                joint.parameters = bad;
                RequireConstraintError(joint, world, PhysicsErrors::DescriptorInvalid);
            }
            joint.parameters = PhysicsConeTwistConstraint{0.001F};
            RequireConstraintError(joint, world, PhysicsErrors::OperationUnsupported);
            PhysicsSixDofConstraint axes;
            axes.translationMeters[1] = {PhysicsAxisMotion::Free};
            axes.rotationRadians[2] = {PhysicsAxisMotion::Limited, -0.5F, 0.25F};
            joint.parameters = axes;
            REQUIRE(ValidatePhysicsConstraintDescriptor(joint, world).HasValue());
            for (const auto &bad :
                 {PhysicsJointAxis{static_cast<PhysicsAxisMotion>(255)}, PhysicsJointAxis{PhysicsAxisMotion::Free, -1, 0},
                  PhysicsJointAxis{PhysicsAxisMotion::Locked, 0, nan}, PhysicsJointAxis{PhysicsAxisMotion::Limited},
                  PhysicsJointAxis{PhysicsAxisMotion::Limited, 0.1F, 0.3F}, PhysicsJointAxis{PhysicsAxisMotion::Limited, -pi, pi},
                  PhysicsJointAxis{PhysicsAxisMotion::Limited, -pi - 0.1F, 0}}) {
                axes.rotationRadians[2] = bad;
                joint.parameters = axes;
                RequireConstraintError(joint, world, PhysicsErrors::DescriptorInvalid);
            }
            axes.rotationRadians[2] = {PhysicsAxisMotion::Limited, -3.14F, 3.14F};
            joint.parameters = axes;
            RequireConstraintError(joint, world, PhysicsErrors::OperationUnsupported);
        }

        TEST_CASE("Physics constraints admit explicit body and world anchor alternatives", "[physics][constraint]") {
            auto descriptor = MakeConstraint();
            const auto world = descriptor.first.body.world;
            REQUIRE(ValidatePhysicsConstraintDescriptor(descriptor, world).HasValue());
            descriptor.first.localFrame.translation = {1, 2, 3};
            descriptor.second = PhysicsWorldAnchor{{{4, 5, 6}, {0, 0, 0, -1}}};
            REQUIRE(ValidatePhysicsConstraintDescriptor(descriptor, world).HasValue());
            REQUIRE(std::get<PhysicsWorldAnchor>(descriptor.second).frame.rotation.w == -1);
            descriptor.second = PhysicsBodyAnchor{{world, {1, 1}}, {}};
            REQUIRE(ValidatePhysicsConstraintDescriptor(descriptor, world).HasValue());
            descriptor.parameters = PhysicsDistanceConstraint{0.25F, 2.0F};
            REQUIRE(ValidatePhysicsConstraintDescriptor(descriptor, world).HasValue());
            static_assert(std::is_nothrow_copy_assignable_v<PhysicsConstraintDescriptor>);
            static_assert(std::is_nothrow_move_assignable_v<PhysicsConstraintDescriptor>);
        }

        TEST_CASE("Physics constraints reject unbound foreign and self endpoints", "[physics][constraint]") {
            auto descriptor = MakeConstraint();
            const auto world = descriptor.first.body.world;
            const auto foreign = PhysicsWorldId::Create(32).Value();
            RequireConstraintError(descriptor, {}, PhysicsErrors::WorldInvalid);
            RequireConstraintError({}, world, PhysicsErrors::HandleMalformed);
            RequireConstraintError(descriptor, foreign, PhysicsErrors::HandleWorldMismatch);
            descriptor.second = PhysicsBodyAnchor{};
            RequireConstraintError(descriptor, world, PhysicsErrors::HandleMalformed);
            descriptor.second = PhysicsBodyAnchor{{foreign, {1, 1}}, {}};
            RequireConstraintError(descriptor, world, PhysicsErrors::HandleWorldMismatch);
            descriptor.second = descriptor.first;
            RequireConstraintError(descriptor, world, PhysicsErrors::DescriptorInvalid);
        }

        TEST_CASE("Physics constraints preserve distinct generations for later registry resolution", "[physics][constraint]") {
            auto descriptor = MakeConstraint();
            const auto world = descriptor.first.body.world;
            descriptor.second = PhysicsBodyAnchor{{world, {0, 2}}, {}};
            REQUIRE(ValidatePhysicsConstraintDescriptor(descriptor, world).HasValue());
            // Structural validation cannot determine which same-index generation is resident.
            REQUIRE(std::get<PhysicsBodyAnchor>(descriptor.second).body.slot.generation == 2);
        }

        TEST_CASE("Physics constraints validate every endpoint frame without repairing rotations", "[physics][constraint]") {
            const PhysicsPose invalid{{}, {0, 0, 0, 2}};
            auto descriptor = MakeConstraint();
            const auto world = descriptor.first.body.world;
            descriptor.first.localFrame = invalid;
            RequireConstraintError(descriptor, world, PhysicsErrors::DescriptorInvalid);
            REQUIRE(descriptor.first.localFrame == invalid);
            descriptor.first.localFrame = {};
            descriptor.second = PhysicsWorldAnchor{invalid};
            RequireConstraintError(descriptor, world, PhysicsErrors::DescriptorInvalid);
            descriptor.second = PhysicsBodyAnchor{{world, {1, 1}}, invalid};
            RequireConstraintError(descriptor, world, PhysicsErrors::DescriptorInvalid);
        }

        TEST_CASE("Physics distance intervals reject non-finite negative and inverted bounds", "[physics][constraint]") {
            const auto nan = std::numeric_limits<float>::quiet_NaN();
            const auto infinity = std::numeric_limits<float>::infinity();
            const std::array<PhysicsDistanceConstraint, 6> invalid{
                {{nan, 1}, {0, nan}, {infinity, infinity}, {0, infinity}, {-1, 1}, {2, 1}}};
            auto descriptor = MakeConstraint();
            for (const auto distance : invalid) {
                descriptor.parameters = distance;
                RequireConstraintError(descriptor, descriptor.first.body.world, PhysicsErrors::DescriptorInvalid);
            }
        }

        TEST_CASE("Physics distance intervals preserve zero equal and finite extreme representation", "[physics][constraint]") {
            auto descriptor = MakeConstraint();
            for (const float distance : {0.0F, 1.0F, std::numeric_limits<float>::max()}) {
                descriptor.parameters = PhysicsDistanceConstraint{distance, distance};
                REQUIRE(ValidatePhysicsConstraintDescriptor(descriptor, descriptor.first.body.world).HasValue());
                REQUIRE(std::get<PhysicsDistanceConstraint>(descriptor.parameters).maximumMeters == distance);
            }
        }

        TEST_CASE("Physics hinge and slider limits respect signed axis zero and solver bounds", "[physics][constraint]") {
            auto descriptor = MakeConstraint();
            const auto world = descriptor.first.body.world;
            descriptor.parameters = PhysicsHingeConstraint{};
            REQUIRE(ValidatePhysicsConstraintDescriptor(descriptor, world).HasValue());
            descriptor.parameters = PhysicsHingeConstraint{-0.5F, 0.75F};
            REQUIRE(ValidatePhysicsConstraintDescriptor(descriptor, world).HasValue());
            for (const auto hinge :
                 {PhysicsHingeConstraint{0.1F, 1.0F}, PhysicsHingeConstraint{-1.0F, -0.1F}, PhysicsHingeConstraint{-4.0F, 1.0F},
                  PhysicsHingeConstraint{-1.0F, std::numeric_limits<float>::infinity()},
                  PhysicsHingeConstraint{std::numeric_limits<float>::quiet_NaN(), 1.0F}}) {
                descriptor.parameters = hinge;
                RequireConstraintError(descriptor, world, PhysicsErrors::DescriptorInvalid);
            }
            descriptor.parameters = PhysicsSliderConstraint{};
            REQUIRE(ValidatePhysicsConstraintDescriptor(descriptor, world).HasValue());
            descriptor.parameters = PhysicsSliderConstraint{-2.0F, 3.0F};
            REQUIRE(ValidatePhysicsConstraintDescriptor(descriptor, world).HasValue());
            for (const auto slider : {PhysicsSliderConstraint{0.1F, 3.0F}, PhysicsSliderConstraint{-3.0F, -0.1F},
                                      PhysicsSliderConstraint{-1.0F, std::numeric_limits<float>::infinity()},
                                      PhysicsSliderConstraint{std::numeric_limits<float>::quiet_NaN(), 1.0F}}) {
                descriptor.parameters = slider;
                RequireConstraintError(descriptor, world, PhysicsErrors::DescriptorInvalid);
            }
        }

        TEST_CASE("Physics joint collision policy is explicit and rejects unknown values", "[physics][constraint]") {
            auto descriptor = MakeConstraint();
            descriptor.second = PhysicsBodyAnchor{{descriptor.first.body.world, {1, 1}}, {}};
            REQUIRE(descriptor.collisionPolicy == PhysicsJointCollisionPolicy::DisableBetweenBodies);
            descriptor.collisionPolicy = PhysicsJointCollisionPolicy::AllowBetweenBodies;
            REQUIRE(ValidatePhysicsConstraintDescriptor(descriptor, descriptor.first.body.world).HasValue());
            descriptor.collisionPolicy = static_cast<PhysicsJointCollisionPolicy>(255);
            RequireConstraintError(descriptor, descriptor.first.body.world, PhysicsErrors::DescriptorInvalid);
        }

        TEST_CASE("Constraint admission preserves validation precedence and explicit capability states",
                  "[physics][constraint][capability]") {
            auto descriptor = MakeConstraint();
            const auto world = descriptor.first.body.world;
            auto capabilities = MakeCapabilities();
            REQUIRE(AdmitPhysicsConstraintDescriptor(descriptor, world, capabilities, capabilities.revision).HasValue());

            descriptor.first = {};
            RequireConstraintError(descriptor, world, PhysicsErrors::HandleMalformed);
            REQUIRE(AdmitPhysicsConstraintDescriptor(descriptor, world, capabilities, capabilities.revision).ErrorValue().code.Value() ==
                    PhysicsErrors::HandleMalformed.code.Value());

            descriptor = MakeConstraint();
            REQUIRE(
                AdmitPhysicsConstraintDescriptor(descriptor, world, capabilities, capabilities.revision + 1).ErrorValue().code.Value() ==
                PhysicsErrors::CapabilityStale.code.Value());
            capabilities.features[static_cast<std::size_t>(PhysicsCapability::Constraints)] = PhysicsCapabilitySupport::Unsupported;
            REQUIRE(AdmitPhysicsConstraintDescriptor(descriptor, world, capabilities, capabilities.revision).ErrorValue().code.Value() ==
                    PhysicsErrors::OperationUnsupported.code.Value());
            capabilities.features[static_cast<std::size_t>(PhysicsCapability::Constraints)] = PhysicsCapabilitySupport::Unavailable;
            REQUIRE(AdmitPhysicsConstraintDescriptor(descriptor, world, capabilities, capabilities.revision).ErrorValue().code.Value() ==
                    PhysicsErrors::CapabilityUnavailable.code.Value());
        }
    }  // namespace
}  // namespace Horo::Physics
