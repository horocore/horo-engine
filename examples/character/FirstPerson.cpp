#include "Horo/Physics/CharacterWorld.h"
#include "Horo/Physics/PhysicsErrors.h"
#include "Horo/Physics/PhysicsWorld.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>

namespace {
    using namespace Horo;
    using namespace Horo::Character;
    using namespace Horo::Physics;

    constexpr std::uint64_t Scene = 1;
    constexpr auto Quantum = Duration::FromNanoseconds(16'666'667);
    constexpr float Wall = 2.0F;

    /** @brief Report a typed setup or simulation failure before accessing the result. */
    bool Accepted(const auto &result) {
        if (result.HasValue())
            return true;
        std::cerr << result.ErrorValue().code.Value() << " " << result.ErrorValue().message << '\n';
        return false;
    }

    /** @brief A level floor and a vertical wall with the same explicit collision and query policy as the player. */
    bool BuildRoom(PhysicsWorld &physics, CharacterControllerDescriptor &player) {
        const auto layer = CollisionLayerId::Parse("ec484a15-22e8-4547-bf5d-704d93e8367d");
        const auto profile = CollisionProfileId::Parse("a3d92fa7-3735-4d3e-80f3-6cd1fde89692");
        const auto channel = PhysicsQueryChannelId::Parse("48646d67-2112-4ac7-ae15-ed2a456ff761");
        const auto material = Assets::AssetId::Parse("b4de602a-66a3-4fdb-bff8-b4788fac263f");
        if (!Accepted(layer) || !Accepted(profile) || !Accepted(channel) || !Accepted(material))
            return false;
        player.collisionProfile = profile.Value();
        player.queryChannel = channel.Value();
        player.defaultMaterial = {material.Value(), 1, PhysicsMaterialSlotId::FromValue(1)};
        const std::array planes{PhysicsStaticPlaneShape{{0, 1, 0}, 0}, PhysicsStaticPlaneShape{{0, 0, -1}, -Wall}};
        for (const auto &plane : planes) {
            if (!Accepted(physics.CreateQueryFixture(
                    {.shape = plane, .layer = layer.Value(), .profile = player.collisionProfile, .channel = player.queryChannel})))
                return false;
        }
        return true;
    }

    /** @brief The camera consumes a committed transform. The controller alone owns the collision root. */
    Math::Vec3 Eye(const CharacterTransformPublication &pose) {
        return pose.position + pose.up * 0.55F;
    }

    /** @brief Feed one tick of local forward intent at a time and verify the stop at the wall. */
    bool Walk(PhysicsWorld &physics, CharacterWorld &world, CharacterControllerHandle player, float radius, float skin) {
        // Tick 52 stops just short of the wall. The next cast cannot move the player backwards to restore skin.
        constexpr float metersPerTick = 2.0F / 60.0F;
        const float touch = Wall - radius;
        const float lastClear = (std::ceil(touch / metersPerTick) - 1) * metersPerTick;
        const float stop = std::max(lastClear, touch - skin);
        CharacterPhysicsQueryAdapter adapter(physics);
        const auto query = [&](std::uint64_t tick) {
            const auto &owner = world.Descriptor();
            return adapter.Context({owner.sceneGeneration, owner.identity, owner.physicsWorld, owner.collisionFilterGeneration,
                                    owner.originGeneration, tick, owner.physicsSnapshotRevision});
        };
        if (!Accepted(world.SpawnController(player, query(0))))
            return false;
        for (std::uint64_t tick = 1; tick <= 120; ++tick) {
            const auto previous = world.ControllerTransform(player);
            if (!Accepted(previous))
                return false;
            CharacterMovementRequest command{.controller = player, .tick = tick, .sequence = tick};
            command.desiredVelocityMetersPerSecond = previous.Value().heading.Rotate({0, 0, 2});
            if (!Accepted(world.QueueMovementCommand(command)) ||
                !Accepted(world.AdvanceFixedTick({.tick = tick, .sceneGeneration = Scene, .fixedDelta = Quantum, .query = query(tick)})))
                return false;
            const auto state = world.ControllerLocomotionSnapshot(player);
            if (!Accepted(state))
                return false;
            const auto eye = Eye(state.Value().transform);
            const auto expected = std::min(stop, static_cast<float>(tick) * metersPerTick);
            if (!state.Value().movement.grounded || !Math::IsFinite(eye) || std::abs(eye.z - expected) > 0.002F ||
                std::abs(eye.y - 1.32F) > 0.002F) {
                std::cerr << "Unexpected camera pose at tick " << tick << " (" << eye.x << ", " << eye.y << ", " << eye.z << ")\n";
                return false;
            }
            if (eye.z > touch || (tick >= 53 && state.Value().movement.achievedVelocityMetersPerSecond.z != 0.F))
                return false;
            if (tick % 30 == 0)
                std::cout << "tick " << tick << "  eye height " << eye.y << " m  forward " << eye.z << " m\n";
        }
        return true;
    }

    /** @brief Prepare a complete room on a private owner and publish no controller if setup fails. */
    bool Run(PhysicsRuntime &runtime) {
        PhysicsWorldSettingsDescriptor settings;
        settings.world.capacity = {16, 32, 16, 4096};
        settings.budgets.maximumContactPairs = 32;
        settings.budgets.maximumContactConstraints = 16;
        settings.budgets.maximumInFlightPairs = 8;
        settings.budgets.scratchBytes = 1024 * 1024;
        const auto captured = PhysicsWorldSettings::Capture(settings);
        const auto identity = runtime.IssueWorldIdentity();
        if (!Accepted(captured) || !Accepted(identity))
            return false;
        auto room = runtime.PrepareWorld(captured.Value());
        if (!Accepted(room) || !Accepted(room.Value()->Activate(identity.Value())))
            return false;
        auto &physics = *room.Value();
        CharacterControllerDescriptor player;
        if (!BuildRoom(physics, player) ||
            !Accepted(physics.AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = Scene, .fixedDelta = Quantum})))
            return false;

        // Both planes remain static. All 120 Character ticks query this one immutable Physics publication.
        CharacterWorldSettingsDescriptor config;
        config.capacities.maximumControllers = 1;
        const auto limits = CharacterWorldSettings::Capture(config);
        if (!Accepted(limits))
            return false;
        auto prepared =
            CharacterWorld::Prepare({Scene, physics.Identity(), 1, 1, physics.PublishedTick().publicationRevision}, limits.Value());
        if (!Accepted(prepared))
            return false;
        auto &world = *prepared.Value();
        player.sceneGeneration = Scene;
        player.physicsWorld = physics.Identity();
        player.characterWorld = world.Descriptor().identity;
        player.capsule = {0.25F, 0.5F};
        player.collisionRootPosition = {0, 0.77F, 0};
        const auto controller = world.CreateController(player);
        if (!Accepted(controller) || !Accepted(world.Activate()))
            return false;
        const bool reached = Walk(physics, world, controller.Value(), player.capsule.radiusMeters, player.skinWidthMeters);
        world.Shutdown();
        physics.Shutdown();
        return reached && world.ControllerTransform(controller.Value()).HasError();
    }
}  // namespace

int main() {
    auto runtime = Horo::Physics::PhysicsRuntime::Create(Horo::Physics::PhysicsRuntimeMode::Canonical);
    if (!Accepted(runtime))
        return runtime.ErrorValue().code.Value() == Horo::Physics::PhysicsErrors::CapabilityUnavailable.code.Value() ? 77 : 1;
    return Run(*runtime.Value()) && Run(*runtime.Value()) ? 0 : 1;
}
