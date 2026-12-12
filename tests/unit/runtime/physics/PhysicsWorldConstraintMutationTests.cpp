#include "Horo/Physics/PhysicsWorld.h"
#include "PhysicsTestUtils.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>

namespace Horo::Physics {
#if HORO_TEST_PHYSICS_NATIVE
    TEST_CASE("Joint limits use current body-local frames after simulation", "[physics][native][constraint]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8820).Value()).HasValue());
        PhysicsBodyDescriptor body;
        body.shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        const auto stationary = world->CreateSceneBody({body}).Value();
        body.motion = PhysicsMotionType::Dynamic;
        body.mass = PhysicsMass{1.0F};
        body.linearVelocity = {3.0F, 0.0F, 0.0F};
        body.angularVelocity = {0.0F, 3.0F, 0.0F};
        const auto moving = world->CreateSceneBody({body}).Value();
        REQUIRE(world->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());
        const auto pose = world->ReadSceneBodyReconciliation(moving).Value().state.pose;
        REQUIRE(pose.translation.x > 0.01F);
        REQUIRE(pose.rotation.y > 0.01F);
        const PhysicsPose local{{0.0F, 0.0F, 0.5F}, {}};
        const PhysicsPose aligned{pose.translation + pose.rotation.Rotate(local.translation), pose.rotation};
        PhysicsConstraintDescriptor joint;
        joint.first = {moving, local};
        joint.second = PhysicsWorldAnchor{aligned};
        joint.parameters = PhysicsSliderConstraint{-0.001F, 0.001F};

        SECTION("A world anchor at the current position starts at the slider origin") {
            const auto slider = world->CreateSceneConstraint(joint).Value();
            CHECK(std::abs(world->ReadSceneJointState(slider).Value().coordinate) < 1.0e-5F);
        }
        SECTION("A prepared slider also resolves a moving second endpoint") {
            joint.first = {stationary, aligned};
            joint.second = PhysicsBodyAnchor{moving, local};
            auto group = world->PrepareSceneGroup({}, {}).Value();
            REQUIRE(group->PrepareConstraints(std::array{joint}).HasValue());
            REQUIRE(group->ValidatePublication().HasValue());
            const auto slider = group->Constraints().front();
            group->Publish();
            CHECK(std::abs(world->ReadSceneJointState(slider).Value().coordinate) < 1.0e-5F);
        }
        SECTION("A hinge aligned after rotation starts at its zero angle") {
            joint.parameters = PhysicsHingeConstraint{-0.001F, 0.001F};
            const auto hinge = world->CreateSceneConstraint(joint).Value();
            CHECK(std::abs(world->ReadSceneJointState(hinge).Value().coordinate) < 0.001F);
        }
        SECTION("A finite local offset that overflows during rotation never reaches the solver") {
            constexpr auto large = std::numeric_limits<float>::max();
            joint.first.localFrame.translation = {large, 0.0F, large};
            Test::RequireError(world->CreateSceneConstraint(joint), PhysicsErrors::DescriptorInvalid);
            joint.first.localFrame = local;
            REQUIRE(world->CreateSceneConstraint(joint).HasValue());
        }
    }

    TEST_CASE("Canonical body mutation does not edit constraint-bearing native bodies", "[physics][native][mutation]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(868).Value()).HasValue());
        const ShapeHandle shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        PhysicsBodyDescriptor descriptor;
        descriptor.shape = shape;
        descriptor.mass = PhysicsNoMass{};
        const BodyHandle body = world->CreateSceneBody({descriptor, false}).Value();
        PhysicsConstraintDescriptor constraint;
        constraint.first = {body, {}};
        constraint.second = PhysicsWorldAnchor{};
        constraint.parameters = PhysicsFixedConstraint{};
        const PhysicsStructuralCommand command{.order = {.simulationTick = 1,
                                                         .worldGeneration = 868,
                                                         .sceneGeneration = 7,
                                                         .targetKind = PhysicsCommandTargetKind::Body,
                                                         .targetIdentity = static_cast<std::uint64_t>(body.slot.index) + 1,
                                                         .commandKind = PhysicsStructuralCommandKind::Change,
                                                         .source = PhysicsCommandSourceId::Create(1).Value(),
                                                         .sourceSequence = 1},
                                               .bodyMutation = PhysicsBodyMutation{.body = body, .motion = PhysicsMotionType::Kinematic}};
        REQUIRE(world->QueueStructuralCommand(command).HasValue());
        REQUIRE(world->CreateSceneConstraint(constraint).HasValue());
        PhysicsStructuralCommand later = command;
        later.order.simulationTick = 2;
        Test::RequireError(world->QueueStructuralCommand(later), PhysicsErrors::OperationUnsupported);
        Test::RequireError(world->AdvanceFixedTick(
                               {.simulationTick = 1, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)}),
                           PhysicsErrors::OperationUnsupported);
        REQUIRE(world->State() == PhysicsWorldState::ActiveSolver);
        REQUIRE(world->ReadSceneBodyReconciliation(body).Value().observedMotion == PhysicsMotionType::Static);
        REQUIRE(world->PublishedTick().publicationRevision == 0);
    }
#endif
}  // namespace Horo::Physics
