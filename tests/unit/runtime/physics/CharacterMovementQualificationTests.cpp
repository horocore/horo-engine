#include "CharacterReferenceSceneCorpusTestHelpers.h"
#include "CharacterReplayTestHelpers.h"
#include "CharacterWorldTestHelpers.h"
#include "Horo/Physics/PhysicsErrors.h"
#include "Horo/Physics/PhysicsWorld.h"

#include <catch2/catch_approx.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cmath>
#include <limits>

namespace Horo::Character {
    namespace {
        using namespace TestDetail;

        TEST_CASE("Movement qualification reports unavailable capsule queries in Null compositions",
                  "[physics][character][movement-qualification][headless][character-reference]") {
            auto runtime = Physics::PhysicsRuntime::Create(Physics::PhysicsRuntimeMode::Null).Value();
            auto physics = runtime->PrepareWorld(Physics::Test::SmallWorldSettings()).Value();
            REQUIRE(physics->Activate(runtime->IssueWorldIdentity().Value()).HasValue());
            auto character = CharacterWorld::Prepare({61, physics->Identity(), 1, 1}, Settings(1)).Value();
            const auto controller = character->CreateController(ControllerDescriptor(character->Descriptor())).Value();
            REQUIRE(character->Activate().HasValue());
            CharacterPhysicsQueryAdapter adapter(*physics);
            RequireError(character->SpawnController(controller,
                                                    adapter.Context({character->Descriptor().sceneGeneration,
                                                                     character->Descriptor().identity, character->Descriptor().physicsWorld,
                                                                     character->Descriptor().collisionFilterGeneration,
                                                                     character->Descriptor().originGeneration, 0,
                                                                     character->Descriptor().physicsSnapshotRevision})),
                         Physics::PhysicsErrors::CapabilityUnavailable);
            REQUIRE(character->PublishedTick().completedTick == 0);
            REQUIRE(character->ControllerTransform(controller).HasError());
        }

        TEST_CASE("Character replay digest pins the little-endian fixture layout and canonical basis",
                  "[physics][character][movement-qualification][character-replay]") {
            using namespace ReplayTest;
            const auto basis = CanonicalBasis({0, 1, 0}, {});
            CHECK(basis == CanonicalBasis({0, 1, 0}, {0, 0, 0, -1}));
            const Evidence sample{1, 17, 1, 2, 3, CharacterStance::Standing, {1, -2, 3}, basis, {1, 2, 3, 4, 5, 6}};
            // Independent SHA-256 vector over the zero-terminated domain, five uint64s, one stance byte and sixteen binary32s.
            CHECK(FormatSha256(Digest(sample)) == "sha256:5d229720260472b581256162e32858e1e0718d68b9c481ad5bf12f166b6e650c");
        }

        TEST_CASE("Character movement evidence replays in authored order across empty ticks and different live slots",
                  "[physics][character][movement-qualification][character-replay]") {
            using namespace ReplayTest;
            const auto reference = Run(Commands, Source::Live);
            const auto replay = Run(Commands, Source::Journal);
            if (const auto drift = FirstDivergence(reference, replay)) {
                INFO("tick=" << drift->tick << " controller=" << drift->controller << " sourceTick=" << drift->sourceTick
                             << " sequence=" << drift->sequence << " withinTolerance=" << drift->withinTolerance);
                FAIL("expected " << FormatSha256(drift->expected) << " actual " << FormatSha256(drift->actual));
            }
            CHECK(replay[2].tick == 2);
            CHECK(replay[2].sourceTick == 1);
            CHECK(replay[2].sequence == 1);
            auto copy = replay.front();
            copy.position[2] = -0.F;
            CHECK(Digest(copy) == Digest(replay.front()));
            ++copy.sequence;
            CHECK(Digest(copy) != Digest(replay.front()));
            CHECK_FALSE(WithinTolerance(copy, replay.front()));
        }

        TEST_CASE("Character replay reports the first exact divergence even inside the diagnostic drift bound",
                  "[physics][character][movement-qualification][character-replay]") {
            using namespace ReplayTest;
            const bool small = GENERATE(true, false);
            auto changed = Commands;
            (*changed[2])[1] += small ? 0.000005F : 1.F;
            (*changed[3])[0] = 9.F;
            const auto mismatch = FirstDivergence(Run(Commands, Source::Live), Run(changed, Source::Journal));
            REQUIRE(mismatch);
            CHECK(mismatch->tick == 3);
            CHECK(mismatch->controller == Controllers[1]);
            CHECK(mismatch->sourceTick == 3);
            CHECK(mismatch->sequence == 2);
            CHECK(mismatch->expected != mismatch->actual);
            CHECK(mismatch->withinTolerance == small);
        }

        TEST_CASE("Character replay rejects an invalid second controller without staging a partial tick",
                  "[physics][character][movement-qualification][character-replay]") {
            using Access = Detail::CharacterSceneFixedAccess;
            auto active = ActiveWorldWithControllers(2);
            auto &world = *active.world;
            OverlapProbe placement;
            for (const auto handle : active.controllers)
                REQUIRE(world.SpawnController(handle, placement.Context(world.Descriptor())).HasValue());
            const auto delta = FixedTick(1).fixedDelta;
            auto history = Access::PrepareJournal(world, 1, 2).Value();
            std::array frame{Movement(active.controllers[0], 1, 1), Movement(active.controllers[1], 1, 1)};
            frame[0].desiredVelocityMetersPerSecond = Math::Vec3{3, 0, 0};
            frame[1].desiredVelocityMetersPerSecond = Math::Vec3{std::numeric_limits<float>::quiet_NaN(), 0, 0};
            RequireError(Access::Record(world, *history, 1, delta, frame), CharacterErrors::RequestInvalid);
            REQUIRE(history->Size() == 0);
            const Detail::CharacterSceneFixedInput input{.delta = delta, .history = history.get()};
            CHECK(Access::Stage(world, {1, 1}, input).HasError());
            CHECK(world.PublishedTick().completedTick == 0);
            CHECK(world.ControllerTransform(active.controllers[0]).Value().position == Math::Vec3{});
            frame[1].desiredVelocityMetersPerSecond = Math::Vec3{-6, 0, 0};
            REQUIRE(Access::Record(world, *history, 1, delta, frame).HasValue());
            REQUIRE(Access::Stage(world, {1, 2}, input).HasValue());
            Access::Commit(world, {1, 2});
            CHECK(world.PublishedTick().appliedCommands == 2);
        }

#if HORO_TEST_PHYSICS_NATIVE
        using namespace ReferenceTest;

        TEST_CASE("Canonical movement reference corpus meets terminal pose and bounded work contracts",
                  "[physics][character][movement-qualification][native]") {
            const auto scene =
                GENERATE(ReferenceScene::Ramp, ReferenceScene::Stair, ReferenceScene::Ledge, ReferenceScene::Corner, ReferenceScene::Seam,
                         ReferenceScene::Ceiling, ReferenceScene::ThinWall, ReferenceScene::Filter, ReferenceScene::HighSpeed);
            INFO("reference scene: " << static_cast<unsigned>(scene));
            const auto first = RunReference(scene, false);
            const auto replay = RunReference(scene, true);
            REQUIRE(first.position.x == Catch::Approx(replay.position.x).margin(1.0e-5F));
            REQUIRE(first.position.y == Catch::Approx(replay.position.y).margin(1.0e-5F));
            REQUIRE(first.position.z == Catch::Approx(replay.position.z).margin(1.0e-5F));
            REQUIRE(first.grounded == replay.grounded);
        }

        TEST_CASE("Canonical movement qualification publishes only swept travel at the iteration boundary",
                  "[physics][character][movement-qualification][native][capacity][character-reference]") {
            ReferenceWorld host(64, 1);
            host.Add(Physics::PhysicsStaticPlaneShape{{0, 1, 0}, 0});
            host.Add(Physics::PhysicsStaticPlaneShape{{-1, 0, 0}, -1});
            host.Spawn();
            CharacterMetricCapture capture;
            REQUIRE(host.Move({10, 0, 10}, capture).HasValue());
            const auto snapshot = host.character->ControllerLocomotionSnapshot(host.controller).Value();
            REQUIRE(snapshot.movement.termination == CharacterMovementTermination::IterationLimit);
            REQUIRE(snapshot.transform.position.x == Catch::Approx(0.75F - 0.02F / std::sqrt(2.0F)).margin(0.005F));
            REQUIRE(snapshot.transform.position.z == Catch::Approx(snapshot.transform.position.x).margin(0.005F));
            REQUIRE(capture.snapshot.movementIterations == 1);
            REQUIRE(host.character->PublishedTick().completedTick == 1);
        }

        TEST_CASE("Canonical movement qualification fences stale snapshots and retains detached results after shutdown",
                  "[physics][character][movement-qualification][native][lifecycle][character-reference]") {
            ReferenceWorld host;
            host.Add(Physics::PhysicsStaticPlaneShape{{0, 1, 0}, 0});
            host.Spawn();
            CharacterMetricCapture capture;
            REQUIRE(host.Move({1, 0, 0}, capture).HasValue());
            const auto before = host.character->ControllerLocomotionSnapshot(host.controller).Value();
            const auto descriptor = host.character->ControllerDescriptor(host.controller).Value();
            CharacterPhysicsQueryAdapter adapter(*host.physics);
            const auto stale = adapter.Context(QueryExpectations(host.character->Descriptor(), 2));
            REQUIRE(
                host.physics
                    ->AdvanceFixedTick({.simulationTick = 2, .sceneGeneration = 61, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());
            REQUIRE(host.character->RefreshPhysicsSnapshot(host.physics->Identity(), host.physics->PublishedTick().publicationRevision)
                        .HasValue());
            REQUIRE(stale.physicsSnapshotRevision != host.character->Descriptor().physicsSnapshotRevision);
            auto command = Movement(host.controller, 2, 2);
            command.desiredVelocityMetersPerSecond = Math::Vec3{1, 0, 0};
            REQUIRE(host.character->QueueMovementCommand(command).HasValue());
            auto input = FixedTick(2);
            input.query = stale;
            input.metrics = &capture;
            RequireError(host.character->AdvanceFixedTick(input), CharacterErrors::QuerySnapshotStale);
            REQUIRE(capture.snapshot.queries == 0);
            REQUIRE(capture.snapshot.failed);
            REQUIRE(host.character->PublishedTick().completedTick == 1);
            const auto after = host.character->ControllerLocomotionSnapshot(host.controller).Value();
            REQUIRE(after.stateRevision == before.stateRevision);
            REQUIRE(after.transform.position == before.transform.position);
            host.character->Shutdown();
            host.physics->Shutdown();
            REQUIRE(ValidateCharacterLocomotionSnapshot(before, descriptor).HasValue());
        }

        TEST_CASE("Canonical movement qualification preserves publication when query budget runs out",
                  "[physics][character][movement-qualification][native][capacity][character-reference]") {
            ReferenceWorld host(1);
            host.Add(Physics::PhysicsStaticPlaneShape{{0, 1, 0}, 0});
            host.Add(Physics::PhysicsStaticPlaneShape{{-1, 0, 0}, -1});
            host.Spawn();
            const auto before = host.character->ControllerTransform(host.controller).Value();
            CharacterMetricCapture capture;
            RequireError(host.Move({10, 0, 0}, capture), CharacterErrors::CapacityExceeded);
            REQUIRE(capture.snapshot.queries == 1);
            REQUIRE(capture.snapshot.failed);
            REQUIRE(capture.snapshot.publicationRevision == 0);
            REQUIRE(host.character->PublishedTick().completedTick == 0);
            REQUIRE(host.character->ControllerTransform(host.controller).Value().position == before.position);
        }
#endif
    }  // namespace
}  // namespace Horo::Character
