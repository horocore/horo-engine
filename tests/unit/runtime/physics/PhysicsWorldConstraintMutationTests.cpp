#include "Horo/Physics/PhysicsWorld.h"
#include "PhysicsTestUtils.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>
#include <thread>
#include <utility>

namespace Horo::Physics {
    TEST_CASE("Null Physics refuses velocity drives before resolving a target", "[physics][constraint][velocity-drive]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Null).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8826).Value()).HasValue());
        Test::RequireError(world->ConfigureJointVelocityDrive({}, PhysicsSliderVelocityDrive{1, 1}), PhysicsErrors::CapabilityUnavailable);
    }

#if HORO_TEST_PHYSICS_NATIVE
    namespace {
        /** @brief Exercises cancellation and replacement at one occupied joint slot without an intermediate solver step. */
        void RebuildDrivenJoint(PhysicsWorld &world, const PhysicsConstraintDescriptor &joint, ConstraintHandle &resident,
                                const bool publish) {
            CAPTURE(publish);
            auto prepared = world.PrepareSceneGroup({}, {});
            REQUIRE(prepared.HasValue());
            auto batch = std::move(prepared).Value();
            REQUIRE(batch->PrepareRetirement({}, {}, std::array{resident}).HasValue());
            REQUIRE(batch->PrepareConstraints(std::array{joint}).HasValue());
            REQUIRE(batch->ValidatePublication().HasValue());
            REQUIRE(batch->Constraints().size() == 1);
            const auto candidate = batch->Constraints().front();
            REQUIRE(candidate != resident);
            const auto retired = publish ? resident : candidate;
            if (publish) {
                batch->Publish();
                resident = candidate;
            }
            batch.reset();
            Test::RequireError(world.DestroySceneConstraint(retired), PhysicsErrors::HandleStale);
            Test::RequireError(world.CreateSceneConstraint(joint), PhysicsErrors::CapacityExceeded);
        }

        /** @brief Records one driven trajectory under gravity, checking the two anchor frames after every fixed step. */
        auto DrivenJointTrajectory(PhysicsRuntime &runtime, const std::uint64_t identity, const bool rebuild) {
            CAPTURE(identity, rebuild);
            auto settings = Test::SmallWorldSettings().Values();
            settings.world.capacity.maximumConstraints = 1;
            auto world = runtime.PrepareWorld(PhysicsWorldSettings::Capture(settings).Value()).Value();
            REQUIRE(world->Activate(PhysicsWorldId::Create(identity).Value()).HasValue());
            PhysicsBodyDescriptor body;
            body.shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
            body.motion = PhysicsMotionType::Kinematic;
            body.linearVelocity = {1, 0, 0};
            body.angularVelocity = {0, 0.5F, 0};
            const auto driver = world->CreateSceneBody({body}).Value();
            const Math::Vec3 offset{2, 0, 0};
            body.motion = PhysicsMotionType::Dynamic;
            body.mass = PhysicsMass{1.0F};
            body.pose.translation = offset;
            body.linearVelocity = {};
            body.angularVelocity = {};
            const auto follower = world->CreateSceneBody({body}).Value();
            PhysicsConstraintDescriptor joint;
            joint.first = {driver, {offset, {}}};
            joint.second = PhysicsBodyAnchor{follower, {}};
            joint.parameters = PhysicsFixedConstraint{};
            auto resident = world->CreateSceneConstraint(joint).Value();
            std::array<Math::Vec3, 600> trajectory{};
            for (std::uint64_t tick = 1; tick <= trajectory.size(); ++tick) {
                CAPTURE(tick);
                if (rebuild && tick % 30 == 0)
                    RebuildDrivenJoint(*world, joint, resident, tick % 60 == 0);
                CAPTURE(resident.slot.index);
                REQUIRE(world
                            ->AdvanceFixedTick(
                                {.simulationTick = tick, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                            .HasValue());
                const auto driverState = world->ReadSceneBodyReconciliation(driver);
                const auto followerState = world->ReadSceneBodyReconciliation(follower);
                REQUIRE(driverState.HasValue());
                REQUIRE(followerState.HasValue());
                const auto &drive = driverState.Value().state.pose;
                const auto &follow = followerState.Value().state.pose;
                const auto anchor = drive.translation + drive.rotation.Rotate(offset);
                REQUIRE(Math::Length(follow.translation - anchor) < 0.005F);
                REQUIRE(Math::Length(follow.rotation.Rotate({1, 0, 0}) - drive.rotation.Rotate({1, 0, 0})) < 0.005F);
                REQUIRE(Math::Length(follow.rotation.Rotate({0, 1, 0}) - drive.rotation.Rotate({0, 1, 0})) < 0.005F);
                trajectory[tick - 1] = follow.translation;
            }
            REQUIRE(trajectory.back().x > 9.0F);
            REQUIRE(trajectory.back().z > 1.0F);
            REQUIRE(world->DestroySceneConstraint(resident).HasValue());
            return trajectory;
        }
    }  // namespace

    TEST_CASE("Driven fixed joint tracks the same loaded path through repeated rebuilds and cancellations",
              "[physics][native][constraint][driven]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        const auto uninterrupted = DrivenJointTrajectory(*runtime, 8860, false);
        const auto rebuilt = DrivenJointTrajectory(*runtime, 8861, true);
        for (std::size_t index{}; index < uninterrupted.size(); ++index) {
            CAPTURE(index);
            REQUIRE(Math::Length(uninterrupted[index] - rebuilt[index]) < 0.001F);
        }
    }

    TEST_CASE("Single-axis velocity drives cap motor impulse and keep hard limits active",
              "[physics][native][constraint][velocity-drive]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        for (const bool hinge : {false, true}) {
            CAPTURE(hinge);
            auto settings = Test::SmallWorldSettings().Values();
            settings.world.gravity = {};
            auto world = runtime->PrepareWorld(PhysicsWorldSettings::Capture(settings).Value()).Value();
            REQUIRE(world->Activate(PhysicsWorldId::Create(hinge ? 8821 : 8822).Value()).HasValue());
            PhysicsBodyDescriptor body;
            body.shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
            body.motion = PhysicsMotionType::Dynamic;
            body.mass = PhysicsMass{1};
            const auto endpoint = world->CreateSceneBody({body, false, PhysicsInitialBodyActivity::Sleeping}).Value();
            PhysicsConstraintDescriptor joint;
            joint.first.body = endpoint;
            if (hinge)
                joint.parameters = PhysicsHingeConstraint{-0.05F, 0.05F};
            else
                joint.parameters = PhysicsSliderConstraint{-0.05F, 0.05F};
            const auto handle = world->CreateSceneConstraint(joint).Value();
            const auto drive = [&](float target, float cap) -> PhysicsJointVelocityDrive {
                if (hinge)
                    return PhysicsHingeVelocityDrive{target, cap};
                return PhysicsSliderVelocityDrive{target, cap};
            };
            const auto speed = [&] {
                const auto state = world->ReadSceneBodyReconciliation(endpoint).Value().state;
                // With a world endpoint the coordinate measures the fixed frame relative to the moving first body.
                return hinge ? -state.angularVelocity.y : -state.linearVelocity.x;
            };
            const auto step = [&] {
                REQUIRE(world
                            ->AdvanceFixedTick({.simulationTick = world->PublishedTick().completedTick + 1,
                                                .sceneGeneration = 47,
                                                .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                            .HasValue());
            };
            REQUIRE(world->ReadSceneBodyReconciliation(endpoint).Value().state.activity == PhysicsBodyActivity::Sleeping);
            // A 1 kg unit cube has Iyy = 1/6 kg m^2. Both caps yield a 0.1 change of speed in 1/60 s.
            const float cap = hinge ? 1.0F : 6.0F;
            REQUIRE(world->ConfigureJointVelocityDrive(handle, drive(1, cap)).HasValue());
            for (float invalid : {0.0F, -1.0F, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 2.0e9F})
                Test::RequireError(world->ConfigureJointVelocityDrive(handle, drive(-1, invalid)), PhysicsErrors::DescriptorInvalid);
            for (float invalid :
                 {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), hinge ? -101.0F : -501.0F})
                Test::RequireError(world->ConfigureJointVelocityDrive(handle, drive(invalid, cap)), PhysicsErrors::DescriptorInvalid);
            step();
            CHECK(std::abs(speed() - 0.1F) < 0.001F);
            REQUIRE(world->ReadSceneJointState(handle).Value().coordinate > 0);
            REQUIRE(world->ConfigureJointVelocityDrive(handle, drive(-1, cap * 0.5F)).HasValue());
            step();
            CHECK(std::abs(speed() - 0.05F) < 0.001F);
            REQUIRE(world->ConfigureJointVelocityDrive(handle, std::nullopt).HasValue());
            step();
            CHECK(std::abs(speed() - 0.05F) < 0.001F);
            REQUIRE(world->ConfigureJointVelocityDrive(handle, drive(0, cap)).HasValue());
            step();
            CHECK(std::abs(speed()) < 0.001F);
            REQUIRE(world->ConfigureJointVelocityDrive(handle, drive(-0.5F, cap * 10)).HasValue());
            step();
            CHECK(std::abs(speed() + 0.5F) < 0.001F);
            for (int i = 0; i < 30; ++i)
                step();
            CHECK(std::abs(world->ReadSceneJointState(handle).Value().coordinate + 0.05F) < 0.01F);
        }
    }

    TEST_CASE("A capped two-body slider wakes both endpoints and rejects reentrant drive changes",
              "[physics][native][constraint][velocity-drive]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto settings = Test::SmallWorldSettings().Values();
        settings.world.gravity = {};
        auto world = runtime->PrepareWorld(PhysicsWorldSettings::Capture(settings).Value()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8825).Value()).HasValue());
        PhysicsBodyDescriptor body;
        body.shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        body.motion = PhysicsMotionType::Dynamic;
        body.mass = PhysicsMass{1};
        const auto first = world->CreateSceneBody({body, false, PhysicsInitialBodyActivity::Sleeping}).Value();
        body.pose.translation = {2, 0, 0};
        const auto second = world->CreateSceneBody({body, false, PhysicsInitialBodyActivity::Sleeping}).Value();
        PhysicsConstraintDescriptor joint;
        joint.first = {first, {{1, 0, 0}, {}}};
        joint.second = PhysicsBodyAnchor{second, {{-1, 0, 0}, {}}};
        joint.parameters = PhysicsSliderConstraint{};
        const auto handle = world->CreateSceneConstraint(joint).Value();
        REQUIRE(world->ConfigureJointVelocityDrive(handle, PhysicsSliderVelocityDrive{1, 6}).HasValue());
        for (const auto endpoint : {first, second})
            REQUIRE(world->ReadSceneBodyReconciliation(endpoint).Value().state.activity == PhysicsBodyActivity::Awake);

        struct Probe final {
            PhysicsWorld &owner;
            ConstraintHandle handle;
            bool rejected{};
        } probe{*world, handle};

        const auto observe = [](void *context, PhysicsTickPhase phase, std::uint64_t) noexcept {
            if (phase != PhysicsTickPhase::ApplyDeferredPreStep)
                return;
            auto &state = *static_cast<Probe *>(context);
            const auto update = state.owner.ConfigureJointVelocityDrive(state.handle, std::nullopt);
            state.rejected = update.HasError() && update.ErrorValue().code.Value() == PhysicsErrors::InvalidState.code.Value();
        };
        REQUIRE(world
                    ->AdvanceFixedTick({.simulationTick = 1,
                                        .sceneGeneration = 47,
                                        .fixedDelta = Duration::FromNanoseconds(16'666'667),
                                        .observer = {&probe, observe}})
                    .HasValue());
        CHECK(probe.rejected);
        const auto left = world->ReadSceneBodyReconciliation(first).Value().state.linearVelocity;
        const auto right = world->ReadSceneBodyReconciliation(second).Value().state.linearVelocity;
        CHECK(std::abs(left.x + 0.1F) < 0.001F);
        CHECK(std::abs(right.x - 0.1F) < 0.001F);
        CHECK(Math::Length(left + right) < 1.0e-5F);
    }

    TEST_CASE("Velocity drives reject wrong units and stale, foreign or unpublished owners",
              "[physics][native][constraint][velocity-drive]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8823).Value()).HasValue());
        PhysicsBodyDescriptor body;
        body.shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        body.motion = PhysicsMotionType::Dynamic;
        body.mass = PhysicsMass{1};
        PhysicsConstraintDescriptor joint;
        joint.first.body = world->CreateSceneBody({body}).Value();
        const PhysicsHingeVelocityDrive angular{1, 1};
        const PhysicsSliderVelocityDrive linear{1, 1};
        const auto fixed = world->CreateSceneConstraint(joint).Value();
        Test::RequireError(world->ConfigureJointVelocityDrive(fixed, angular), PhysicsErrors::OperationUnsupported);
        REQUIRE(world->DestroySceneConstraint(fixed).HasValue());
        joint.parameters = PhysicsSliderConstraint{};
        const auto slider = world->CreateSceneConstraint(joint).Value();
        Test::RequireError(world->ConfigureJointVelocityDrive(slider, angular), PhysicsErrors::DescriptorInvalid);
        REQUIRE(world->ConfigureJointVelocityDrive(slider, linear).HasValue());
        REQUIRE(world->DestroySceneConstraint(slider).HasValue());
        joint.parameters = PhysicsHingeConstraint{};
        const auto hinge = world->CreateSceneConstraint(joint).Value();
        Test::RequireError(world->ConfigureJointVelocityDrive(slider, linear), PhysicsErrors::HandleStale);
        Test::RequireError(world->ConfigureJointVelocityDrive(hinge, linear), PhysicsErrors::DescriptorInvalid);
        Test::RequireError(world->ConfigureJointVelocityDrive({}, angular), PhysicsErrors::HandleMalformed);
        auto stale = hinge;
        ++stale.slot.generation;
        Test::RequireError(world->ConfigureJointVelocityDrive(stale, angular), PhysicsErrors::HandleStale);
        auto foreign = hinge;
        foreign.world = PhysicsWorldId::Create(8824).Value();
        Test::RequireError(world->ConfigureJointVelocityDrive(foreign, angular), PhysicsErrors::HandleWorldMismatch);
        bool rejected{};
        std::thread worker([&] {
            auto result = world->ConfigureJointVelocityDrive(hinge, angular);
            rejected = result.HasError() && result.ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
        });
        worker.join();
        CHECK(rejected);
        {
            auto pending = world->PrepareSceneGroup({}, {}).Value();
            Test::RequireError(world->ConfigureJointVelocityDrive(hinge, angular), PhysicsErrors::InvalidState);
        }
        REQUIRE(world->ConfigureJointVelocityDrive(hinge, angular).HasValue());
        world->Shutdown();
        Test::RequireError(world->ConfigureJointVelocityDrive(hinge, std::nullopt), PhysicsErrors::InvalidState);
    }

    TEST_CASE("Fixed-joint breaks stage both channels exactly once before returning slots", "[physics][native][constraint][joint-break]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto settings = Test::SmallWorldSettings().Values();
        settings.world.capacity.maximumConstraints = 2;
        auto world = runtime->PrepareWorld(PhysicsWorldSettings::Capture(settings).Value()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8830).Value()).HasValue());
        const auto shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        PhysicsBodyDescriptor body;
        body.shape = shape;
        body.motion = PhysicsMotionType::Dynamic;
        body.mass = PhysicsMass{1};
        body.linearVelocity = {0, 5, 0};
        body.angularVelocity = {3, 0, 0};
        PhysicsConstraintDescriptor joint;
        joint.first.body = world->CreateSceneBody({body}).Value();
        const auto first = world->CreateSceneConstraint(joint).Value();
        body.pose.translation = {4, 0, 0};
        PhysicsConstraintDescriptor other;
        other.first.body = world->CreateSceneBody({body}).Value();
        other.second = PhysicsWorldAnchor{body.pose};
        const auto second = world->CreateSceneConstraint(other).Value();
        REQUIRE(world->ConfigureJointBreak(second, PhysicsJointBreakLimits{.torqueNewtonMeters = 0.01}).HasValue());
        REQUIRE(world->ConfigureJointBreak(first, PhysicsJointBreakLimits{0.01, 0.01}).HasValue());
        const auto step = [&](std::uint64_t tick) {
            REQUIRE(
                world
                    ->AdvanceFixedTick({.simulationTick = tick, .sceneGeneration = 47, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());
        };
        step(1);
        const auto publication = world->PublishedTick();
        std::array<PhysicsJointBreakEvent, 3> events{};
        Test::RequireError(world->ReadJointBreakEvents(publication, std::span{events}.first(1)), PhysicsErrors::CapacityExceeded);
        CHECK_FALSE(events[0].constraint.IsValid());
        REQUIRE(world->ReadJointBreakEvents(publication, events).Value() == 2);
        CHECK(events[0].constraint == first);
        CHECK(events[0].first == joint.first.body);
        CHECK_FALSE(events[0].second);
        CHECK(events[0].simulationTick == 1);
        CHECK(events[0].sceneGeneration == 47);
        CHECK(events[0].forceExceeded);
        CHECK(events[0].torqueExceeded);
        CHECK(events[0].forceNewtons > 1);
        CHECK(events[0].torqueNewtonMeters > 1);
        CHECK(events[1].constraint == second);
        CHECK_FALSE(events[1].forceExceeded);
        CHECK(events[1].torqueExceeded);
        CHECK_FALSE(events[2].constraint.IsValid());
        REQUIRE(world->ReadJointBreakEvents(publication, events).Value() == 2);
        Test::RequireError(world->DestroySceneConstraint(first), PhysicsErrors::HandleStale);
        Test::RequireError(world->ConfigureJointBreak(second, std::nullopt), PhysicsErrors::HandleStale);
        auto replacement = world->CreateSceneConstraint(joint).Value();
        CHECK(replacement != first);
        REQUIRE(world->CreateSceneConstraint(other).HasValue());
        step(2);
        Test::RequireError(world->ReadJointBreakEvents(publication, events), PhysicsErrors::QuerySnapshotStale);
        CHECK(world->ReadJointBreakEvents(world->PublishedTick(), events).Value() == 0);
        CHECK(events[0].constraint == first);
        REQUIRE(world->DestroySceneConstraint(replacement).HasValue());
        world->Shutdown();
        Test::RequireError(world->ReadJointBreakEvents(publication, events), PhysicsErrors::InvalidState);
        CHECK(events[1].constraint == second);
    }

    TEST_CASE("Joint monitoring retains a valid policy across invalid edits and rejects detached or foreign access",
              "[physics][native][constraint][joint-break]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8831).Value()).HasValue());
        PhysicsBodyDescriptor body;
        body.shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        body.motion = PhysicsMotionType::Dynamic;
        body.mass = PhysicsMass{1};
        PhysicsConstraintDescriptor joint;
        joint.first.body = world->CreateSceneBody({body}).Value();
        const auto handle = world->CreateSceneConstraint(joint).Value();
        const PhysicsJointBreakLimits limit{.forceNewtons = 1};
        REQUIRE(world->ConfigureJointBreak(handle, limit).HasValue());
        for (const double value : {0.0, -1.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()})
            Test::RequireError(world->ConfigureJointBreak(handle, PhysicsJointBreakLimits{.torqueNewtonMeters = value}),
                               PhysicsErrors::DescriptorInvalid);
        Test::RequireError(world->ConfigureJointBreak(handle, PhysicsJointBreakLimits{}), PhysicsErrors::DescriptorInvalid);
        auto foreign = handle;
        foreign.world = PhysicsWorldId::Create(8832).Value();
        Test::RequireError(world->ConfigureJointBreak(foreign, limit), PhysicsErrors::HandleWorldMismatch);
        bool rejected{};
        std::thread worker([&] {
            const auto update = world->ConfigureJointBreak(handle, std::nullopt);
            rejected = update.HasError() && update.ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
        });
        worker.join();
        CHECK(rejected);
        {
            auto pending = world->PrepareSceneGroup({}, {}).Value();
            Test::RequireError(world->ConfigureJointBreak(handle, std::nullopt), PhysicsErrors::InvalidState);
        }
        SECTION("A fixed body under gravity crosses the retained 1 N threshold") {
            REQUIRE(
                world->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 47, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());
            std::array<PhysicsJointBreakEvent, 1> event{};
            REQUIRE(world->ReadJointBreakEvents(world->PublishedTick(), event).Value() == 1);
            CHECK(event[0].forceNewtons > 9);
            CHECK(event[0].forceNewtons < 11);
        }
        SECTION("Disarming preserves the joint") {
            REQUIRE(world->ConfigureJointBreak(handle, std::nullopt).HasValue());
            REQUIRE(
                world->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 47, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());
            REQUIRE(world->ReadJointBreakEvents(world->PublishedTick(), {}).Value() == 0);
            REQUIRE(world->DestroySceneConstraint(handle).HasValue());
        }
        SECTION("Other joint families do not inherit fixed-joint units") {
            REQUIRE(world->DestroySceneConstraint(handle).HasValue());
            joint.parameters = PhysicsHingeConstraint{};
            const auto hinge = world->CreateSceneConstraint(joint).Value();
            Test::RequireError(world->ConfigureJointBreak(hinge, limit), PhysicsErrors::OperationUnsupported);
        }
    }

    TEST_CASE("Fixed-joint monitoring reserves a complete worst-case event batch before admitting another arm",
              "[physics][native][constraint][joint-break]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto settings = Test::SmallWorldSettings().Values();
        constexpr auto limit = PhysicsWorld::MaximumBreakableJoints;
        settings.world.capacity.maximumConstraints = limit + 1;
        auto world = runtime->PrepareWorld(PhysicsWorldSettings::Capture(settings).Value()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8833).Value()).HasValue());
        PhysicsBodyDescriptor body;
        body.shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        body.motion = PhysicsMotionType::Dynamic;
        body.mass = PhysicsMass{1};
        PhysicsConstraintDescriptor joint;
        joint.first.body = world->CreateSceneBody({body}).Value();
        const PhysicsJointBreakLimits threshold{.forceNewtons = 1};
        std::array<ConstraintHandle, limit + 1> joints{};
        for (auto &handle : joints)
            handle = world->CreateSceneConstraint(joint).Value();
        for (auto handle : std::span{joints}.first(limit))
            REQUIRE(world->ConfigureJointBreak(handle, threshold).HasValue());
        Test::RequireError(world->ConfigureJointBreak(joints.back(), threshold), PhysicsErrors::CapacityExceeded);
        REQUIRE(world->ConfigureJointBreak(joints.front(), threshold).HasValue());
        REQUIRE(world->DestroySceneConstraint(joints.front()).HasValue());
        REQUIRE(world->ConfigureJointBreak(joints.back(), threshold).HasValue());
        REQUIRE(world->ConfigureJointBreak(joints.back(), std::nullopt).HasValue());
    }

    TEST_CASE("Multi-axis joints constrain actual motion and retire exact handles", "[physics][native][constraint][multi-axis]") {
        auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
        auto world = runtime->PrepareWorld(Test::SmallWorldSettings()).Value();
        REQUIRE(world->Activate(PhysicsWorldId::Create(8810).Value()).HasValue());
        PhysicsBodyDescriptor body;
        body.shape = world->CreateSceneShape(PhysicsBoxShape{}).Value();
        body.motion = PhysicsMotionType::Dynamic;
        body.mass = PhysicsMass{1.0F};
        body.linearVelocity = {2, 0, 2};
        body.angularVelocity = {2, 0, 0};
        const auto moving = world->CreateSceneBody({body}).Value();
        PhysicsConstraintDescriptor joint;
        joint.first.body = moving;
        const auto simulate = [&] {
            for (std::uint64_t tick = 1; tick <= 30; ++tick) {
                REQUIRE(world
                            ->AdvanceFixedTick(
                                {.simulationTick = tick, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                            .HasValue());
            }
            return world->ReadSceneBodyReconciliation(moving).Value().state.pose;
        };

        SECTION("Cone twist pins the anchors and limits rotation about X") {
            joint.parameters = PhysicsConeTwistConstraint{0.25F, 0.4F, -0.2F, 0.2F};
            const auto handle = world->CreateSceneConstraint(joint).Value();
            Test::RequireError(world->ReadSceneJointState(handle), PhysicsErrors::OperationUnsupported);
            const auto pose = simulate();
            CHECK(Math::Length(pose.translation) < 0.01F);
            CHECK(std::abs(pose.rotation.x) > 0.01F);
            CHECK(std::abs(pose.rotation.x) < 0.13F);
            REQUIRE(world->DestroySceneConstraint(handle).HasValue());
            Test::RequireError(world->DestroySceneConstraint(handle), PhysicsErrors::HandleStale);
        }

        SECTION("Prepared six-DOF joint frees X, locks Y and brackets Z") {
            PhysicsSixDofConstraint axes;
            axes.translationMeters[0] = {PhysicsAxisMotion::Free};
            axes.translationMeters[2] = {PhysicsAxisMotion::Limited, -0.2F, 0.2F};
            axes.rotationRadians[1] = {PhysicsAxisMotion::Limited, -0.6F, 0.3F};
            joint.parameters = axes;
            auto group = world->PrepareSceneGroup({}, {}).Value();
            REQUIRE(group->PrepareConstraints(std::array{joint}).HasValue());
            REQUIRE(group->ValidatePublication().HasValue());
            const auto handle = group->Constraints().front();
            group->Publish();
            const auto pose = simulate();
            // The first anchor rotates with the body. Project the world anchor into that frame.
            const auto displacement = pose.rotation.Inverse().Rotate(-pose.translation);
            CHECK(displacement.x < -0.8F);
            CHECK(std::abs(displacement.y) < 0.01F);
            CHECK(displacement.z < -0.01F);
            CHECK(displacement.z > -0.24F);
            CHECK(std::abs(pose.rotation.x) < 0.01F);
            REQUIRE(world->DestroySceneConstraint(handle).HasValue());
            Test::RequireError(world->ReadSceneJointState(handle), PhysicsErrors::HandleStale);
        }
    }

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
