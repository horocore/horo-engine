#include "AllocationProbe.h"
#include "CharacterPlatformTestHelpers.h"
#include "Horo/Physics/PhysicsErrors.h"
#include "Horo/Physics/PhysicsWorld.h"
#include "internal/CharacterSceneFixedAccess.h"

#include <catch2/catch_approx.hpp>
#include <limits>

namespace Horo::Character {
    namespace {
        using namespace TestDetail;

        /** @brief Same supported controller and bounded journals for live commands and cancelled Scene attempts. */
        struct SupportedReplay final {
            std::unique_ptr<CharacterWorld> world;
            CharacterControllerHandle controller;
            PlatformProbe probe;
            Physics::PhysicsKinematicTargetCommand target;

            SupportedReplay() {
                auto settings = Settings(1).Values();
                settings.capacities.maximumQueuedEvents = 1;
                world = CharacterWorld::Prepare(WorldDescriptor(), CharacterWorldSettings::Capture(settings).Value()).Value();
                auto descriptor = ControllerDescriptor(world->Descriptor());
                descriptor.crouchedCapsule = Physics::PhysicsCapsuleShape{0.5F, 0.25F};
                descriptor.maximumContacts = 1;
                controller = world->CreateController(descriptor).Value();
                const Physics::BodyHandle body{descriptor.physicsWorld, {4, 2}};
                const Physics::ShapeHandle shape{descriptor.physicsWorld, {5, 3}};
                probe.ground = {.body = body, .shape = shape, .normal = {0, 1, 0}, .distanceMeters = 0.02F};
                probe.body = {body, shape, Physics::PhysicsMotionType::Kinematic, {}};
                target = {{Physics::PhysicsTransformAuthorityProtocolVersion, 2, descriptor.sceneGeneration, body,
                           Physics::PhysicsCommandSourceId::Create(7).Value(), 2},
                          {{0, 0, 1}, Math::Quaternion::Identity()}};
                REQUIRE(world->Activate().HasValue());
                REQUIRE(world->SpawnController(controller, probe.Context(world->Descriptor(), 0)).HasValue());
            }

            CharacterMovementRequest Command(std::uint64_t tick) const {
                auto command = Movement(controller, tick, tick);
                if (tick == 1)
                    command.stance = CharacterStanceIntent::Crouch;
                if (tick == 2)
                    command.desiredVelocityMetersPerSecond = Math::Vec3{6, 0, 0};
                command.jumpRequested = tick == 3;
                return command;
            }

            Detail::CharacterSceneFixedInput Input(std::uint64_t tick) {
                probe.wall = tick == 2;
                probe.groundPresent = tick < 3;
                if (tick == 3)
                    probe.body.pose = target.targetPose;
                if (tick > 1)
                    probe.referenceAttachment = Snapshot().movement.platformAttachment;
                Detail::CharacterSceneFixedInput input{.delta = FixedTick(tick).fixedDelta,
                                                       .query = probe.Context(world->Descriptor(), tick)};
                if (tick == 2)
                    input.platformTargets = std::span{&target, 1};
                return input;
            }

            CharacterLocomotionSnapshot Snapshot() const {
                return world->ControllerLocomotionSnapshot(controller).Value();
            }

            /** @brief One event slot must retain only the latest transition after every successful publication. */
            void CheckEvents(std::uint64_t tick) const {
                std::array<CharacterMovementEvent, 1> events{};
                std::array<CharacterEventTerminalState, 1> terminal{};
                const auto frame = world->CaptureEvents({controller.sceneGeneration, world->Descriptor().identity, 0}, events, terminal);
                if (tick == 0) {
                    REQUIRE(frame.status == CharacterEventCaptureStatus::NoPublication);
                    return;
                }
                using enum CharacterMovementEventKind;
                constexpr std::array expected{Landed, HitWall, LeftGround};
                REQUIRE(frame.status == CharacterEventCaptureStatus::Captured);
                CHECK(frame.tick == tick);
                REQUIRE(frame.copiedEvents == 1);
                CHECK(events[0].kind == expected[tick - 1]);
                CHECK(events[0].sequence == tick);
                CHECK(frame.cumulativeDroppedEvents == tick - 1);
                REQUIRE(frame.copiedTerminalStates == 1);
                CHECK(terminal[0].sourceTick == tick);
                CHECK(terminal[0].grounded == (tick < 3));
            }
        };

        /** @brief Compare semantic continuation directly without comparing process-local world or slot handles. */
        void CheckSupportedReplay(const CharacterLocomotionSnapshot &live, const CharacterLocomotionSnapshot &replayed) {
            CHECK(live.stateRevision == replayed.stateRevision);
            CHECK(live.transform.publicationRevision == replayed.transform.publicationRevision);
            CHECK(live.transform.position == replayed.transform.position);
            CHECK(live.stance == CharacterStance::Crouched);
            CHECK(live.stance == replayed.stance);
            CHECK(live.capsule.cylindricalHalfHeightMeters == replayed.capsule.cylindricalHalfHeightMeters);
            const auto &a = live.movement;
            const auto &b = replayed.movement;
            CHECK(a.achievedVelocityMetersPerSecond == b.achievedVelocityMetersPerSecond);
            CHECK(a.gravityVelocityMetersPerSecond == b.gravityVelocityMetersPerSecond);
            CHECK(a.platformCarriedDisplacement == b.platformCarriedDisplacement);
            CHECK(a.groundTransition == b.groundTransition);
            CHECK(a.collisions == b.collisions);
            CHECK(a.truncated == b.truncated);
            CHECK(a.truncated == (live.tick == 2));
            if (live.tick == 2) {
                CHECK(a.platformCarriedDisplacement == Math::Vec3{0, 0, 1});
                REQUIRE(b.contactCount == 1);
                CHECK(b.contacts[0].normal == Math::Vec3{-1, 0, 0});
            }
            if (live.tick < 3) {
                REQUIRE(a.platformAttachment);
                REQUIRE(b.platformAttachment);
                CHECK(a.platformAttachment->localRoot.translation == b.platformAttachment->localRoot.translation);
                CHECK(a.platformAttachment->sourceTick == b.platformAttachment->sourceTick);
            } else {
                CHECK_FALSE(b.platformAttachment);
                CHECK(b.jumpApplied);
            }
        }

        TEST_CASE("Cancelled platform journal retries match live crouch carry collision overflow and departure",
                  "[physics][character][platform][platform-replay]") {
            using Access = Detail::CharacterSceneFixedAccess;
            SupportedReplay live, replay;
            auto history = Access::PrepareJournal(*replay.world, 3, 3).Value();
            for (std::uint64_t tick = 1; tick <= 3; ++tick) {
                CAPTURE(tick);
                auto input = live.Input(tick);
                REQUIRE(live.world->QueueMovementCommand(live.Command(tick)).HasValue());
                REQUIRE(Access::Stage(*live.world, {tick, tick}, input).HasValue());
                Access::Commit(*live.world, {tick, tick});
                live.CheckEvents(tick);

                auto recorded = replay.Input(tick);
                recorded.history = history.get();
                REQUIRE(Access::Record(*replay.world, *history, tick, recorded.delta, std::array{replay.Command(tick)}).HasValue());
                const auto before = replay.world->ControllerTransform(replay.controller).Value();
                const Detail::CharacterSceneTickAttempt cancelled{tick, tick * 2 - 1};
                REQUIRE(Access::Stage(*replay.world, cancelled, recorded).HasValue());
                Access::Abort(*replay.world, cancelled);
                CHECK(replay.world->PublishedTick().completedTick == tick - 1);
                CHECK(replay.world->ControllerTransform(replay.controller).Value().position == before.position);
                replay.CheckEvents(tick - 1);
                const Detail::CharacterSceneTickAttempt retry{tick, tick * 2};
                REQUIRE(Access::Stage(*replay.world, retry, recorded).HasValue());
                Access::Commit(*replay.world, retry);
                replay.CheckEvents(tick);
                CheckSupportedReplay(live.Snapshot(), replay.Snapshot());
            }
        }

        TEST_CASE("Platform replay rejects changed Physics cuts and stale support without consuming the next movement",
                  "[physics][character][platform][platform-replay]") {
            using Access = Detail::CharacterSceneFixedAccess;
            SupportedReplay replay;
            auto &world = *replay.world;
            REQUIRE(world.QueueMovementCommand(replay.Command(1)).HasValue());
            REQUIRE(Access::Stage(world, {1, 1}, replay.Input(1)).HasValue());
            Access::Commit(world, {1, 1});
            const auto prior = replay.Snapshot();
            REQUIRE(prior.movement.platformAttachment);
            auto history = Access::PrepareJournal(world, 1, 1).Value();
            const auto delta = FixedTick(2).fixedDelta;
            const std::array commands{replay.Command(2)};
            REQUIRE(Access::Record(world, *history, 2, delta, commands).HasValue());

            const auto revision = world.Descriptor().physicsSnapshotRevision + 1;
            REQUIRE(world.RefreshPhysicsSnapshot(world.Descriptor().physicsWorld, revision).HasValue());
            auto input = replay.Input(2);
            input.history = history.get();
            const auto reads = replay.probe.bodyReads;
            RequireError(Access::Stage(world, {2, 2}, input), CharacterErrors::CapabilityStale);
            CHECK(replay.probe.bodyReads == reads);
            replay.CheckEvents(1);

            auto current = Access::PrepareJournal(world, 1, 1).Value();
            REQUIRE(Access::Record(world, *current, 2, delta, commands).HasValue());
            input.history = current.get();
            replay.probe.failOnRead = reads + 2;
            RequireError(Access::Stage(world, {2, 3}, input), Physics::PhysicsErrors::QuerySnapshotStale);
            REQUIRE(replay.probe.bodyReads == reads + 2);
            CHECK(replay.Snapshot().stateRevision == prior.stateRevision);
            CHECK(replay.Snapshot().transform.position == prior.transform.position);
            replay.CheckEvents(1);
            REQUIRE(Access::Stage(world, {2, 4}, input).HasValue());
            Access::Commit(world, {2, 4});
            const auto committed = replay.Snapshot();
            REQUIRE(committed.movement.platformAttachment);
            CHECK(committed.movement.platformAttachment->physicsSnapshotRevision == revision);
            CHECK(committed.movement.platformCarriedDisplacement == Math::Vec3{0, 0, 1});
            CHECK(committed.stateRevision == prior.stateRevision + 1);
            replay.CheckEvents(2);
        }

        TEST_CASE("Character fixed ticks own an attachment frame independent of copied query storage", "[physics][character][platform]") {
            PlatformScenario scenario;
            REQUIRE(scenario.Tick(1).HasValue());
            const auto saved = scenario.Snapshot();
            REQUIRE(saved.movement.platformAttached);
            REQUIRE(saved.transform.platformAttached);
            const auto attachment = saved.movement.platformAttachment.value();
            REQUIRE(attachment.body == scenario.probe.body.body);
            REQUIRE(attachment.shape == scenario.probe.body.shape);
            REQUIRE(attachment.sourceTick == 1);
            REQUIRE(attachment.physicsSnapshotRevision == scenario.world->Descriptor().physicsSnapshotRevision);
            REQUIRE(saved.movement.platformAttachmentChange == CharacterPlatformAttachmentChange::Attached);
            const auto &worldDescriptor = scenario.world->Descriptor();
            const auto debug =
                scenario.world->CaptureDebugSnapshot({scenario.controller, worldDescriptor.physicsWorld,
                                                      worldDescriptor.collisionFilterGeneration, worldDescriptor.originGeneration});
            REQUIRE(debug.snapshot.has_value());
            REQUIRE(debug.snapshot->Locomotion()->movement.platformAttachment->body == attachment.body);
            REQUIRE(debug.snapshot->Locomotion()->movement.platformAttachment->shape == attachment.shape);
            REQUIRE(debug.snapshot->Locomotion()->movement.platformAttachment->sourceTick == attachment.sourceTick);
            REQUIRE(debug.snapshot->Transform().publicationRevision == saved.transform.publicationRevision);
            RequireNear(attachment.localContactPoint, {2, 0, 1});
            scenario.probe.ground.point = {8, 0, 7};
            REQUIRE(saved.movement.platformAttachment->localContactPoint == attachment.localContactPoint);
            REQUIRE(scenario.Tick(2).HasValue());
            REQUIRE(scenario.Snapshot().movement.platformAttachmentChange == CharacterPlatformAttachmentChange::None);
            REQUIRE(scenario.probe.bodyReads == 3);
        }

        TEST_CASE("Joined origin shifts translate every retained world point once and preserve local support",
                  "[physics][character][platform][origin-shift]") {
            using Access = Detail::CharacterSceneFixedAccess;
            PlatformScenario scene;
            REQUIRE(scene.Tick(1).HasValue());
            auto &world = *scene.world;
            const auto prior = scene.Snapshot();
            REQUIRE(prior.movement.platformAttachment);
            const auto before = world.Descriptor();
            const auto tick = world.PublishedTick();
            const auto capture = [&] {
                return world.CaptureDebugSnapshot(
                    {scene.controller, before.physicsWorld, before.collisionFilterGeneration, world.Descriptor().originGeneration});
            };
            const auto trace = capture();
            REQUIRE(trace.snapshot);
            REQUIRE_FALSE(trace.snapshot->Probes().empty());
            const auto event = [&] {
                std::array<CharacterMovementEvent, 4> events{};
                std::array<CharacterEventTerminalState, 1> terminal{};
                const auto frame = world.CaptureEvents({before.sceneGeneration, before.identity, 0}, events, terminal);
                REQUIRE(frame.copiedEvents == 1);
                REQUIRE(events[0].contact);
                return events[0];
            };
            const auto landed = event();
            const Math::Vec3 delta{512, -4, 1024};
            const auto shift = [&] {
                return Access::Rebase(world, before, tick, delta, before.originGeneration + 1, before.physicsSnapshotRevision + 1);
            };
            REQUIRE(shift().HasValue());
            RequireError(shift(), CharacterErrors::QuerySnapshotStale);
            CHECK(world.PublishedTick() == tick);
            CHECK(world.Descriptor().originGeneration == before.originGeneration + 1);
            CHECK(world.Descriptor().physicsSnapshotRevision == before.physicsSnapshotRevision + 1);
            const auto after = scene.Snapshot();
            CHECK(after.transform.position == prior.transform.position - delta);
            CHECK(after.transform.heading == prior.transform.heading);
            CHECK(after.transform.up == prior.transform.up);
            CHECK(after.movement.groundPoint == prior.movement.groundPoint - delta);
            CHECK(after.movement.achievedVelocityMetersPerSecond == prior.movement.achievedVelocityMetersPerSecond);
            REQUIRE(after.movement.platformAttachment);
            const auto &base = *after.movement.platformAttachment;
            const auto &oldBase = *prior.movement.platformAttachment;
            CHECK(base.localRoot == oldBase.localRoot);
            CHECK(base.localContactPoint == oldBase.localContactPoint);
            CHECK(base.sampledBodyPose.translation == oldBase.sampledBodyPose.translation - delta);
            CHECK(base.physicsSnapshotRevision == oldBase.physicsSnapshotRevision);
            REQUIRE(after.movement.contactCount == prior.movement.contactCount);
            for (std::size_t i = 0; i < after.movement.contactCount; ++i)
                CHECK(after.movement.contacts[i].point == prior.movement.contacts[i].point - delta);
            const auto rebasedEvent = event();
            CHECK(rebasedEvent.contact->point == landed.contact->point - delta);
            CHECK(rebasedEvent.streamPublicationRevision == landed.streamPublicationRevision);
            const auto shifted = capture();
            REQUIRE(shifted.snapshot);
            const auto probes = shifted.snapshot->Probes();
            REQUIRE(probes.size() == trace.snapshot->Probes().size());
            for (std::size_t i = 0; i < probes.size(); ++i)
                CHECK(probes[i].position == trace.snapshot->Probes()[i].position - delta);

            scene.probe.body.pose = base.sampledBodyPose;
            scene.probe.ground.point = after.movement.groundPoint;
            SECTION("Support moves relative to its new origin without adding the shift to achieved velocity") {
                const Math::Vec3 travel{0, 0, 1};
                scene.probe.body.pose.translation = scene.probe.body.pose.translation + travel;
                scene.probe.ground.point = scene.probe.ground.point + travel;
                REQUIRE(scene.Tick(2).HasValue());
                const auto moved = scene.Snapshot();
                REQUIRE(moved.movement.platformAttached);
                RequireNear(moved.transform.position, after.transform.position + travel);
                RequireNear(moved.movement.platformCarriedDisplacement, travel);
                RequireNear(moved.movement.platformAttachment->localContactPoint, oldBase.localContactPoint);
            }
            SECTION("The first post-shift support read diagnoses a vanished generation") {
                scene.probe.bodyPresent = false;
                REQUIRE(scene.Tick(2).HasValue());
                const auto stale = scene.Snapshot();
                CHECK_FALSE(stale.movement.platformAttachment);
                CHECK(stale.movement.platformAttachmentChange == CharacterPlatformAttachmentChange::Stale);
                CHECK(stale.movement.platformCarriedDisplacement == Math::Vec3{});
            }
        }

        TEST_CASE("Character origin shift rejects stale cuts and unsafe endpoints before changing any controller",
                  "[physics][character][platform][origin-shift]") {
            using Access = Detail::CharacterSceneFixedAccess;
            PlatformScenario scene(false, 64, true);
            auto &world = *scene.world;
            REQUIRE(scene.Tick(1, false, {}, false, {60, 0, 0}).HasValue());
            const auto before = world.Descriptor();
            const auto tick = world.PublishedTick();
            const auto initial = scene.Snapshot();
            const auto other = world.ControllerTransform(scene.secondController).Value();
            const auto attempt = [&](Math::Vec3 delta) {
                return Access::Rebase(world, before, tick, delta, before.originGeneration + 1, before.physicsSnapshotRevision + 1);
            };
            RequireError(attempt({std::numeric_limits<float>::quiet_NaN(), 0, 0}), CharacterErrors::PlacementInvalid);
            // The first root would fit after translation. Only the second slot makes the entire shift invalid.
            REQUIRE(initial.transform.position.x > 0.5F);
            REQUIRE(other.position.x == 0.F);
            RequireError(attempt({8192.5F, 0, 0}), CharacterErrors::PlacementInvalid);
            RequireError(Access::Rebase(world, before, {}, {}, before.originGeneration + 1, before.physicsSnapshotRevision + 1),
                         CharacterErrors::QuerySnapshotStale);
            RequireError(Access::Rebase(world, before, tick, {}, before.originGeneration, before.physicsSnapshotRevision + 1),
                         CharacterErrors::QuerySnapshotStale);
            RequireError(Access::Rebase(world, before, tick, {}, before.originGeneration + 1, before.physicsSnapshotRevision),
                         CharacterErrors::QuerySnapshotStale);
            const auto input = scene.QueuedTick(2);
            RequireError(attempt({5, 0, 0}), CharacterErrors::InvalidState);
            CHECK(world.Descriptor() == before);
            CHECK(scene.Snapshot().transform.position == initial.transform.position);
            CHECK(world.ControllerTransform(scene.secondController).Value().position == other.position);
            REQUIRE(world.AdvanceFixedTick(input).HasValue());
        }

        TEST_CASE("Rotating support transports the root while preserving body local contact and Character up",
                  "[physics][character][platform]") {
            PlatformScenario scenario;
            REQUIRE(scenario.Tick(1).HasValue());
            const auto previous = scenario.Snapshot();
            const auto local = previous.movement.platformAttachment.value();
            const std::array rotations{Math::Quaternion::FromAxisAngle({0, 1, 0}, Math::Pi * 0.5F),
                                       Math::Quaternion::FromAxisAngle({1, 0, 0}, Math::Pi / 9.0F)};
            std::uint64_t tick = 2;
            for (const auto rotation : rotations) {
                scenario.probe.body.pose = {{3, 0, -2}, rotation};
                scenario.probe.ground.point = scenario.probe.body.pose.translation + rotation.Rotate(local.localContactPoint);
                scenario.probe.ground.normal = rotation.Rotate(local.localContactNormal);
                REQUIRE(scenario.Tick(tick++).HasValue());
                const auto rotated = scenario.Snapshot();
                RequireNear(rotated.movement.platformAttachment->localContactPoint, local.localContactPoint);
                RequireNear(rotated.movement.platformAttachment->localContactNormal, local.localContactNormal);
                RequireNear(rotated.transform.position,
                            scenario.probe.body.pose.translation + rotation.Rotate(local.localRoot.translation));
                REQUIRE(rotated.transform.heading == previous.transform.heading);
                REQUIRE(rotated.transform.up == previous.transform.up);
                REQUIRE(rotated.movement.platformAttachmentChange == CharacterPlatformAttachmentChange::None);
            }
        }

        TEST_CASE("Movement base changes include body shape and authored child generations", "[physics][character][platform]") {
            PlatformScenario scenario;
            REQUIRE(scenario.Tick(1).HasValue());
            ++scenario.probe.ground.body->slot.generation;
            scenario.probe.body.body = *scenario.probe.ground.body;
            REQUIRE(scenario.Tick(2).HasValue());
            REQUIRE(scenario.Snapshot().movement.platformAttachmentChange == CharacterPlatformAttachmentChange::BaseChanged);
            ++scenario.probe.ground.shape.slot.generation;
            scenario.probe.body.shape = scenario.probe.ground.shape;
            REQUIRE(scenario.Tick(3).HasValue());
            REQUIRE(scenario.Snapshot().movement.platformAttachmentChange == CharacterPlatformAttachmentChange::BaseChanged);
            scenario.probe.ground.subshape = Physics::PhysicsShapeSubresourceId::FromValue(8);
            REQUIRE(scenario.Tick(4).HasValue());
            REQUIRE(scenario.Snapshot().movement.platformAttachmentChange == CharacterPlatformAttachmentChange::BaseChanged);
            REQUIRE(scenario.Snapshot().movement.platformAttachment->subshape == scenario.probe.ground.subshape);
            scenario.probe.ground.subshape = Physics::PhysicsShapeSubresourceId::FromValue(9);
            REQUIRE(scenario.Tick(5).HasValue());
            REQUIRE(scenario.Snapshot().movement.platformAttachmentChange == CharacterPlatformAttachmentChange::BaseChanged);
            scenario.probe.bodyPresent = false;
            REQUIRE(scenario.Tick(6).HasValue());
            REQUIRE_FALSE(scenario.Snapshot().movement.platformAttachment);
            REQUIRE_FALSE(scenario.Snapshot().transform.platformAttached);
            REQUIRE(scenario.Snapshot().movement.platformAttachmentChange == CharacterPlatformAttachmentChange::Stale);
        }

        TEST_CASE("Attachments require eligible body backed blocking walkable support", "[physics][character][platform]") {
            for (const int mode : {0, 1, 2, 3}) {
                PlatformScenario scenario;
                if (mode == 0)
                    scenario.probe.ground.trigger = true;
                else if (mode == 1)
                    scenario.probe.ground.response = Physics::PhysicsQueryResponse::Overlap;
                else if (mode == 2)
                    scenario.probe.ground.normal = Math::Normalize(Math::Vec3{1, 0.1F, 0});
                else
                    scenario.probe.ground.body.reset();
                REQUIRE(scenario.Tick(1).HasValue());
                REQUIRE_FALSE(scenario.Snapshot().movement.platformAttachment);
                REQUIRE(scenario.probe.bodyReads == 0);
            }
            PlatformScenario denied;
            denied.probe.body.motion = Physics::PhysicsMotionType::Dynamic;
            REQUIRE(denied.Tick(1).HasValue());
            REQUIRE_FALSE(denied.Snapshot().movement.platformAttachment);
            PlatformScenario allowed(true);
            allowed.probe.body.motion = Physics::PhysicsMotionType::Dynamic;
            REQUIRE(allowed.Tick(1).HasValue());
            REQUIRE(allowed.Snapshot().movement.platformAttachment.has_value());
            REQUIRE(allowed.Snapshot().movement.platformAttachment->motion == Physics::PhysicsMotionType::Dynamic);
        }

        TEST_CASE("Walk off jump and teleport detach the owned base without retaining a query borrow", "[physics][character][platform]") {
            for (const bool jump : {false, true}) {
                PlatformScenario scenario;
                REQUIRE(scenario.Tick(1).HasValue());
                scenario.probe.groundPresent = false;
                REQUIRE(scenario.Tick(2, jump).HasValue());
                REQUIRE_FALSE(scenario.Snapshot().movement.platformAttachment);
                REQUIRE(scenario.Snapshot().movement.platformAttachmentChange == CharacterPlatformAttachmentChange::Detached);
            }
            PlatformScenario scenario;
            REQUIRE(scenario.Tick(1).HasValue());
            const auto saved = scenario.Snapshot();
            OverlapProbe overlap;
            REQUIRE(
                scenario.world->TeleportController({scenario.controller, 2, {4, 1, 3}}, overlap.Context(scenario.world->Descriptor(), 2))
                    .HasValue());
            REQUIRE_FALSE(scenario.world->ControllerTransform(scenario.controller).Value().platformAttached);
            REQUIRE(scenario.world->ControllerLocomotionSnapshot(scenario.controller).HasError());
            scenario.world->Shutdown();
            REQUIRE(saved.movement.platformAttachment.has_value());
            REQUIRE(ValidateCharacterLocomotionSnapshot(saved, ControllerDescriptor(scenario.world->Descriptor())).HasValue());
        }

        TEST_CASE("Static support attaches but absent pose providers never fabricate a base", "[physics][character][platform]") {
            PlatformScenario scenario;
            scenario.probe.body.motion = Physics::PhysicsMotionType::Static;
            REQUIRE(scenario.Tick(1).HasValue());
            REQUIRE(scenario.Snapshot().movement.platformAttachment->motion == Physics::PhysicsMotionType::Static);
            auto input = scenario.QueuedTick(2);
            input.query.platformBody = nullptr;
            REQUIRE(scenario.world->AdvanceFixedTick(input).HasValue());
            const auto detached = scenario.Snapshot();
            REQUIRE(detached.movement.grounded);
            REQUIRE_FALSE(detached.movement.platformAttached);
            REQUIRE_FALSE(detached.movement.platformAttachment);
            REQUIRE(detached.movement.platformAttachmentChange == CharacterPlatformAttachmentChange::Unavailable);
            REQUIRE(scenario.probe.bodyReads == 1);
            REQUIRE(scenario.Tick(3).HasValue());
            REQUIRE(scenario.Snapshot().movement.platformAttachmentChange == CharacterPlatformAttachmentChange::Attached);
        }

        TEST_CASE("Copied attachment validators reject corrupted identity frames and lifecycle outcomes",
                  "[physics][character][platform]") {
            PlatformScenario scenario;
            REQUIRE(scenario.Tick(1).HasValue());
            const auto saved = scenario.Snapshot();
            const auto descriptor = ControllerDescriptor(scenario.world->Descriptor());
            for (const int corruption : {0, 1, 2, 3, 4, 5}) {
                auto invalid = saved;
                auto &movement = invalid.movement;
                auto &attachment = *movement.platformAttachment;
                if (corruption == 0)
                    ++attachment.body.slot.generation;
                else if (corruption == 1)
                    ++attachment.shape.slot.generation;
                else if (corruption == 2)
                    attachment.localRoot.translation.x += 1;
                else if (corruption == 3)
                    attachment.localContactNormal = {};
                else if (corruption == 4)
                    ++attachment.sourceTick;
                else
                    movement.platformAttachmentChange = CharacterPlatformAttachmentChange::Detached;
                REQUIRE(ValidateCharacterLocomotionSnapshot(invalid, descriptor).HasError());
            }
            REQUIRE(ValidateCharacterLocomotionSnapshot(saved, descriptor).HasValue());
        }

        TEST_CASE("A Character world replacement cannot inherit a retired world's attachment", "[physics][character][platform]") {
            PlatformScenario retired;
            REQUIRE(retired.Tick(1).HasValue());
            const auto historical = retired.Snapshot();
            retired.world->Shutdown();
            auto replacementDescriptor = WorldDescriptor();
            ++replacementDescriptor.sceneGeneration;
            auto replacement = CharacterWorld::Prepare(replacementDescriptor, Settings()).Value();
            const auto publishedDescriptor = replacement->Descriptor();
            const auto controller = replacement->CreateController(ControllerDescriptor(publishedDescriptor)).Value();
            REQUIRE(replacement->Activate().HasValue());
            OverlapProbe overlap;
            REQUIRE(replacement->SpawnController(controller, overlap.Context(publishedDescriptor)).HasValue());
            REQUIRE_FALSE(replacement->ControllerTransform(controller).Value().platformAttached);
            REQUIRE(replacement->ControllerLocomotionSnapshot(controller).HasError());
            REQUIRE(historical.movement.platformAttachment.has_value());
            REQUIRE(ValidateCharacterLocomotionSnapshot(historical, ControllerDescriptor(publishedDescriptor)).HasError());
        }

        TEST_CASE("Invalid platform evidence and exhausted body read budgets preserve the prior committed attachment",
                  "[physics][character][platform]") {
            for (const int failure : {0, 1, 2, 3}) {
                PlatformScenario scenario;
                REQUIRE(scenario.Tick(1).HasValue());
                const auto previous = scenario.Snapshot();
                if (failure == 0)
                    scenario.probe.fail = true;
                else if (failure == 1)
                    scenario.probe.body.pose.rotation.w = 2;
                else if (failure == 2)
                    scenario.probe.body.pose.translation.x = std::numeric_limits<float>::quiet_NaN();
                else
                    ++scenario.probe.body.shape.slot.generation;
                REQUIRE(scenario.Tick(2).HasError());
                const auto retained = scenario.Snapshot();
                REQUIRE(retained.stateRevision == previous.stateRevision);
                REQUIRE(retained.movement.platformAttachment->sourceTick == 1);
                REQUIRE(retained.transform.position == previous.transform.position);
            }
            PlatformScenario bounded(false, 1);
            RequireError(bounded.Tick(1), CharacterErrors::CapacityExceeded);
            REQUIRE(bounded.probe.bodyReads == 0);
            REQUIRE(bounded.world->ControllerLocomotionSnapshot(bounded.controller).HasError());
        }

        TEST_CASE("Attachment read shutdown publishes no candidate and steady ticks allocate no storage",
                  "[physics][character][platform]") {
            PlatformScenario scenario;
            REQUIRE(scenario.Tick(1).HasValue());
            auto input = scenario.QueuedTick(2);
            const auto before = Tests::AllocationProbe::Count();
            const auto moved = scenario.world->AdvanceFixedTick(input);
            const auto after = Tests::AllocationProbe::Count();
            REQUIRE(moved.HasValue());
            REQUIRE(after == before);
            scenario.probe.shutdownWorld = scenario.world.get();
            RequireError(scenario.Tick(3), CharacterErrors::InvalidState);
            REQUIRE(scenario.world->ActiveControllerCount() == 0);
            REQUIRE(scenario.world->ControllerLocomotionSnapshot(scenario.controller).HasError());
        }

        TEST_CASE("A later controller's platform read failure rolls back every staged attachment in the tick",
                  "[physics][character][platform]") {
            PlatformScenario scenario(false, 64, true);
            const auto second = scenario.secondController;
            REQUIRE(scenario.world->QueueMovementCommand(Movement(second, 1, 1)).HasValue());
            REQUIRE(scenario.Tick(1).HasValue());
            const auto firstBefore = scenario.Snapshot();
            const auto secondBefore = scenario.world->ControllerLocomotionSnapshot(second).Value();
            const auto &descriptor = scenario.world->Descriptor();
            const CharacterDebugCaptureRequest debugRequest{scenario.controller, descriptor.physicsWorld,
                                                            descriptor.collisionFilterGeneration, descriptor.originGeneration};
            const auto debugBefore = scenario.world->CaptureDebugSnapshot(debugRequest);
            REQUIRE(debugBefore.snapshot.has_value());
            REQUIRE(scenario.probe.bodyReads == 2);
            scenario.probe.failOnRead = 6;
            REQUIRE(scenario.world->QueueMovementCommand(Movement(second, 2, 2)).HasValue());
            REQUIRE(scenario.Tick(2).HasError());
            REQUIRE(scenario.probe.bodyReads == 6);
            const auto firstAfter = scenario.Snapshot();
            const auto secondAfter = scenario.world->ControllerLocomotionSnapshot(second).Value();
            REQUIRE(firstAfter.stateRevision == firstBefore.stateRevision);
            REQUIRE(secondAfter.stateRevision == secondBefore.stateRevision);
            REQUIRE(firstAfter.movement.platformAttachment->sourceTick == 1);
            REQUIRE(secondAfter.movement.platformAttachment->sourceTick == 1);
            const auto debugAfter = scenario.world->CaptureDebugSnapshot(debugRequest);
            REQUIRE(debugAfter.snapshot.has_value());
            REQUIRE(debugAfter.snapshot->Identity().sourceTick == debugBefore.snapshot->Identity().sourceTick);
            REQUIRE(debugAfter.snapshot->Probes().size() == debugBefore.snapshot->Probes().size());
            REQUIRE(debugAfter.snapshot->Probes()[0].position == debugBefore.snapshot->Probes()[0].position);
            REQUIRE(debugAfter.snapshot->Locomotion()->movement.platformAttachment->sourceTick == 1);
        }

    }  // namespace
}  // namespace Horo::Character
