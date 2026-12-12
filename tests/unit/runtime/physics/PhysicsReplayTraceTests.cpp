#include "PhysicsReplayTrace.h"
#include "PhysicsStateWorldTestSupport.h"

namespace Horo::Physics::StateTest {
    namespace {
        PhysicsStructuralCommand Velocity(BodyHandle body, std::uint64_t tick, std::uint64_t sequence) {
            return {.order = {.simulationTick = tick,
                              .worldGeneration = body.world.Value(),
                              .sceneGeneration = 7,
                              .targetKind = PhysicsCommandTargetKind::Body,
                              .targetIdentity = body.slot.index + 1ULL,
                              .commandKind = PhysicsStructuralCommandKind::Change,
                              .source = Take(PhysicsCommandSourceId::Create(3)),
                              .sourceSequence = sequence},
                    .bodyMutation = PhysicsBodyMutation{.body = body, .linearVelocity = Math::Vec3{0, 2, 0}}};
        }

        PhysicsStateSnapshotLease AdvanceFrame(WorldFixture &fixture, std::span<const PhysicsStructuralCommand> commands) {
            for (const auto &command : commands)
                REQUIRE(Take(fixture.world->QueueStructuralCommand(command)).status == PhysicsCommandAdmissionStatus::Deferred);
            fixture.Advance();
            return fixture.Capture();
        }
    }  // namespace

    TEST_CASE("Canonical replay reports the first divergent tick and stable body property", "[physics][native][state][replay]") {
        WorldFixture fixture;
        static_cast<void>(fixture.Configure());
        const auto initial = fixture.Capture();
        const auto start = initial->World().completedTick;
        PhysicsReplayTrace<2, 2> trace;
        for (std::uint64_t tick = start + 1; tick <= start + 2; ++tick) {
            const std::array commands{Velocity(fixture.bodies[2].body, tick, 2), Velocity(fixture.bodies[1].body, tick, 1)};
            const auto snapshot = AdvanceFrame(fixture, commands);
            auto duplicate = commands;
            duplicate[1].order.sourceSequence = duplicate[0].order.sourceSequence;
            Test::RequireError(trace.Record(snapshot, duplicate), PhysicsErrors::CommandOrderInvalid);
            Check(trace.Record(snapshot, commands));
            if (tick == start + 1)
                Test::RequireError(trace.Record(snapshot, commands), PhysicsErrors::CommandOrderInvalid);
            else
                Test::RequireError(trace.Record(snapshot, commands), PhysicsErrors::CapacityExceeded);
        }

        auto restore = Take(fixture.world->PrepareStateRestore(initial));
        Check(restore.ValidatePublication());
        restore.Publish();
        SECTION("Reversing producer order yields identical canonical bytes") {
            const auto difference = trace.Compare([&](std::uint64_t tick, std::span<const PhysicsStructuralCommand> commands) {
                REQUIRE(tick == fixture.world->PublishedTick().completedTick + 1);
                REQUIRE(commands.size() == 2);
                REQUIRE(PhysicsCommandOrderLess(commands[0].order, commands[1].order));
                return AdvanceFrame(fixture, commands);
            });
            if (difference)
                FAIL("tick " << difference->tick << " body " << difference->body << " field " << difference->property);
        }
        SECTION("A changed second input identifies the first affected body") {
            const auto difference = trace.Compare([&](std::uint64_t tick, std::span<const PhysicsStructuralCommand> commands) {
                std::array changed{commands[0], commands[1]};
                if (tick == start + 2)
                    for (auto &command : changed)
                        if (command.bodyMutation->body == fixture.bodies[2].body)
                            command.bodyMutation->linearVelocity = Math::Vec3{3, 2, 0};
                return AdvanceFrame(fixture, changed);
            });
            REQUIRE(difference.has_value());
            CHECK(difference->tick == start + 2);
            CHECK(difference->body == fixture.bodies[2].id);
            CHECK(difference->property == "centerOfMass");
        }
        SECTION("Missing captures stop immediately without borrowing invalid storage") {
            unsigned calls{};
            const auto difference = trace.Compare([&](auto, auto) {
                ++calls;
                return PhysicsStateSnapshotLease{};
            });
            REQUIRE(difference.has_value());
            CHECK(difference->tick == start + 1);
            CHECK(difference->property == "capture");
            CHECK(calls == 1);
        }
    }

    TEST_CASE("Replay trace rejects invalid leases and oversized inputs before retention", "[physics][native][state][replay]") {
        WorldFixture fixture;
        PhysicsReplayTrace<1, 1> trace;
        Test::RequireError(trace.Record({}, {}), PhysicsErrors::InvalidState);
        static_cast<void>(fixture.Configure());
        const auto initial = fixture.Capture();
        const std::array<PhysicsStructuralCommand, 2> excessive{};
        Test::RequireError(trace.Record(initial, excessive), PhysicsErrors::CapacityExceeded);
        Check(trace.Record(initial, {}));
        // The trace may outlive its world. Runtime retirement drains only after the last snapshot reader exits.
        fixture.world.reset();
        const auto difference = trace.Compare([&](auto, auto) {
            return initial;
        });
        REQUIRE_FALSE(difference);
    }
}  // namespace Horo::Physics::StateTest
