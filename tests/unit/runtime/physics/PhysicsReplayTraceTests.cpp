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

    TEST_CASE("Same-topology resimulation publishes only the final canonical tick", "[physics][native][state][resimulate]") {
        WorldFixture fixture;
        static_cast<void>(fixture.Configure(4));
        const auto initial = fixture.Capture();
        const auto tick = initial->World().completedTick;
        std::array first{Velocity(fixture.bodies[1].body, tick + 1, 1), Velocity(fixture.bodies[2].body, tick + 1, 2)};
        std::array last{Velocity(fixture.bodies[1].body, tick + 3, 1)};
        std::array frames{PhysicsResimulationFrame{tick + 1, first}, PhysicsResimulationFrame{tick + 2, {}},
                          PhysicsResimulationFrame{tick + 3, last}};
        PhysicsResimulationRequest request{7, Duration::FromNanoseconds(16'666'667), 3, frames};
        for (const auto &frame : frames)
            static_cast<void>(AdvanceFrame(fixture, frame.commands));
        const auto expected = fixture.Capture();
        fixture.Advance();
        const auto live = fixture.Capture();
        const auto before = fixture.world->PublishedTick();
        const auto unchanged = [&] {
            REQUIRE(SamePublication(fixture.world->PublishedTick(), before));
            const auto stillLive = fixture.Capture();
            REQUIRE(ComputeSha256(stillLive->Bytes()) == ComputeSha256(live->Bytes()));
        };

        SECTION("Missing, out-of-order and over-budget history never starts a live rewind") {
            Test::RequireError(fixture.world->PrepareStateResimulation({}, request), PhysicsErrors::DescriptorInvalid);
            request.tickBudget = 2;
            Test::RequireError(fixture.world->PrepareStateResimulation(initial, request), PhysicsErrors::CapacityExceeded);
            request.tickBudget = 3;
            ++frames[1].tick;
            Test::RequireError(fixture.world->PrepareStateResimulation(initial, request), PhysicsErrors::CommandOrderInvalid);
            --frames[1].tick;
            std::swap(first[0], first[1]);
            Test::RequireError(fixture.world->PrepareStateResimulation(initial, request), PhysicsErrors::CommandOrderInvalid);
            first[0] = first[1];
            Test::RequireError(fixture.world->PrepareStateResimulation(initial, request), PhysicsErrors::CommandOrderInvalid);
            unchanged();
            return;
        }
        SECTION("A stale final body generation never commits the earlier valid frames") {
            ++last[0].bodyMutation->body.slot.generation;
            Test::RequireError(fixture.world->PrepareStateResimulation(initial, request), PhysicsErrors::HandleStale);
            unchanged();
            --last[0].bodyMutation->body.slot.generation;
        }
        SECTION("Unsupported mutation and a mismatched fixed quantum leave the checkpoint reusable") {
            last[0].bodyMutation->mass = PhysicsMass{2.0F};
            Test::RequireError(fixture.world->PrepareStateResimulation(initial, request), PhysicsErrors::OperationUnsupported);
            last[0].bodyMutation->mass.reset();
            const auto delta = request.fixedDelta;
            request.fixedDelta = Duration::FromNanoseconds(delta.ToNanoseconds() + 1);
            Test::RequireError(fixture.world->PrepareStateResimulation(initial, request), PhysicsErrors::DescriptorInvalid);
            request.fixedDelta = delta;
            unchanged();
        }
        SECTION("A late missing predecessor aborts the private ticks and leaves the candidate reusable") {
            last[0].order.sourceSequence = 2;
            Test::RequireError(fixture.world->PrepareStateResimulation(initial, request), PhysicsErrors::CommandOrderInvalid);
            unchanged();
            last[0].order.sourceSequence = 1;
        }
        SECTION("Cancellation before preparation or before validation discards private replay") {
            CancellationSource source;
            {
                auto cancelled = Take(fixture.world->PrepareStateResimulation(initial, request, source.Token()));
                source.RequestCancellation();
                Test::RequireError(cancelled.ValidatePublication(), PhysicsErrors::StateCancelled);
            }
            Test::RequireError(fixture.world->PrepareStateResimulation(initial, request, source.Token()), PhysicsErrors::StateCancelled);
            unchanged();
        }
        SECTION("No intermediate tick becomes visible while the successful candidate is staged") {
            unchanged();
        }
        auto candidate = Take(fixture.world->PrepareStateResimulation(initial, request));
        REQUIRE(SamePublication(fixture.world->PublishedTick(), before));
        Check(candidate.ValidatePublication());
        candidate.Publish();
        const auto after = fixture.world->PublishedTick();
        REQUIRE(after.completedTick == tick + 3);
        REQUIRE(after.publicationRevision == before.publicationRevision + 1);
        CHECK(after.appliedCommands == 1);
        const auto actual = fixture.Capture();
        CHECK(ComputeSha256(actual->Bytes()) == ComputeSha256(expected->Bytes()));
    }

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
