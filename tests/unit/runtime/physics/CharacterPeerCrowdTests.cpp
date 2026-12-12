#include "CharacterWorldTestHelpers.h"
#include "internal/CharacterSceneFixedAccess.h"

#include <algorithm>
#include <array>

namespace Horo::Character {
    namespace {
        using namespace TestDetail;
        using Access = Detail::CharacterSceneFixedAccess;

        TEST_CASE("A packed chain longer than the peer pass budget stops locally and releases next tick", "[physics][character][peer]") {
            // Controller zero moves away. The remaining touching capsules follow an idle leader.
            constexpr std::size_t count = 64;
            for (const bool reverse : {false, true}) {
                CAPTURE(reverse);
                auto world = PreparedWorld(count);
                std::array<Detail::CharacterPeerBinding, count> peers{};
                auto descriptor = ControllerDescriptor(world->Descriptor());
                descriptor.gravity = {};
                for (std::size_t n = 0; n < count; ++n) {
                    const auto i = reverse ? count - 1 - n : n;
                    descriptor.collisionRootPosition = {static_cast<float>(i), 0, 0};
                    peers[i] = {i + 1, world->CreateController(descriptor).Value()};
                }
                REQUIRE(world->Activate().HasValue());
                OverlapProbe probe;
                for (const auto &peer : peers) {
                    probe.calls = 0;
                    REQUIRE(world->SpawnController(peer.controller, probe.Context(world->Descriptor())).HasValue());
                }
                auto roster = peers;
                if (reverse)
                    std::ranges::reverse(roster);
                const auto stage = [&](std::uint64_t tick, std::uint64_t attempt) {
                    return Access::Stage(*world, {tick, attempt},
                                         {.delta = Duration::FromNanoseconds(100'000'000),
                                          .query = probe.Context(world->Descriptor(), tick),
                                          .peers = roster});
                };
                for (std::uint64_t tick : {1U, 2U}) {
                    const auto moving = tick == 1 ? count - 1 : count;
                    for (std::size_t n = 0; n < moving; ++n) {
                        const auto i = reverse ? moving - 1 - n : n;
                        auto command = Movement(peers[i].controller, tick, tick);
                        command.desiredVelocityMetersPerSecond = Math::Vec3{i == 0 ? -10.F : 10.F, 0, 0};
                        REQUIRE(world->QueueMovementCommand(command).HasValue());
                    }
                    if (tick == 1) {
                        REQUIRE(stage(1, 1).HasValue());
                        Access::Abort(*world, {1, 1});
                        CHECK(world->PublishedTick().completedTick == 0);
                        CHECK(world->ControllerTransform(peers[0].controller).Value().position == Math::Vec3{});
                    }
                    REQUIRE(stage(tick, tick + 1).HasValue());
                    Access::Commit(*world, {tick, tick + 1});
                    for (std::size_t i = 0; i < moving; ++i) {
                        CAPTURE(tick, i);
                        const auto movement = world->ControllerLocomotionSnapshot(peers[i].controller).Value().movement;
                        const bool blocked = tick == 1 && i != 0;
                        const float x = i == 0 ? -static_cast<float>(tick) : static_cast<float>(i) + (blocked ? 0.F : 1.F);
                        CHECK(movement.finalPosition == Math::Vec3{x, 0, 0});
                        CHECK(movement.collisions == (blocked ? CharacterCollisionFlags::Sides : CharacterCollisionFlags::None));
                        CHECK(movement.contactCount == 0);
                    }
                }
            }
        }
    }  // namespace
}  // namespace Horo::Character
