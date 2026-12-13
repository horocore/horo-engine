#include "Horo/Physics/PhysicsWorld.h"
#include "PhysicsTestUtils.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <thread>
#include <utility>

namespace Horo::Physics {
    namespace {
        void RequirePreparedNullWorld(const PhysicsWorld &world) {
            REQUIRE(world.State() == PhysicsWorldState::PreparedNull);
            REQUIRE_FALSE(world.Identity().IsValid());
            REQUIRE(world.LifecycleCause() == PhysicsWorldLifecycleCause::Reset);
        }

        [[nodiscard]] PhysicsStructuralCommand DestroyCommand() {
            return {.order = {.simulationTick = 1,
                              .worldGeneration = 100,
                              .sceneGeneration = 1,
                              .targetKind = PhysicsCommandTargetKind::Body,
                              .targetIdentity = 1,
                              .commandKind = PhysicsStructuralCommandKind::Destroy,
                              .source = PhysicsCommandSourceId::Create(1).Value(),
                              .sourceSequence = 1}};
        }

        /** @brief Owns the runtime before its active world and resident test body. */
        struct MutationFixture final {
            std::unique_ptr<PhysicsRuntime> runtime;
            std::unique_ptr<PhysicsWorld> world;
            ShapeHandle box;
            BodyHandle body;
        };

        /** @brief Prepares a canonical world with one mutable static box body. */
        [[nodiscard]] MutationFixture CreateMutationFixture(const std::uint64_t worldId) {
            auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
            auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
            REQUIRE(world->Activate(PhysicsWorldId::Create(worldId).Value()).HasValue());
            const ShapeHandle box = world->CreateSceneShape(PhysicsBoxShape{}).Value();
            PhysicsBodyDescriptor initial;
            initial.shape = box;
            initial.mass = PhysicsNoMass{};
            const BodyHandle body = world->CreateSceneBody({initial, false}).Value();
            return {std::move(runtime), std::move(world), box, body};
        }

        /** @brief Names the exact body slot and world generation in a deferred change. */
        [[nodiscard]] PhysicsStructuralCommand MakeMutationCommand(const BodyHandle body, const std::uint64_t tick,
                                                                   const PhysicsBodyMutation &mutation) {
            return {.order = {.simulationTick = tick,
                              .worldGeneration = body.world.Value(),
                              .sceneGeneration = 7,
                              .targetKind = PhysicsCommandTargetKind::Body,
                              .targetIdentity = static_cast<std::uint64_t>(body.slot.index) + 1,
                              .commandKind = PhysicsStructuralCommandKind::Change,
                              .source = PhysicsCommandSourceId::Create(1).Value(),
                              .sourceSequence = 1},
                    .bodyMutation = mutation};
        }

        /** @brief Confirms joint-state reads remain bound to the world's owner thread. */
        void RequireForeignJointReadRejected(PhysicsWorld &world, const ConstraintHandle joint) {
            bool foreignRejected = false;
            std::thread foreign([&] {
                const auto result = world.ReadSceneJointState(joint);
                foreignRejected =
                    result.HasError() && result.ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
            });
            foreign.join();
            REQUIRE(foreignRejected);
        }
    }  // namespace

    TEST_CASE("Null Physics is explicit omitted capability and never invents simulation", "[physics][lifecycle]") {
        auto created = PhysicsRuntime::Create(PhysicsRuntimeMode::Null);
        REQUIRE(created.HasValue());
        auto runtime = std::move(created).Value();
        REQUIRE(runtime->Mode() == PhysicsRuntimeMode::Null);
        REQUIRE(runtime->State() == PhysicsRuntimeState::Ready);
        REQUIRE(runtime->Availability() == PhysicsAvailability::Omitted);
        for (std::uint8_t value = 0; value < static_cast<std::uint8_t>(PhysicsCapability::Count); ++value)
            REQUIRE(runtime->Capability(static_cast<PhysicsCapability>(value)) == PhysicsCapabilitySupport::Unsupported);
        REQUIRE(runtime->Capability(static_cast<PhysicsCapability>(255)) == PhysicsCapabilitySupport::Unknown);
        const auto settings = Test::SmallWorldSettings();
        auto prepared = runtime->PrepareWorld(settings);
        REQUIRE(prepared.HasValue());
        auto world = std::move(prepared).Value();
        REQUIRE(world->State() == PhysicsWorldState::PreparedNull);
        REQUIRE_FALSE(world->Identity().IsValid());
        REQUIRE(world->Settings().Identity() == settings.Identity());
        REQUIRE(world->Activate({}).ErrorValue().code.Value() == PhysicsErrors::WorldInvalid.code.Value());
        REQUIRE(world->State() == PhysicsWorldState::PreparedNull);
        const auto identity = PhysicsWorldId::Create(100).Value();
        REQUIRE(world->Activate(identity).HasValue());
        REQUIRE(world->State() == PhysicsWorldState::ActiveNull);
        const auto destroyCommand = DestroyCommand();
        REQUIRE(world->QueueStructuralCommand(destroyCommand).ErrorValue().code.Value() ==
                PhysicsErrors::CapabilityUnavailable.code.Value());
        REQUIRE(world->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 1, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .ErrorValue()
                    .code.Value() == PhysicsErrors::CapabilityUnavailable.code.Value());
        REQUIRE(world->PublishedTick().publicationRevision == 0);
        REQUIRE(world->Identity() == identity);
        REQUIRE(world->Activate(identity).ErrorValue().code.Value() == PhysicsErrors::InvalidState.code.Value());
        REQUIRE(world->LifecycleCause() == PhysicsWorldLifecycleCause::None);
        REQUIRE_FALSE(world->LastFailure().has_value());
        REQUIRE(world->Reset().HasValue());
        REQUIRE(world->Reset().HasValue());
        RequirePreparedNullWorld(*world);
        REQUIRE(world->Activate(PhysicsWorldId::Create(106).Value()).HasValue());
        REQUIRE(world->UnloadScene().HasValue());
        REQUIRE(world->UnloadScene().HasValue());
        REQUIRE(world->State() == PhysicsWorldState::Destroyed);
        REQUIRE(world->Identity() == PhysicsWorldId::Create(106).Value());
        REQUIRE(world->LifecycleCause() == PhysicsWorldLifecycleCause::SceneUnload);
        world->Shutdown();
        REQUIRE(world->LifecycleCause() == PhysicsWorldLifecycleCause::SceneUnload);
        REQUIRE(world->Reset().ErrorValue().code.Value() == PhysicsErrors::InvalidState.code.Value());
        runtime->Shutdown();
        runtime->Shutdown();
        REQUIRE(runtime->State() == PhysicsRuntimeState::Stopped);
        REQUIRE(runtime->PrepareWorld(settings).ErrorValue().code.Value() == PhysicsErrors::InvalidState.code.Value());
    }

    TEST_CASE("Null Physics rejects scene admission as unavailable", "[physics][lifecycle][scene]") {
        auto runtime = std::move(PhysicsRuntime::Create(PhysicsRuntimeMode::Null).Value());
        auto world = std::move(runtime->PrepareWorld(Test::SmallWorldSettings()).Value());
        REQUIRE(world->Activate(PhysicsWorldId::Create(100).Value()).HasValue());
        const PhysicsShapeDescriptor sceneShape = PhysicsBoxShape{};
        const std::span<const PhysicsSceneShapeInstance> emptyInstances{};
        REQUIRE(world->CreateSceneShape(sceneShape).ErrorValue().code.Value() == PhysicsErrors::CapabilityUnavailable.code.Value());
        REQUIRE(world->CreateSceneCompoundShape(emptyInstances).ErrorValue().code.Value() ==
                PhysicsErrors::CapabilityUnavailable.code.Value());
        REQUIRE(world->CreateSceneBody({}).ErrorValue().code.Value() == PhysicsErrors::CapabilityUnavailable.code.Value());
        REQUIRE(world->ReadSceneBodyPolicy({}).ErrorValue().code.Value() == PhysicsErrors::CapabilityUnavailable.code.Value());
        REQUIRE(world->CreateSceneConstraint({}).ErrorValue().code.Value() == PhysicsErrors::CapabilityUnavailable.code.Value());
        REQUIRE(world->DestroySceneConstraint({}).ErrorValue().code.Value() == PhysicsErrors::CapabilityUnavailable.code.Value());
        REQUIRE(world->ReadSceneJointState({}).ErrorValue().code.Value() == PhysicsErrors::CapabilityUnavailable.code.Value());
    }

    TEST_CASE("Physics rejects unknown compositions and closes unactivated candidates on runtime shutdown", "[physics][lifecycle]") {
        const auto unknown = PhysicsRuntime::Create(static_cast<PhysicsRuntimeMode>(255));
        REQUIRE(unknown.HasError());
        REQUIRE(unknown.ErrorValue().code.Value() == PhysicsErrors::OperationUnsupported.code.Value());
        auto runtime = std::move(PhysicsRuntime::Create(PhysicsRuntimeMode::Null).Value());
        auto candidate = std::move(runtime->PrepareWorld(Test::SmallWorldSettings()).Value());
        runtime->Shutdown();
        REQUIRE(candidate->Activate(PhysicsWorldId::Create(101).Value()).ErrorValue().code.Value() ==
                PhysicsErrors::InvalidState.code.Value());
        runtime.reset();
        candidate->Shutdown();
        REQUIRE(candidate->State() == PhysicsWorldState::Destroyed);
    }

    TEST_CASE("Physics preparation and activation reject a foreign owner thread", "[physics][lifecycle]") {
        auto runtime = std::move(PhysicsRuntime::Create(PhysicsRuntimeMode::Null).Value());
        const auto settings = Test::SmallWorldSettings();
        auto candidate = std::move(runtime->PrepareWorld(settings).Value());
        bool rejectedPreparation = false;
        bool rejectedActivation = false;
        bool rejectedReset = false;
        bool rejectedUnload = false;
        std::thread foreign([&] {
            const auto prepared = runtime->PrepareWorld(settings);
            rejectedPreparation =
                prepared.HasError() && prepared.ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
            const auto activated = candidate->Activate(PhysicsWorldId::Create(102).Value());
            rejectedActivation =
                activated.HasError() && activated.ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
            const auto reset = candidate->Reset();
            rejectedReset = reset.HasError() && reset.ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
            const auto unloaded = candidate->UnloadScene();
            rejectedUnload =
                unloaded.HasError() && unloaded.ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
            candidate->Shutdown();
            runtime->Shutdown();
        });
        foreign.join();
        REQUIRE(rejectedPreparation);
        REQUIRE(rejectedActivation);
        REQUIRE(rejectedReset);
        REQUIRE(rejectedUnload);
        REQUIRE(runtime->State() == PhysicsRuntimeState::Ready);
        REQUIRE(candidate->State() == PhysicsWorldState::PreparedNull);
        REQUIRE(candidate->Activate(PhysicsWorldId::Create(102).Value()).HasValue());
    }

    TEST_CASE("Physics rejects duplicate active world identity without changing either world", "[physics][lifecycle]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Null).Value();
        const auto settings = Test::SmallWorldSettings();
        auto first = runtime->PrepareWorld(settings).Value();
        auto second = runtime->PrepareWorld(settings).Value();
        const auto identity = PhysicsWorldId::Create(105).Value();
        REQUIRE(first->Activate(identity).HasValue());
        const auto duplicate = second->Activate(identity);
        REQUIRE(duplicate.HasError());
        REQUIRE(duplicate.ErrorValue().code.Value() == PhysicsErrors::WorldInvalid.code.Value());
        REQUIRE(first->State() == PhysicsWorldState::ActiveNull);
        REQUIRE(second->State() == PhysicsWorldState::PreparedNull);
        REQUIRE_FALSE(second->Identity().IsValid());
    }

    TEST_CASE("Canonical Physics composition is explicit and world ownership survives owner shutdown", "[physics][lifecycle]") {
        auto created = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical);
#if HORO_TEST_PHYSICS_NATIVE
        REQUIRE(created.HasValue());
        auto runtime = std::move(created).Value();
        REQUIRE(runtime->Availability() == PhysicsAvailability::Available);
        REQUIRE(runtime->Capability(PhysicsCapability::WorldCreation) == PhysicsCapabilitySupport::Available);
        REQUIRE(runtime->Capability(PhysicsCapability::RigidBodies) == PhysicsCapabilitySupport::Available);
        const auto duplicate = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical);
        REQUIRE(duplicate.HasError());
        REQUIRE(duplicate.ErrorValue().code.Value() == PhysicsErrors::InvalidState.code.Value());
        auto first = std::move(runtime->PrepareWorld(Test::SmallWorldSettings()).Value());
        auto second = std::move(runtime->PrepareWorld(Test::SmallWorldSettings()).Value());
        REQUIRE(first->State() == PhysicsWorldState::PreparedSolver);
        REQUIRE(second->State() == PhysicsWorldState::PreparedSolver);
        REQUIRE(first->Activate(PhysicsWorldId::Create(103).Value()).HasValue());
        REQUIRE(second->Activate(PhysicsWorldId::Create(104).Value()).HasValue());
        REQUIRE(first->Identity() != second->Identity());
        first->Shutdown();
        REQUIRE(second->State() == PhysicsWorldState::ActiveSolver);
        runtime->Shutdown();
        REQUIRE(runtime->Availability() == PhysicsAvailability::Unavailable);
        REQUIRE(runtime->Capability(PhysicsCapability::WorldCreation) == PhysicsCapabilitySupport::Unavailable);
        runtime.reset();
        REQUIRE(PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).HasError());
        second->Shutdown();
        REQUIRE(PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).HasValue());
#else
        REQUIRE(created.HasError());
        REQUIRE(created.ErrorValue().code.Value() == PhysicsErrors::CapabilityUnavailable.code.Value());
#endif
    }

#if HORO_TEST_PHYSICS_NATIVE
    TEST_CASE("A tick observer cannot retire the world while publication is still on the stack", "[physics][native][lifecycle][tick]") {
        auto fixture = CreateMutationFixture(828);
        auto &world = *fixture.world;

        struct Probe final {
            PhysicsWorld &world;
            bool rejectedUnload{};
        } probe{world};

        const PhysicsTickObserver observer{.context = &probe,
                                           .phase = [](void *context, const PhysicsTickPhase phase, std::uint64_t) noexcept {
            if (phase != PhysicsTickPhase::PublishCompletedTick)
                return;
            auto &state = *static_cast<Probe *>(context);
            const auto unload = state.world.UnloadScene();
            state.rejectedUnload = unload.HasError() && unload.ErrorValue().code.Value() == PhysicsErrors::InvalidState.code.Value();
            state.world.Shutdown();
        }};
        constexpr auto delta = Duration::FromNanoseconds(16'666'667);
        REQUIRE(world.AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 7, .fixedDelta = delta, .observer = observer}).HasValue());
        REQUIRE(probe.rejectedUnload);
        REQUIRE(world.State() == PhysicsWorldState::ActiveSolver);
        REQUIRE(world.ReadSceneBodyReconciliation(fixture.body).HasValue());
        REQUIRE(world.AdvanceFixedTick({.simulationTick = 2, .sceneGeneration = 7, .fixedDelta = delta}).HasValue());
        REQUIRE(world.PublishedTick().completedTick == 2);
        REQUIRE(world.UnloadScene().HasValue());
        REQUIRE(world.State() == PhysicsWorldState::Destroyed);
    }

    TEST_CASE("Canonical scene admission enforces lifecycle, ownership and descriptor boundaries", "[physics][native][scene]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        const PhysicsShapeDescriptor sceneShape = PhysicsBoxShape{};
        const std::span<const PhysicsSceneShapeInstance> emptyInstances{};
        REQUIRE(world->CreateSceneShape(sceneShape).ErrorValue().code.Value() == PhysicsErrors::InvalidState.code.Value());
        REQUIRE(world->CreateSceneCompoundShape(emptyInstances).ErrorValue().code.Value() == PhysicsErrors::InvalidState.code.Value());
        REQUIRE(world->CreateSceneBody({}).ErrorValue().code.Value() == PhysicsErrors::InvalidState.code.Value());
        REQUIRE(world->CreateSceneConstraint({}).ErrorValue().code.Value() == PhysicsErrors::InvalidState.code.Value());
        REQUIRE(world->DestroySceneConstraint({}).ErrorValue().code.Value() == PhysicsErrors::InvalidState.code.Value());

        const auto identity = PhysicsWorldId::Create(107).Value();
        REQUIRE(world->Activate(identity).HasValue());
        REQUIRE(world->CreateSceneShape(PhysicsBoxShape{{0.0F, 0.5F, 0.5F}}).ErrorValue().code.Value() ==
                PhysicsErrors::DescriptorInvalid.code.Value());
        const auto shape = world->CreateSceneShape(sceneShape);
        REQUIRE(shape.HasValue());
        REQUIRE(world->CreateSceneCompoundShape(emptyInstances).ErrorValue().code.Value() == PhysicsErrors::DescriptorInvalid.code.Value());

        const PhysicsSceneShapeInstance foreign{{PhysicsWorldId::Create(108).Value(), {0, 1}}, {}};
        const std::array foreignInstances{foreign};
        REQUIRE(world->CreateSceneCompoundShape(foreignInstances).ErrorValue().code.Value() ==
                PhysicsErrors::HandleWorldMismatch.code.Value());
        const PhysicsSceneShapeInstance local{shape.Value(), {}};
        const std::array localInstances{local};
        REQUIRE(world->CreateSceneCompoundShape(localInstances).HasValue());

        PhysicsBodyDescriptor body;
        body.shape = shape.Value();
        body.motion = PhysicsMotionType::Static;
        body.mass = PhysicsNoMass{};
        const auto bodyResult = world->CreateSceneBody({body, false});
        REQUIRE(bodyResult.HasValue());

        PhysicsConstraintDescriptor constraint;
        constraint.first = {bodyResult.Value(), {}};
        constraint.second = PhysicsWorldAnchor{};
        constraint.parameters = PhysicsFixedConstraint{};
        REQUIRE(world->CreateSceneConstraint(constraint).HasValue());
    }

    TEST_CASE("Canonical fixed and distance joints retire exact handles without leaking solver ownership",
              "[physics][native][scene][constraint]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        const auto identity = PhysicsWorldId::Create(109).Value();
        REQUIRE(world->Activate(identity).HasValue());
        const auto shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        PhysicsBodyDescriptor body;
        body.shape = shape;
        body.motion = PhysicsMotionType::Static;
        body.mass = PhysicsNoMass{};
        const BodyHandle first = world->CreateSceneBody({body, false}).Value();
        body.pose.translation = {2.0F, 0.0F, 0.0F};
        body.motion = PhysicsMotionType::Dynamic;
        body.mass = PhysicsMass{1.0F};
        const BodyHandle second = world->CreateSceneBody({body, false}).Value();

        PhysicsConstraintDescriptor descriptor;
        descriptor.first = {first, {}};
        descriptor.second = PhysicsBodyAnchor{second, {}};
        descriptor.parameters = PhysicsDistanceConstraint{1.0F, 3.0F};
        const auto distance = world->CreateSceneConstraint(descriptor);
        REQUIRE(distance.HasValue());
        descriptor.parameters = PhysicsFixedConstraint{};
        const auto fixed = world->CreateSceneConstraint(descriptor);
        REQUIRE(fixed.HasValue());
        REQUIRE(fixed.Value() != distance.Value());

        REQUIRE(world->DestroySceneConstraint(distance.Value()).HasValue());
        Test::RequireError(world->DestroySceneConstraint(distance.Value()), PhysicsErrors::HandleStale);
        Test::RequireError(world->DestroySceneConstraint({}), PhysicsErrors::HandleMalformed);
        Test::RequireError(world->DestroySceneConstraint({PhysicsWorldId::Create(110).Value(), {0, 1}}),
                           PhysicsErrors::HandleWorldMismatch);
        REQUIRE(world->DestroySceneConstraint(fixed.Value()).HasValue());

        descriptor.collisionPolicy = PhysicsJointCollisionPolicy::AllowBetweenBodies;
        Test::RequireError(world->CreateSceneConstraint(descriptor), PhysicsErrors::OperationUnsupported);
        descriptor.collisionPolicy = PhysicsJointCollisionPolicy::DisableBetweenBodies;
        const auto replacement = world->CreateSceneConstraint(descriptor);
        REQUIRE(replacement.HasValue());
        REQUIRE(replacement.Value() != fixed.Value());
        REQUIRE(world->DestroySceneConstraint(replacement.Value()).HasValue());
        REQUIRE(world->Reset().HasValue());
        Test::RequireError(world->DestroySceneConstraint(replacement.Value()), PhysicsErrors::InvalidState);
    }

    TEST_CASE("Canonical hinge and slider joints expose signed axis state and retire safely", "[physics][native][scene][constraint]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        const auto identity = PhysicsWorldId::Create(111).Value();
        REQUIRE(world->Activate(identity).HasValue());
        const auto shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        PhysicsBodyDescriptor body;
        body.shape = shape;
        body.motion = PhysicsMotionType::Static;
        body.mass = PhysicsNoMass{};
        const BodyHandle first = world->CreateSceneBody({body, false}).Value();
        body.pose.translation = {2.0F, 0.0F, 0.0F};
        body.motion = PhysicsMotionType::Dynamic;
        body.mass = PhysicsMass{1.0F};
        const BodyHandle second = world->CreateSceneBody({body, false}).Value();

        PhysicsConstraintDescriptor descriptor;
        descriptor.first = {first, {}};
        descriptor.second = PhysicsBodyAnchor{second, {}};
        descriptor.parameters = PhysicsHingeConstraint{};
        const ConstraintHandle hinge = world->CreateSceneConstraint(descriptor).Value();
        const auto angle = world->ReadSceneJointState(hinge);
        REQUIRE(angle.HasValue());
        REQUIRE(angle.Value().kind == PhysicsJointCoordinateKind::AngleRadians);
        REQUIRE(angle.Value().coordinate == 0.0F);

        descriptor.parameters = PhysicsSliderConstraint{-3.0F, 3.0F};
        const ConstraintHandle slider = world->CreateSceneConstraint(descriptor).Value();
        const auto position = world->ReadSceneJointState(slider);
        REQUIRE(position.HasValue());
        REQUIRE(position.Value().kind == PhysicsJointCoordinateKind::PositionMeters);
        REQUIRE(position.Value().coordinate == 2.0F);
        descriptor.first = {second, {}};
        descriptor.second = PhysicsWorldAnchor{{{2.0F, 0.0F, 0.0F}, {}}};
        descriptor.parameters = PhysicsSliderConstraint{-3.0F, 3.0F};
        const ConstraintHandle worldSlider = world->CreateSceneConstraint(descriptor).Value();
        REQUIRE(world->ReadSceneJointState(worldSlider).Value().coordinate == 0.0F);
        descriptor.parameters = PhysicsFixedConstraint{};
        const ConstraintHandle fixed = world->CreateSceneConstraint(descriptor).Value();
        Test::RequireError(world->ReadSceneJointState(fixed), PhysicsErrors::OperationUnsupported);
        Test::RequireError(world->ReadSceneJointState({}), PhysicsErrors::HandleMalformed);
        Test::RequireError(world->ReadSceneJointState({PhysicsWorldId::Create(112).Value(), {0, 1}}), PhysicsErrors::HandleWorldMismatch);
        RequireForeignJointReadRejected(*world, hinge);
        REQUIRE(world->DestroySceneConstraint(hinge).HasValue());
        Test::RequireError(world->ReadSceneJointState(hinge), PhysicsErrors::HandleStale);
        REQUIRE(world->DestroySceneConstraint(worldSlider).HasValue());
        REQUIRE(world->DestroySceneConstraint(fixed).HasValue());
        REQUIRE(world->Reset().HasValue());
        Test::RequireError(world->ReadSceneJointState(slider), PhysicsErrors::InvalidState);
    }

    TEST_CASE("Canonical scene admission enforces owner-thread boundaries", "[physics][native][scene][thread]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(108).Value()).HasValue());
        const PhysicsShapeDescriptor sceneShape = PhysicsBoxShape{};
        const std::span<const PhysicsSceneShapeInstance> emptyInstances{};
        bool shapeRejected = false;
        bool compoundRejected = false;
        bool bodyRejected = false;
        bool constraintRejected = false;
        bool constraintDestroyRejected = false;
        std::thread foreignThread([&] {
            shapeRejected =
                world->CreateSceneShape(sceneShape).ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
            compoundRejected = world->CreateSceneCompoundShape(emptyInstances).ErrorValue().code.Value() ==
                               PhysicsErrors::ThreadAffinityViolation.code.Value();
            bodyRejected = world->CreateSceneBody({}).ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
            constraintRejected =
                world->CreateSceneConstraint({}).ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
            constraintDestroyRejected =
                world->DestroySceneConstraint({}).ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
        });
        foreignThread.join();
        REQUIRE(shapeRejected);
        REQUIRE(compoundRejected);
        REQUIRE(bodyRejected);
        REQUIRE(constraintRejected);
        REQUIRE(constraintDestroyRejected);
    }

    TEST_CASE("Canonical body mutation reconciles mode shape and properties only at the pre-step safe point",
              "[physics][native][mutation]") {
        auto fixture = CreateMutationFixture(865);
        auto &world = fixture.world;
        const BodyHandle body = fixture.body;
        const ShapeHandle sphere = world->CreateSceneShape(PhysicsSphereShape{1.25F}).Value();
        REQUIRE(world->ReadSceneBodyReconciliation(body).Value().observedMotion == PhysicsMotionType::Static);

        PhysicsStructuralCommand command = MakeMutationCommand(body, 1,
                                                               PhysicsBodyMutation{.body = body,
                                                                                   .shape = sphere,
                                                                                   .motion = PhysicsMotionType::Dynamic,
                                                                                   .mass = PhysicsMass{2.0F}});
        REQUIRE(world->QueueStructuralCommand(command).Value().status == PhysicsCommandAdmissionStatus::Deferred);
        REQUIRE(world->ReadSceneBodyPolicy(body).Value().motion == PhysicsMotionType::Static);
        REQUIRE(world->QueueStructuralCommand(command).ErrorValue().code.Value() == PhysicsErrors::CommandOrderInvalid.code.Value());
        REQUIRE(world->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());
        const auto applied = world->ReadSceneBodyPolicy(body).Value();
        const auto native = world->ReadSceneBodyReconciliation(body).Value();
        REQUIRE(applied.shape == sphere);
        REQUIRE(applied.motion == PhysicsMotionType::Dynamic);
        REQUIRE(std::get<PhysicsMass>(applied.mass).kilograms == 2.0F);
        REQUIRE(native.observedShape == sphere);
        REQUIRE(native.observedMotion == PhysicsMotionType::Dynamic);
        REQUIRE(native.observedMassKilograms.has_value());
        REQUIRE(*native.observedMassKilograms > 1.99F);
        REQUIRE(*native.observedMassKilograms < 2.01F);
        REQUIRE(native.observedBoundsExtent.x > 2.4F);
        REQUIRE(native.state.activity == PhysicsBodyActivity::Awake);
        REQUIRE(world->PublishedTick().appliedCommands == 1);
    }

    TEST_CASE("Canonical body mutation updates mass safety velocity and activity", "[physics][native][mutation]") {
        auto fixture = CreateMutationFixture(869);
        auto &world = fixture.world;
        const BodyHandle body = fixture.body;
        PhysicsStructuralCommand command =
            MakeMutationCommand(body, 1,
                                PhysicsBodyMutation{.body = body, .motion = PhysicsMotionType::Dynamic, .mass = PhysicsMass{2.0F}});
        REQUIRE(world->QueueStructuralCommand(command).HasValue());
        REQUIRE(world->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());

        command.order.simulationTick = 2;
        PhysicsMotionSafety safety;
        safety.linearDampingPerSecond = 1.5F;
        safety.lockedAxes = PhysicsAxisLock::RotationX;
        command.bodyMutation = PhysicsBodyMutation{.body = body,
                                                   .mass = PhysicsMass{3.0F},
                                                   .motionSafety = safety,
                                                   .linearVelocity = Math::Vec3{1.0F, 0.0F, 0.0F}};
        REQUIRE(world->QueueStructuralCommand(command).HasValue());
        REQUIRE(world->AdvanceFixedTick({.simulationTick = 2, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());
        const auto changed = world->ReadSceneBodyPolicy(body).Value();
        REQUIRE(std::get<PhysicsMass>(changed.mass).kilograms == 3.0F);
        REQUIRE(changed.motionSafety.linearDampingPerSecond == 1.5F);
        REQUIRE(changed.linearVelocity.x == 1.0F);
        const auto changedNative = world->ReadSceneBodyReconciliation(body).Value();
        REQUIRE(changedNative.observedMassKilograms.has_value());
        REQUIRE(*changedNative.observedMassKilograms > 2.99F);
        REQUIRE(*changedNative.observedMassKilograms < 3.01F);
        REQUIRE(changedNative.state.linearVelocity.x > 0.0F);

        command.order.simulationTick = 3;
        command.bodyMutation = PhysicsBodyMutation{.body = body, .wake = PhysicsBodyWakePolicy::Wake};
        REQUIRE(world->QueueStructuralCommand(command).HasValue());
        REQUIRE(world->AdvanceFixedTick({.simulationTick = 3, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());
        REQUIRE(world->ReadSceneBodyReconciliation(body).Value().state.activity == PhysicsBodyActivity::Awake);

        command.order.simulationTick = 4;
        command.bodyMutation = PhysicsBodyMutation{.body = body, .motion = PhysicsMotionType::Static};
        REQUIRE(world->QueueStructuralCommand(command).HasValue());
        REQUIRE(world->AdvanceFixedTick({.simulationTick = 4, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());
        const auto stopped = world->ReadSceneBodyPolicy(body).Value();
        REQUIRE(stopped.motion == PhysicsMotionType::Static);
        REQUIRE(std::holds_alternative<PhysicsNoMass>(stopped.mass));
        REQUIRE(world->ReadSceneBodyReconciliation(body).Value().observedMotion == PhysicsMotionType::Static);
    }

    TEST_CASE("Canonical body mutation clears kinematic velocity on newly locked translation and rotation axes",
              "[physics][native][mutation]") {
        auto fixture = CreateMutationFixture(874);
        auto &world = fixture.world;
        const BodyHandle body = fixture.body;
        PhysicsStructuralCommand command = MakeMutationCommand(body, 1,
                                                               PhysicsBodyMutation{.body = body,
                                                                                   .motion = PhysicsMotionType::Kinematic,
                                                                                   .linearVelocity = Math::Vec3{1.0F, 0.0F, 0.0F},
                                                                                   .angularVelocity = Math::Vec3{0.0F, 1.0F, 0.0F}});
        REQUIRE(world->QueueStructuralCommand(command).HasValue());
        REQUIRE(world->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());
        const auto before = world->ReadSceneBodyReconciliation(body).Value();
        REQUIRE(before.state.linearVelocity.x > 0.0F);
        REQUIRE(before.state.angularVelocity.y > 0.0F);

        command.order.simulationTick = 2;
        PhysicsMotionSafety safety;
        safety.lockedAxes = PhysicsAxisLock::TranslationX | PhysicsAxisLock::RotationY;
        command.bodyMutation = PhysicsBodyMutation{.body = body, .motionSafety = safety};
        REQUIRE(world->QueueStructuralCommand(command).HasValue());
        REQUIRE(world->AdvanceFixedTick({.simulationTick = 2, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());
        const auto after = world->ReadSceneBodyReconciliation(body).Value();
        REQUIRE(after.policy.motionSafety.lockedAxes == safety.lockedAxes);
        REQUIRE(after.state.linearVelocity.x == 0.0F);
        REQUIRE(after.state.angularVelocity.y == 0.0F);
        REQUIRE(after.state.pose.translation.x == before.state.pose.translation.x);
        REQUIRE(after.state.pose.rotation.x == before.state.pose.rotation.x);
        REQUIRE(after.state.pose.rotation.y == before.state.pose.rotation.y);
        REQUIRE(after.state.pose.rotation.z == before.state.pose.rotation.z);
        REQUIRE(after.state.pose.rotation.w == before.state.pose.rotation.w);
    }

    TEST_CASE("Canonical body mutation rejects unsupported policies without publication", "[physics][native][mutation][lifecycle]") {
        auto fixture = CreateMutationFixture(866);
        auto &world = fixture.world;
        const ShapeHandle box = fixture.box;
        const BodyHandle body = fixture.body;
        const ShapeHandle plane = world->CreateSceneShape(PhysicsStaticPlaneShape{}).Value();
        PhysicsStructuralCommand command = MakeMutationCommand(body, 1,
                                                               PhysicsBodyMutation{.body = body,
                                                                                   .shape = plane,
                                                                                   .motion = PhysicsMotionType::Dynamic,
                                                                                   .mass = PhysicsMass{2.0F}});
        Test::RequireError(world->QueueStructuralCommand(command), PhysicsErrors::ShapeMotionUnsupported);
        REQUIRE(world->PublishedTick().publicationRevision == 0);
        command.bodyMutation = PhysicsBodyMutation{.body = body, .linearVelocity = Math::Vec3{1.0F, 0.0F, 0.0F}};
        Test::RequireError(world->QueueStructuralCommand(command), PhysicsErrors::DescriptorInvalid);
        command.bodyMutation = PhysicsBodyMutation{.body = body, .wake = PhysicsBodyWakePolicy::Wake};
        Test::RequireError(world->QueueStructuralCommand(command), PhysicsErrors::OperationUnsupported);
        PhysicsMotionSafety lockedSafety;
        lockedSafety.lockedAxes = PhysicsAxisLock::All;
        command.bodyMutation = PhysicsBodyMutation{.body = body,
                                                   .motion = PhysicsMotionType::Dynamic,
                                                   .mass = PhysicsMass{2.0F},
                                                   .motionSafety = lockedSafety};
        Test::RequireError(world->QueueStructuralCommand(command), PhysicsErrors::DescriptorInvalid);
        PhysicsMotionSafety unsupportedSafety;
        unsupportedSafety.maximumDepenetrationSpeed = 10.0F;
        command.bodyMutation = PhysicsBodyMutation{.body = body, .motionSafety = unsupportedSafety};
        Test::RequireError(world->QueueStructuralCommand(command), PhysicsErrors::OperationUnsupported);
    }

    TEST_CASE("Canonical body mutation rejects foreign and stale identities or unreserved motion storage",
              "[physics][native][mutation][lifecycle]") {
        auto fixture = CreateMutationFixture(870);
        auto &world = fixture.world;
        const BodyHandle body = fixture.body;
        const ShapeHandle box = fixture.box;
        const ShapeHandle plane = world->CreateSceneShape(PhysicsStaticPlaneShape{}).Value();
        PhysicsStructuralCommand command =
            MakeMutationCommand(body, 1, PhysicsBodyMutation{.body = body, .motion = PhysicsMotionType::Kinematic});
        command.bodyMutation =
            PhysicsBodyMutation{.body = BodyHandle{PhysicsWorldId::Create(900).Value(), body.slot}, .motion = PhysicsMotionType::Kinematic};
        Test::RequireError(world->QueueStructuralCommand(command), PhysicsErrors::HandleWorldMismatch);
        const BodyHandle absent{world->Identity(), {body.slot.index + 1, 1}};
        command.order.targetIdentity = static_cast<std::uint64_t>(absent.slot.index) + 1;
        command.bodyMutation->body = absent;
        Test::RequireError(world->QueueStructuralCommand(command), PhysicsErrors::HandleStale);
        command.order.targetIdentity = static_cast<std::uint64_t>(body.slot.index) + 1;
        command.bodyMutation->body = body;
        PhysicsBodyDescriptor staticPlane;
        staticPlane.shape = plane;
        staticPlane.mass = PhysicsNoMass{};
        const BodyHandle planeBody = world->CreateSceneBody({staticPlane, false}).Value();
        command.order.targetIdentity = static_cast<std::uint64_t>(planeBody.slot.index) + 1;
        command.bodyMutation =
            PhysicsBodyMutation{.body = planeBody, .shape = box, .motion = PhysicsMotionType::Dynamic, .mass = PhysicsMass{2.0F}};
        Test::RequireError(world->QueueStructuralCommand(command), PhysicsErrors::OperationUnsupported);
    }

    TEST_CASE("Canonical body mutation respects owner thread and world lifecycle", "[physics][native][mutation][lifecycle]") {
        auto fixture = CreateMutationFixture(872);
        auto &world = fixture.world;
        const BodyHandle body = fixture.body;
        PhysicsStructuralCommand command =
            MakeMutationCommand(body, 1, PhysicsBodyMutation{.body = body, .motion = PhysicsMotionType::Kinematic});
        bool foreignRejected = false;
        bool foreignReadRejected = false;
        std::thread foreign([&] {
            foreignRejected =
                world->QueueStructuralCommand(command).ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
            foreignReadRejected =
                world->ReadSceneBodyReconciliation(body).ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
        });
        foreign.join();
        REQUIRE(foreignRejected);
        REQUIRE(foreignReadRejected);
        REQUIRE(world->Reset().HasValue());
        Test::RequireError(world->QueueStructuralCommand(command), PhysicsErrors::InvalidState);
        REQUIRE(world->Activate(PhysicsWorldId::Create(873).Value()).HasValue());
        Test::RequireError(world->ReadSceneBodyPolicy(body), PhysicsErrors::HandleWorldMismatch);
        fixture.runtime->Shutdown();
        Test::RequireError(world->QueueStructuralCommand(command), PhysicsErrors::InvalidState);
        Test::RequireError(world->ReadSceneBodyReconciliation(body), PhysicsErrors::InvalidState);
        Test::RequireError(world->AdvanceFixedTick(
                               {.simulationTick = 1, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)}),
                           PhysicsErrors::InvalidState);
        REQUIRE(world->UnloadScene().HasValue());
        Test::RequireError(world->QueueStructuralCommand(command), PhysicsErrors::InvalidState);
    }

#endif
}  // namespace Horo::Physics
