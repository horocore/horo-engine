#include "Horo/Physics/PhysicsWorld.h"
#include "PhysicsTestUtils.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <thread>

namespace Horo::Physics {
#if HORO_TEST_PHYSICS_NATIVE
    namespace {
        /** @brief Binds the joints on both sides of the middle body, then copies their identities before releasing the group. */
        std::array<ConstraintHandle, 2> PublishChain(PhysicsSceneBodyPreparation &group, const BodyHandle left, const BodyHandle middle,
                                                      const BodyHandle right) {
            std::array<PhysicsConstraintDescriptor, 2> joints{};
            joints[0].first = {left, {{1, 0, 0}, {}}};
            joints[0].second = PhysicsBodyAnchor{middle, {{-1, 0, 0}, {}}};
            joints[0].parameters = PhysicsHingeConstraint{};
            joints[1].first = {middle, {{1, 0, 0}, {}}};
            joints[1].second = PhysicsBodyAnchor{right, {{-1, 0, 0}, {}}};
            joints[1].parameters = PhysicsConeTwistConstraint{0.25F, 0.4F, -0.2F, 0.2F};
            REQUIRE(group.PrepareConstraints(joints).HasValue());
            REQUIRE(group.ValidatePublication().HasValue());
            REQUIRE(group.Constraints().size() == 2);
            const std::array handles{group.Constraints()[0], group.Constraints()[1]};
            group.Publish();
            return handles;
        }
    }  // namespace

    TEST_CASE("Replacing a chain link retires both joints and fences the entire dynamic pose batch",
              "[physics][native][prefab][handoff]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto settings = Test::SmallWorldSettings().Values();
        settings.world.capacity.maximumConstraints = 2;
        auto world = runtime->PrepareWorld(PhysicsWorldSettings::Capture(settings).Value()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8850).Value()).HasValue());
        const std::array shapes{PhysicsSceneGroupShape{PhysicsShapeDescriptor{PhysicsBoxShape{}}}};
        std::array<PhysicsSceneGroupBody, 3> bodies{};
        for (auto &link : bodies) {
            link.descriptor.body.motion = PhysicsMotionType::Dynamic;
            link.descriptor.body.mass = PhysicsMass{1};
        }
        bodies.front().descriptor.body.pose.translation.x = -2;
        bodies.back().descriptor.body.pose.translation.x = 2;
        auto group = world->PrepareSceneGroup(shapes, bodies).Value();
        REQUIRE(group->Handles().size() == 3);
        const auto left = group->Handles()[0];
        const auto middle = group->Handles()[1];
        const auto right = group->Handles()[2];
        const auto original = PublishChain(*group, left, middle, right);
        group.reset();
        const auto step = [&](const std::uint64_t tick) {
            REQUIRE(world
                        ->AdvanceFixedTick(
                            {.simulationTick = tick, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                        .HasValue());
            return world->PublishedTick();
        };
        const auto first = step(1);
        const std::array order{right, left, middle};
        std::array<PhysicsBodyState, 3> pose{};
        REQUIRE(world->ReadDynamicBodyStates(first, order, pose).HasValue());
        for (std::size_t index{}; index < order.size(); ++index)
            REQUIRE(pose[index].body == order[index]);

        const auto retained = pose;
        auto &replacement = bodies[1].descriptor.body;
        replacement.pose = pose[2].pose;
        replacement.linearVelocity = pose[2].linearVelocity;
        replacement.angularVelocity = pose[2].angularVelocity;
        group = world->PrepareSceneGroup(shapes, std::array{bodies[1]}).Value();
        REQUIRE(group->PrepareRetirement(std::array{middle}, {}, {}).HasValue());
        Test::RequireError(world->ReadDynamicBodyStates(first, order, pose), PhysicsErrors::InvalidState);
        const auto next = group->Handles().front();
        REQUIRE(next != middle);
        const auto rebuilt = PublishChain(*group, left, next, right);
        group.reset();
        for (const auto joint : original)
            Test::RequireError(world->DestroySceneConstraint(joint), PhysicsErrors::HandleStale);
        const std::array updated{right, left, next};
        Test::RequireError(world->ReadDynamicBodyStates(first, updated, pose), PhysicsErrors::QuerySnapshotStale);

        const auto second = step(2);
        Test::RequireError(world->ReadDynamicBodyStates(second, order, pose), PhysicsErrors::HandleStale);
        for (std::size_t index{}; index < order.size(); ++index) {
            CHECK(pose[index].body == retained[index].body);
            CHECK(pose[index].pose == retained[index].pose);
            CHECK(pose[index].linearVelocity == retained[index].linearVelocity);
            CHECK(pose[index].angularVelocity == retained[index].angularVelocity);
            CHECK(pose[index].activity == retained[index].activity);
        }
        REQUIRE(world->ReadDynamicBodyStates(second, updated, pose).HasValue());
        for (std::size_t index{}; index < updated.size(); ++index)
            CHECK(pose[index].body == updated[index]);
        CHECK(pose[2].pose.translation.y < retained[2].pose.translation.y);
        for (const auto joint : rebuilt)
            REQUIRE(world->DestroySceneConstraint(joint).HasValue());
    }

    TEST_CASE("Prepared Physics group bodies stay detached until aggregate publication", "[physics][native][prefab]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8630).Value()).HasValue());
        PhysicsBodyDescriptor body;
        body.shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        body.motion = PhysicsMotionType::Dynamic;
        body.mass = PhysicsMass{1.0F};
        const std::array descriptors{PhysicsSceneBodyDescriptor{body}, PhysicsSceneBodyDescriptor{body}};
        auto prepared = world->PrepareSceneBodies(descriptors);
        REQUIRE(prepared.HasValue());
        auto group = std::move(prepared).Value();
        REQUIRE(group->Handles().size() == 2);
        CHECK(world->ReadSceneActivation().Value().awakeMovingBodies == 0);
        CHECK(world->ReadSceneBodyReconciliation(group->Handles()[0]).HasError());
        CHECK(world->CreateSceneBody({body}).HasError());
        CHECK(world->CreateSceneShape(PhysicsBoxShape{}).HasError());
        CHECK(world->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                  .HasError());
        REQUIRE(group->ValidatePublication().HasValue());
        group->Publish();
        CHECK(world->ReadSceneActivation().Value().awakeMovingBodies == 2);
        CHECK(world->ReadSceneBodyReconciliation(group->Handles()[0]).HasValue());
        group.reset();
        CHECK(world->ReadSceneActivation().Value().awakeMovingBodies == 2);
        REQUIRE(world->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());
    }

    TEST_CASE("Physics group rollback and world teardown abort every detached native body", "[physics][native][prefab]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8631).Value()).HasValue());
        PhysicsBodyDescriptor body;
        body.shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        const std::array descriptors{PhysicsSceneBodyDescriptor{body}};
        auto prepared = world->PrepareSceneBodies(descriptors);
        REQUIRE(prepared.HasValue());
        auto group = std::move(prepared).Value();
        const auto rolledBack = group->Handles().front();
        group.reset();
        CHECK(world->ReadSceneActivation().Value().staticBodies == 0);
        CHECK(world->ReadSceneBodyReconciliation(rolledBack).HasError());
        prepared = world->PrepareSceneBodies(descriptors);
        REQUIRE(prepared.HasValue());
        group = std::move(prepared).Value();
        CHECK(group->Handles().front() != rolledBack);
        world.reset();
        CHECK(group->ValidatePublication().HasError());
        group.reset();
    }

    TEST_CASE("Physics prepared groups respect resident capacity and refund native rollback capacity", "[physics][native][prefab]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8632).Value()).HasValue());
        PhysicsBodyDescriptor body;
        body.shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        const auto capacity = Test::SmallWorldSettings().Values().world.capacity.maximumBodies;
        std::vector<PhysicsSceneBodyDescriptor> full(capacity, PhysicsSceneBodyDescriptor{body});
        auto prepared = world->PrepareSceneBodies(full);
        REQUIRE(prepared.HasValue());
        auto group = std::move(prepared).Value();
        REQUIRE(group->Handles().size() == capacity);
        CHECK(world->ReadSceneActivation().Value().staticBodies == 0);
        group.reset();
        prepared = world->PrepareSceneBodies(full);
        REQUIRE(prepared.HasValue());
        group = std::move(prepared).Value();
        REQUIRE(group->ValidatePublication().HasValue());
        group->Publish();
        CHECK(world->ReadSceneActivation().Value().staticBodies == capacity);
        group.reset();
        const std::array excess{PhysicsSceneBodyDescriptor{body}};
        CHECK(world->PrepareSceneBodies(excess).HasError());
        CHECK(world->ReadSceneActivation().Value().staticBodies == capacity);
    }

    TEST_CASE("Physics owned shapes and constraints remain detached and refund every rollback", "[physics][native][prefab][resources]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8633).Value()).HasValue());
        const std::array shapes{PhysicsSceneGroupShape{PhysicsShapeDescriptor{PhysicsBoxShape{}}},
                                PhysicsSceneGroupShape{std::vector<PhysicsSceneGroupShape::Child>{{.shape = 0, .localPose = {}}}}};
        PhysicsSceneGroupBody body;
        body.shape = 1;
        body.descriptor.body.motion = PhysicsMotionType::Dynamic;
        body.descriptor.body.mass = PhysicsMass{1.0F};
        ConstraintHandle stale;
        ShapeHandle rolledBack;
        for (int attempt = 0; attempt < 32; ++attempt) {
            auto prepared = world->PrepareSceneGroup(shapes, std::array{body});
            REQUIRE(prepared.HasValue());
            auto group = std::move(prepared).Value();
            REQUIRE(group->Shapes().size() == 2);
            REQUIRE(group->Handles().size() == 1);
            PhysicsConstraintDescriptor constraint;
            constraint.first.body = group->Handles().front();
            constraint.parameters = PhysicsHingeConstraint{};
            REQUIRE(group->PrepareConstraints(std::array{constraint}).HasValue());
            REQUIRE(group->Constraints().size() == 1);
            stale = group->Constraints().front();
            rolledBack = group->Shapes().front();
            CHECK(world->ReadSceneJointState(stale).HasError());
            CHECK(world->ReadSceneActivation().Value().awakeMovingBodies == 0);
            REQUIRE(group->ValidatePublication().HasValue());
            group.reset();
            CHECK(world->ReadSceneJointState(stale).HasError());
            const std::array invalid{PhysicsSceneShapeInstance{rolledBack, {}}};
            CHECK(world->CreateSceneCompoundShape(invalid).HasError());
        }
        auto prepared = world->PrepareSceneGroup(shapes, std::array{body});
        REQUIRE(prepared.HasValue());
        auto group = std::move(prepared).Value();
        PhysicsConstraintDescriptor constraint;
        constraint.first.body = group->Handles().front();
        constraint.parameters = PhysicsHingeConstraint{};
        REQUIRE(group->PrepareConstraints(std::array{constraint}).HasValue());
        REQUIRE(group->Constraints().front() != stale);
        REQUIRE(group->Shapes().front() != rolledBack);
        REQUIRE(group->ValidatePublication().HasValue());
        group->Publish();
        REQUIRE(world->ReadSceneJointState(group->Constraints().front()).HasValue());
        REQUIRE(world->ReadSceneActivation().Value().awakeMovingBodies == 1);
        group.reset();
        REQUIRE(world->ReadSceneActivation().Value().awakeMovingBodies == 1);
    }

    TEST_CASE("Physics owned resource failure poisons publication without changing resident constraints",
              "[physics][native][prefab][resources]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8634).Value()).HasValue());
        PhysicsBodyDescriptor resident;
        resident.shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        resident.motion = PhysicsMotionType::Dynamic;
        resident.mass = PhysicsMass{1.0F};
        const auto residentBody = world->CreateSceneBody({resident}).Value();
        PhysicsConstraintDescriptor previous;
        previous.first.body = residentBody;
        previous.parameters = PhysicsHingeConstraint{};
        const auto previousConstraint = world->CreateSceneConstraint(previous).Value();
        const auto previousCoordinate = world->ReadSceneJointState(previousConstraint).Value().coordinate;
        const std::array shapes{PhysicsSceneGroupShape{PhysicsShapeDescriptor{PhysicsBoxShape{}}}};
        const std::array bodies{PhysicsSceneGroupBody{.descriptor = {resident}, .shape = 0}};
        auto prepared = world->PrepareSceneGroup(shapes, bodies);
        REQUIRE(prepared.HasValue());
        auto group = std::move(prepared).Value();
        PhysicsConstraintDescriptor invalid;
        CHECK(group->PrepareConstraints(std::array{invalid}).HasError());
        CHECK(group->ValidatePublication().HasError());
        group->Publish();
        CHECK(world->ReadSceneActivation().Value().awakeMovingBodies == 1);
        CHECK(world->ReadSceneJointState(previousConstraint).Value().coordinate == previousCoordinate);
        group.reset();
        CHECK(world->ReadSceneActivation().Value().awakeMovingBodies == 1);
        CHECK(world->ReadSceneJointState(previousConstraint).Value().coordinate == previousCoordinate);
    }

    TEST_CASE("Physics group retirement closure preserves residents on abort and removes them only at publication",
              "[physics][native][prefab][retirement]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8635).Value()).HasValue());
        const std::array shapes{PhysicsSceneGroupShape{PhysicsShapeDescriptor{PhysicsBoxShape{}}}};
        PhysicsSceneGroupBody body;
        body.shape = 0;
        body.descriptor.body.motion = PhysicsMotionType::Dynamic;
        body.descriptor.body.mass = PhysicsMass{1.0F};
        auto initial = world->PrepareSceneGroup(shapes, std::array{body});
        REQUIRE(initial.HasValue());
        const auto resident = initial.Value()->Handles().front();
        const auto shape = initial.Value()->Shapes().front();
        PhysicsConstraintDescriptor constraint;
        constraint.first.body = resident;
        constraint.parameters = PhysicsHingeConstraint{};
        REQUIRE(initial.Value()->PrepareConstraints(std::array{constraint}).HasValue());
        const auto joint = initial.Value()->Constraints().front();
        REQUIRE(initial.Value()->ValidatePublication().HasValue());
        initial.Value()->Publish();
        auto initialGroup = std::move(initial).Value();
        initialGroup.reset();
        const auto retirement = [&] {
            auto prepared = world->PrepareSceneGroup({}, {});
            REQUIRE(prepared.HasValue());
            REQUIRE(prepared.Value()->PrepareRetirement(std::array{resident}, std::array{shape}, {}).HasValue());
            REQUIRE(prepared.Value()->RetiredConstraints().size() == 1);
            REQUIRE(prepared.Value()->RetiredConstraints().front() == joint);
            REQUIRE(prepared.Value()->ValidatePublication().HasValue());
            return std::move(prepared).Value();
        };
        auto prepared = retirement();
        CHECK(world->ReadSceneActivation().Value().awakeMovingBodies == 1);
        CHECK(world->ReadSceneBodyReconciliation(resident).HasValue());
        CHECK(world->ReadSceneJointState(joint).HasValue());
        prepared.reset();
        CHECK(world->ReadSceneBodyReconciliation(resident).HasValue());
        CHECK(world->ReadSceneJointState(joint).HasValue());
        prepared = retirement();
        prepared->Publish();
        CHECK(world->ReadSceneActivation().Value().awakeMovingBodies == 0);
        CHECK(world->ReadSceneBodyReconciliation(resident).HasError());
        CHECK(world->ReadSceneJointState(joint).HasError());
        prepared.reset();
        // Both native body and shape capacities can be reused; identities must not be rewound.
        auto replacement = world->PrepareSceneGroup(shapes, std::array{body});
        REQUIRE(replacement.HasValue());
        CHECK(replacement.Value()->Handles().front() != resident);
        CHECK(replacement.Value()->Shapes().front() != shape);
    }

    TEST_CASE("A rebuilt joint keeps the replacement endpoint's resident shape until final retirement",
              "[physics][native][prefab][retirement]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8842).Value()).HasValue());
        PhysicsSceneBodyDescriptor endpoint;
        endpoint.body.shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        endpoint.body.motion = PhysicsMotionType::Dynamic;
        endpoint.body.mass = PhysicsMass{1};
        const auto original = world->CreateSceneBody(endpoint).Value();
        PhysicsConstraintDescriptor hinge;
        hinge.first.body = original;
        hinge.parameters = PhysicsHingeConstraint{};
        const auto previous = world->CreateSceneConstraint(hinge).Value();
        auto replacement = world->PrepareSceneBodies(std::array{endpoint}).Value();
        REQUIRE(replacement->Handles().size() == 1);
        const auto next = replacement->Handles().front();
        SECTION("Explicit shape retirement conflicts with the detached endpoint and cancels the group") {
            Test::RequireError(replacement->PrepareRetirement(std::array{original}, std::array{endpoint.body.shape}, {}),
                               PhysicsErrors::HandleStale);
            Test::RequireError(replacement->ValidatePublication(), PhysicsErrors::InvalidState);
            replacement.reset();
            REQUIRE(world->ReadSceneJointState(previous).HasValue());
            Test::RequireError(world->ReadSceneBodyReconciliation(next), PhysicsErrors::HandleStale);
        }
        SECTION("Implicit root ownership transfers to the replacement without leaking the shape") {
            REQUIRE(replacement->PrepareRetirement(std::array{original}, {}, {}).HasValue());
            hinge.first.body = next;
            REQUIRE(replacement->PrepareConstraints(std::array{hinge}).HasValue());
            REQUIRE(replacement->ValidatePublication().HasValue());
            REQUIRE(replacement->Constraints().size() == 1);
            const auto current = replacement->Constraints().front();
            replacement->Publish();
            Test::RequireError(world->ReadSceneJointState(previous), PhysicsErrors::HandleStale);
            REQUIRE(world->ReadSceneJointState(current).HasValue());

            auto removal = world->PrepareSceneGroup({}, {}).Value();
            REQUIRE(removal->PrepareRetirement(std::array{next}, {}, {}).HasValue());
            REQUIRE(removal->RetiredConstraints().size() == 1);
            REQUIRE(removal->RetiredConstraints().front() == current);
            REQUIRE(removal->ValidatePublication().HasValue());
            removal->Publish();
            Test::RequireError(world->ReadSceneJointState(current), PhysicsErrors::HandleStale);
            Test::RequireError(world->CreateSceneBody(endpoint), PhysicsErrors::HandleStale);
        }
    }

    TEST_CASE("Constraint reload reuses only the retired capacity at the publication fence", "[physics][native][prefab][retirement]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto settings = Test::SmallWorldSettings().Values();
        settings.world.capacity.maximumConstraints = 1;
        auto world = runtime->PrepareWorld(PhysicsWorldSettings::Capture(settings).Value()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8840).Value()).HasValue());
        PhysicsBodyDescriptor body;
        body.shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        body.motion = PhysicsMotionType::Dynamic;
        body.mass = PhysicsMass{1.0F};
        const auto first = world->CreateSceneBody({body}).Value();
        const auto second = world->CreateSceneBody({body}).Value();
        PhysicsConstraintDescriptor joint;
        joint.first.body = first;
        joint.second = PhysicsBodyAnchor{second, {}};
        joint.parameters = PhysicsHingeConstraint{};
        const auto original = world->CreateSceneConstraint(joint).Value();
        REQUIRE(world->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());
        const auto before = world->PublishedTick();
        REQUIRE(before.eventTick == 1);
        Test::RequireError(world->CreateSceneConstraint(joint), PhysicsErrors::CapacityExceeded);

        auto group = world->PrepareSceneGroup({}, {}).Value();
        SECTION("Explicit replacement preserves the previous joint until publication") {
            REQUIRE(group->PrepareRetirement({}, {}, std::array{original}).HasValue());
            joint.parameters = PhysicsSliderConstraint{};
            REQUIRE(group->PrepareConstraints(std::array{joint}).HasValue());
            const auto replacement = group->Constraints().front();
            REQUIRE(replacement != original);
            std::thread foreign([&] {
                group->Publish();
            });
            foreign.join();
            REQUIRE(world->PublishedTick().publicationRevision == before.publicationRevision);
            REQUIRE(world->ReadSceneJointState(original).Value().kind == PhysicsJointCoordinateKind::AngleRadians);
            Test::RequireError(world->ReadSceneJointState(replacement), PhysicsErrors::HandleStale);
            REQUIRE(group->ValidatePublication().HasValue());
            group->Publish();
            Test::RequireError(world->ReadSceneJointState(original), PhysicsErrors::HandleStale);
            REQUIRE(world->ReadSceneJointState(replacement).Value().kind == PhysicsJointCoordinateKind::PositionMeters);
            Test::RequireError(world->CreateSceneConstraint(joint), PhysicsErrors::CapacityExceeded);
            REQUIRE(world->PublishedTick().publicationRevision == before.publicationRevision + 1);
        }
        SECTION("Failed or cancelled replacement preserves the previous publication") {
            SECTION("Malformed constraint retirement reports the handle error") {
                Test::RequireError(group->PrepareRetirement({}, {}, std::array{ConstraintHandle{}}), PhysicsErrors::HandleMalformed);
            }
            SECTION("Foreign world retirement reports the exact owner mismatch") {
                auto foreign = second;
                foreign.world = PhysicsWorldId::Create(8841).Value();
                Test::RequireError(group->PrepareRetirement(std::array{foreign}, {}, {}), PhysicsErrors::HandleWorldMismatch);
            }
            SECTION("An old constraint generation cannot refund capacity") {
                auto stale = original;
                ++stale.slot.generation;
                Test::RequireError(group->PrepareRetirement({}, {}, std::array{stale}), PhysicsErrors::HandleStale);
            }
            SECTION("Retiring a body retires the dependent constraint exactly once") {
                REQUIRE(group->PrepareRetirement(std::array{second}, {}, {}).HasValue());
                REQUIRE(group->RetiredConstraints().size() == 1);
                REQUIRE(group->RetiredConstraints().front() == original);
                SECTION("A retiring endpoint cannot be rebound") {
                    Test::RequireError(group->PrepareConstraints(std::array{joint}), PhysicsErrors::HandleStale);
                }
                SECTION("A single retirement cannot admit two replacements") {
                    joint.second = PhysicsWorldAnchor{};
                    Test::RequireError(group->PrepareConstraints(std::array{joint, joint}), PhysicsErrors::CapacityExceeded);
                }
                SECTION("Aborting a valid replacement also preserves the retiring endpoint") {
                    joint.second = PhysicsWorldAnchor{};
                    REQUIRE(group->PrepareConstraints(std::array{joint}).HasValue());
                    REQUIRE(group->ValidatePublication().HasValue());
                    group.reset();
                }
            }
            if (group) {
                Test::RequireError(group->ValidatePublication(), PhysicsErrors::InvalidState);
                group->Publish();
                group.reset();
            }
            REQUIRE(world->PublishedTick().publicationRevision == before.publicationRevision);
            REQUIRE(world->PublishedTick().eventTick == before.eventTick);
            REQUIRE(world->ReadSceneJointState(original).HasValue());
            REQUIRE(world->ReadSceneBodyReconciliation(second).HasValue());
        }
    }

    TEST_CASE("Physics constraint-only groups bind resident bodies and rollback without a fabricated new body",
              "[physics][native][prefab][retirement]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8636).Value()).HasValue());
        PhysicsBodyDescriptor body;
        body.shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        body.motion = PhysicsMotionType::Dynamic;
        body.mass = PhysicsMass{1.0F};
        const auto resident = world->CreateSceneBody({body}).Value();
        PhysicsConstraintDescriptor descriptor;
        descriptor.first.body = resident;
        descriptor.parameters = PhysicsHingeConstraint{};
        auto prepared = world->PrepareSceneGroup({}, {});
        REQUIRE(prepared.HasValue());
        REQUIRE(prepared.Value()->Handles().empty());
        REQUIRE(prepared.Value()->PrepareConstraints(std::array{descriptor}).HasValue());
        const auto aborted = prepared.Value()->Constraints().front();
        CHECK(world->ReadSceneJointState(aborted).HasError());
        auto abortedGroup = std::move(prepared).Value();
        abortedGroup.reset();
        CHECK(world->ReadSceneBodyReconciliation(resident).HasValue());
        prepared = world->PrepareSceneGroup({}, {});
        REQUIRE(prepared.HasValue());
        REQUIRE(prepared.Value()->PrepareConstraints(std::array{descriptor}).HasValue());
        const auto published = prepared.Value()->Constraints().front();
        CHECK(published != aborted);
        REQUIRE(prepared.Value()->ValidatePublication().HasValue());
        prepared.Value()->Publish();
        CHECK(world->ReadSceneJointState(published).HasValue());
        CHECK(world->ReadSceneActivation().Value().awakeMovingBodies == 1);
    }
#endif
}  // namespace Horo::Physics
