#include "AllocationProbe.h"
#include "CharacterWorldTestHelpers.h"
#include "internal/CharacterSceneFixedAccess.h"

#include <array>
#include <barrier>
#include <catch2/catch_approx.hpp>
#include <cmath>

namespace Horo::Character {
    namespace {
        using namespace TestDetail;

        struct MovementResolver final {
            CharacterMovementResult templateResult;
            Math::Vec3 observedPrevious{};
            bool invalidIdentity{};
            bool outOfBounds{};
            bool invalidUp{};
            float excessiveDisplacementMeters{};

            static Result<CharacterMovementResult> Resolve(void *context, const CharacterMovementRequest &request,
                                                           const CharacterTransformPublication &previous) noexcept {
                auto &resolver = *static_cast<MovementResolver *>(context);
                resolver.observedPrevious = previous.position;
                CharacterMovementResult result = resolver.templateResult;
                result.controller = resolver.invalidIdentity ? CharacterControllerHandle{} : request.controller;
                result.tick = request.tick;
                result.sequence = request.sequence;
                result.finalPosition =
                    resolver.outOfBounds
                        ? Math::Vec3{Physics::MaximumPhysicsLocalHalfExtentMeters + 1.0F, 0, 0}
                        : previous.position +
                              Math::Vec3{resolver.excessiveDisplacementMeters > 0.0F ? resolver.excessiveDisplacementMeters : 1.0F, 0, 0};
                result.finalHeading = previous.heading;
                result.up = resolver.invalidUp ? Math::Vec3{0, 0, 1} : previous.up;
                return Result<CharacterMovementResult>::Success(std::move(result));
            }
        };

        [[nodiscard]] MovementResolver GroundedMovementResolver(const CharacterWorldDescriptor &world) {
            MovementResolver resolver;
            resolver.templateResult.grounded = true;
            resolver.templateResult.groundMaterial = Material();
            resolver.templateResult.groundBody = Physics::BodyHandle{world.physicsWorld, {7, 2}};
            resolver.templateResult.groundShape = Physics::ShapeHandle{world.physicsWorld, {8, 3}};
            resolver.templateResult.groundDistanceMeters = 0.02F;
            resolver.templateResult.collisions = CharacterCollisionFlags::Ground | CharacterCollisionFlags::Sides;
            resolver.templateResult.contacts[0].body = Physics::BodyHandle{world.physicsWorld, {7, 2}};
            resolver.templateResult.contacts[0].shape = Physics::ShapeHandle{world.physicsWorld, {8, 3}};
            resolver.templateResult.contacts[0].material = Material();
            resolver.templateResult.contacts[0].penetrationDepthMeters = 0.1F;
            resolver.templateResult.contactCount = 1;
            return resolver;
        }

        struct SweepProbe final {
            std::array<CharacterSweepHit, 4> configuredHits{};
            std::uint32_t configuredHitCount{};
            std::uint32_t calls{};
            bool reverse{};

            static Result<CharacterOverlapProbeResult> NoopOverlap(void *, const CharacterOverlapProbeRequest &) noexcept {
                return Result<CharacterOverlapProbeResult>::Success({});
            }

            static Result<CharacterSweepProbeResult> Run(void *context, const CharacterSweepProbeRequest &request) noexcept {
                auto &probe = *static_cast<SweepProbe *>(context);
                ++probe.calls;
                CharacterSweepProbeResult result;
                // Scripted movement evidence does not describe a downward free-flight query.
                if (request.direction.y < -0.5F)
                    return Result<CharacterSweepProbeResult>::Success(result);
                result.hitCount = probe.configuredHitCount;
                for (std::uint32_t index{}; index < result.hitCount; ++index) {
                    const std::uint32_t source = probe.reverse ? result.hitCount - index - 1 : index;
                    result.hits[index] = probe.configuredHits[source];
                }
                return Result<CharacterSweepProbeResult>::Success(std::move(result));
            }

            [[nodiscard]] CharacterPhysicsQueryContext Context(const CharacterWorldDescriptor &world, const std::uint64_t tick) noexcept {
                return {world.sceneGeneration,
                        world.identity,
                        world.physicsWorld,
                        this,
                        NoopOverlap,
                        world.collisionFilterGeneration,
                        world.originGeneration,
                        tick,
                        world.physicsSnapshotRevision,
                        Run};
            }
        };

        [[nodiscard]] CharacterSweepHit SweepHit(const CharacterWorldDescriptor &world, const std::uint32_t shapeIndex,
                                                 const Math::Vec3 normal, const float distance) {
            return {.body = Physics::BodyHandle{world.physicsWorld, {shapeIndex, 2}},
                    .shape = Physics::ShapeHandle{world.physicsWorld, {shapeIndex, 3}},
                    .point = {},
                    .normal = normal,
                    .material = std::nullopt,
                    .response = Physics::PhysicsQueryResponse::Block,
                    .distanceMeters = distance};
        }

        enum class InvalidMovementEvidence {
            OutOfBounds,
            ExcessiveDisplacement,
            InvalidUp,
        };

        void RequireRejectedMovementResult(const InvalidMovementEvidence evidence) {
            auto spawned = SpawnedActiveWorldWithController();
            auto resolver = GroundedMovementResolver(spawned.world->Descriptor());
            switch (evidence) {
                case InvalidMovementEvidence::OutOfBounds:
                    resolver.outOfBounds = true;
                    break;
                case InvalidMovementEvidence::ExcessiveDisplacement:
                    resolver.excessiveDisplacementMeters = spawned.world->Settings().Values().work.maximumDisplacementMetersPerTick + 1.0F;
                    break;
                case InvalidMovementEvidence::InvalidUp:
                    resolver.invalidUp = true;
                    break;
            }
            const CharacterTickObserver observer{.context = &resolver, .movementResult = MovementResolver::Resolve};
            REQUIRE(spawned.world->QueueMovementCommand(Movement(spawned.controller, 1, 1)).HasValue());
            RequireError(spawned.world->AdvanceFixedTick(FixedTick(1, observer)), CharacterErrors::PlacementInvalid);
            REQUIRE((spawned.world->PublishedTick() == CharacterPublishedTick{}));
            RequireError(spawned.world->ControllerLocomotionSnapshot(spawned.controller), CharacterErrors::InvalidState);
        }

        TEST_CASE("Character publishes complete immutable locomotion state and authoritative transforms",
                  "[physics][character][world][snapshot]") {
            auto spawned = SpawnedActiveWorldWithController();
            const auto controller = spawned.controller;
            auto &world = *spawned.world;
            RequireError(world.ControllerLocomotionSnapshot(controller), CharacterErrors::InvalidState);

            auto resolver = GroundedMovementResolver(world.Descriptor());
            const CharacterTickObserver observer{.context = &resolver, .movementResult = MovementResolver::Resolve};
            auto request = Movement(controller, 1, 1);
            request.desiredVelocityMetersPerSecond = Math::Vec3{3, 0, 0};
            REQUIRE(world.QueueMovementCommand(request).HasValue());
            REQUIRE(world.AdvanceFixedTick(FixedTick(1, observer)).HasValue());

            const auto snapshot = world.ControllerLocomotionSnapshot(controller);
            REQUIRE(snapshot.HasValue());
            REQUIRE(snapshot.Value().controller == controller);
            REQUIRE(snapshot.Value().movement.controller == controller);
            REQUIRE(snapshot.Value().transform.controller == controller);
            REQUIRE(snapshot.Value().tick == 1);
            REQUIRE(snapshot.Value().stateRevision == 1);
            REQUIRE(snapshot.Value().movement.grounded);
            REQUIRE(snapshot.Value().movement.platformAttached == false);
            REQUIRE(snapshot.Value().movement.collisions == (CharacterCollisionFlags::Ground | CharacterCollisionFlags::Sides));
            REQUIRE(snapshot.Value().movement.contactCount == 1);
            REQUIRE(snapshot.Value().movement.contacts[0].body.has_value());
            REQUIRE(snapshot.Value().movement.contacts[0].shape.world == world.Descriptor().physicsWorld);
            REQUIRE(snapshot.Value().transform.authority == CharacterTransformAuthority::CharacterController);
            REQUIRE(snapshot.Value().transform.position == Math::Vec3{1, 0, 0});
            REQUIRE(snapshot.Value().transform.grounded);
            REQUIRE(ValidateCharacterLocomotionSnapshot(snapshot.Value(), world.ControllerDescriptor(controller).Value()).HasValue());

            auto detachedCopy = world.ControllerTransform(controller).Value();
            detachedCopy.position = {100, 100, 100};
            detachedCopy.grounded = false;
            request = Movement(controller, 2, 2);
            REQUIRE(world.QueueMovementCommand(request).HasValue());
            REQUIRE(world.AdvanceFixedTick(FixedTick(2, observer)).HasValue());
            const auto next = world.ControllerLocomotionSnapshot(controller);
            REQUIRE(next.HasValue());
            REQUIRE(resolver.observedPrevious == Math::Vec3{1, 0, 0});
            REQUIRE(next.Value().transform.position == Math::Vec3{2, 0, 0});
            REQUIRE(next.Value().stateRevision == 2);
        }

        TEST_CASE("Character derives support transitions from committed state for custom movement providers",
                  "[physics][character][world][snapshot][airborne]") {
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            MovementResolver resolver;
            const CharacterTickObserver observer{.context = &resolver, .movementResult = MovementResolver::Resolve};
            constexpr std::array grounded{true, true, false, false, true};
            using enum CharacterGroundTransition;
            constexpr std::array transitions{Landed, None, LeftGround, None, Landed};
            for (std::size_t index{}; index < grounded.size(); ++index) {
                resolver = grounded[index] ? GroundedMovementResolver(world.Descriptor()) : MovementResolver{};
                const auto tick = static_cast<std::uint64_t>(index + 1);
                REQUIRE(world.QueueMovementCommand(Movement(spawned.controller, tick, tick)).HasValue());
                REQUIRE(world.AdvanceFixedTick(FixedTick(tick, observer)).HasValue());
                const auto snapshot = world.ControllerLocomotionSnapshot(spawned.controller).Value();
                REQUIRE(snapshot.movement.grounded == grounded[index]);
                REQUIRE(snapshot.movement.groundTransition == transitions[index]);
            }
        }

        TEST_CASE("Character publishes the backend-free baseline movement and heading intent",
                  "[physics][character][world][snapshot][baseline]") {
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            auto request = Movement(spawned.controller, 1, 1);
            const Math::Vec3 velocity{3, 0, 0};
            const auto heading = Math::Quaternion::FromAxisAngle({0, 1, 0}, Math::Pi / 2.0F);
            request.desiredVelocityMetersPerSecond = velocity;
            request.desiredHeading = heading;
            const auto input = FixedTick(1);
            REQUIRE(world.QueueMovementCommand(request).HasValue());
            REQUIRE(world.AdvanceFixedTick(input).HasValue());

            const auto snapshot = world.ControllerLocomotionSnapshot(spawned.controller);
            REQUIRE(snapshot.HasValue());
            const auto &movement = snapshot.Value().movement;
            const auto &transform = snapshot.Value().transform;
            const auto expectedPosition =
                velocity * static_cast<float>(static_cast<double>(input.fixedDelta.ToNanoseconds()) / 1'000'000'000.0);
            REQUIRE(movement.controller == spawned.controller);
            REQUIRE(movement.tick == 1);
            REQUIRE(movement.sequence == 1);
            REQUIRE(movement.finalPosition == expectedPosition);
            REQUIRE(movement.finalHeading == heading);
            REQUIRE(movement.achievedVelocityMetersPerSecond == velocity);
            REQUIRE(movement.up == Math::Vec3{0, 1, 0});
            REQUIRE(movement.groundNormal == Math::Vec3{0, 1, 0});
            REQUIRE_FALSE(movement.grounded);
            REQUIRE_FALSE(movement.platformAttached);
            REQUIRE(movement.groundingRevalidationRequired);
            REQUIRE(transform.position == expectedPosition);
            REQUIRE(transform.heading == heading);
            REQUIRE(transform.groundingRevalidationRequired);
            REQUIRE(transform.authority == CharacterTransformAuthority::CharacterController);
        }

        TEST_CASE("Character capsule sweep advances to the skin boundary and retains collision evidence",
                  "[physics][character][world][sweep][slide]") {
            auto spawned = SpawnedActiveWorldWithController();
            SweepProbe probe;
            probe.configuredHits[0] = SweepHit(spawned.world->Descriptor(), 7, {-1, 0, 0}, 0.05F);
            probe.configuredHitCount = 1;

            auto request = Movement(spawned.controller, 1, 1);
            request.desiredVelocityMetersPerSecond = Math::Vec3{6, 0, 0};
            auto input = FixedTick(1);
            input.query = probe.Context(spawned.world->Descriptor(), 1);
            REQUIRE(spawned.world->QueueMovementCommand(request).HasValue());
            REQUIRE(spawned.world->AdvanceFixedTick(input).HasValue());

            const auto snapshot = spawned.world->ControllerLocomotionSnapshot(spawned.controller);
            REQUIRE(snapshot.HasValue());
            REQUIRE(snapshot.Value().movement.finalPosition.x == Catch::Approx(0.03F).margin(1.0e-5F));
            REQUIRE(snapshot.Value().movement.achievedVelocityMetersPerSecond.x == Catch::Approx(1.8F).margin(1.0e-4F));
            REQUIRE(snapshot.Value().movement.collisions == CharacterCollisionFlags::Sides);
            REQUIRE(snapshot.Value().movement.contactCount == 1);
            REQUIRE(snapshot.Value().movement.contacts[0].normal == Math::Vec3{-1, 0, 0});
            const auto defaultMaterial = spawned.world->ControllerDescriptor(spawned.controller).Value().defaultMaterial;
            REQUIRE(snapshot.Value().movement.contacts[0].material.asset == defaultMaterial.asset);
            REQUIRE(snapshot.Value().movement.contacts[0].material.assetGeneration == defaultMaterial.assetGeneration);
            REQUIRE(snapshot.Value().movement.contacts[0].material.slot == defaultMaterial.slot);
            REQUIRE(spawned.world->TickStatistics().retainedContacts == 1);
            REQUIRE(probe.calls == 4);
        }

        TEST_CASE("Character capsule slide reduction is stable when simultaneous hits change callback order",
                  "[physics][character][world][sweep][determinism]") {
            const auto resolve = [](const bool reverse) {
                auto spawned = SpawnedActiveWorldWithController();
                SweepProbe probe;
                probe.configuredHits[0] = SweepHit(spawned.world->Descriptor(), 7, {-1, 0, 0}, 0.05F);
                probe.configuredHits[1] = SweepHit(spawned.world->Descriptor(), 8, {0, 0, -1}, 0.05F);
                probe.configuredHitCount = 2;
                probe.reverse = reverse;
                auto request = Movement(spawned.controller, 1, 1);
                request.desiredVelocityMetersPerSecond = Math::Vec3{6, 0, 6};
                auto input = FixedTick(1);
                input.query = probe.Context(spawned.world->Descriptor(), 1);
                REQUIRE(spawned.world->QueueMovementCommand(request).HasValue());
                REQUIRE(spawned.world->AdvanceFixedTick(input).HasValue());
                return spawned.world->ControllerLocomotionSnapshot(spawned.controller).Value();
            };

            const auto forward = resolve(false);
            const auto reversed = resolve(true);
            REQUIRE(forward.movement.finalPosition == reversed.movement.finalPosition);
            REQUIRE(forward.movement.achievedVelocityMetersPerSecond == reversed.movement.achievedVelocityMetersPerSecond);
            REQUIRE(forward.movement.collisions == CharacterCollisionFlags::Sides);
            REQUIRE(forward.movement.contactCount == 2);
            REQUIRE(forward.movement.contacts[0].normal == reversed.movement.contacts[0].normal);
            REQUIRE(forward.movement.contacts[1].normal == reversed.movement.contacts[1].normal);
            REQUIRE(Math::LengthSquared(forward.movement.achievedVelocityMetersPerSecond) <= 72.0F + 1.0e-4F);
        }

        TEST_CASE("Character rejects incomplete observer root feedback without consuming the admitted source",
                  "[physics][character][root-motion][root-feedback]") {
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            const auto before = world.ControllerTransform(spawned.controller).Value();
            const auto yaw = Math::Quaternion::FromAxisAngle({0, 1, 0}, Math::Pi / 2.F);
            auto request = Movement(spawned.controller, 1, 1);
            request.rootMotion = CharacterRootMotionIntent{{7, 11},
                                                           {{2, 0, 0}, yaw},
                                                           CharacterRootTranslation::Override,
                                                           CharacterRootRotation::Override};
            const CharacterRootMotionFeedback valid{request.rootMotion->source, {{1, 0, 0}, yaw}, {{0, 0, 1}, {0, 0, 0, -1}}};
            auto feedback = valid;
            auto &remaining = feedback.remaining;
            SECTION("Remainder lost") {
                remaining.translation = {};
            }
            SECTION("Remainder supplied in the starting frame instead of the applied frame") {
                remaining.translation = {1, 0, 0};
            }
            SECTION("Unexpected residual rotation") {
                remaining.rotation = yaw;
            }
            const auto resolve = [](void *context, const CharacterMovementRequest &command,
                                    const CharacterTransformPublication &previous) noexcept {
                const auto &motion = *static_cast<const CharacterRootMotionFeedback *>(context);
                CharacterMovementResult result{.controller = command.controller,
                                               .tick = command.tick,
                                               .sequence = command.sequence,
                                               .finalPosition = previous.position + motion.applied.translation,
                                               .finalHeading = motion.applied.rotation,
                                               .rootMotion = motion};
                return Result<CharacterMovementResult>::Success(result);
            };
            const CharacterTickObserver observer{.context = &feedback, .movementResult = resolve};
            REQUIRE(world.QueueMovementCommand(request).HasValue());
            RequireError(world.AdvanceFixedTick(FixedTick(1, observer)), CharacterErrors::RequestInvalid);
            CHECK(world.PublishedTick().completedTick == 0);
            CHECK(world.ControllerTransform(spawned.controller).Value().publicationRevision == before.publicationRevision);
            CHECK(world.ControllerLocomotionSnapshot(spawned.controller).HasError());

            request.tick = 2;
            request.sequence = 2;
            feedback = valid;
            REQUIRE(world.QueueMovementCommand(request).HasValue());
            REQUIRE(world.AdvanceFixedTick(FixedTick(2, observer)).HasValue());
            const auto committed = world.ControllerLocomotionSnapshot(spawned.controller).Value();
            REQUIRE(committed.movement.rootMotion);
            CHECK(committed.movement.rootMotion->source == request.rootMotion->source);
            CHECK(committed.movement.rootMotion->remaining.translation == valid.remaining.translation);
        }

        TEST_CASE("Character reports attributed root travel through the actual capsule wall sweep", "[physics][character][root-motion]") {
            auto spawned = SpawnedActiveWorldWithController();
            SweepProbe probe;
            probe.configuredHits[0] = SweepHit(spawned.world->Descriptor(), 7, {-1, 0, 0}, 0.05F);
            probe.configuredHitCount = 1;
            auto request = Movement(spawned.controller, 1, 1);
            request.desiredVelocityMetersPerSecond = Math::Vec3{0, 0, 6};
            request.rootMotion = CharacterRootMotionIntent{{7, 11}, {{0.1F, 0, 0}, {}}, CharacterRootTranslation::Additive};
            auto input = FixedTick(1);
            input.query = probe.Context(spawned.world->Descriptor(), 1);
            REQUIRE(spawned.world->QueueMovementCommand(request).HasValue());
            REQUIRE(spawned.world->AdvanceFixedTick(input).HasValue());
            const auto snapshot = spawned.world->ControllerLocomotionSnapshot(spawned.controller);
            REQUIRE(snapshot.HasValue());
            const auto &movement = snapshot.Value().movement;
            REQUIRE(movement.rootMotion.has_value());
            const auto &feedback = *movement.rootMotion;
            CHECK(feedback.source == request.rootMotion->source);
            CHECK(movement.finalPosition.x == Catch::Approx(0.03F / std::sqrt(2.0F)));
            CHECK(movement.finalPosition.z == Catch::Approx(0.1F));
            CHECK(feedback.applied.translation.x == Catch::Approx(movement.finalPosition.x));
            CHECK(feedback.applied.translation.z == Catch::Approx(0.0F).margin(1.0e-6F));
            CHECK((feedback.applied.translation + feedback.remaining.translation).x == Catch::Approx(0.1F));

            request.tick = 2;
            request.sequence = 2;
            CHECK(spawned.world->QueueMovementCommand(request).HasError());
        }

        TEST_CASE("Character consumes additive root travel canceled by gameplay before and after a ceiling clip",
                  "[physics][character][root-motion]") {
            auto spawned = SpawnedActiveWorldWithController();
            SweepProbe probe;
            auto input = FixedTick(1);
            auto request = Movement(spawned.controller, 1, 1);
            request.desiredVelocityMetersPerSecond = Math::Vec3{-15, 0, 0};
            const auto yaw = Math::Quaternion::FromAxisAngle({0, 1, 0}, Math::Pi / 2.0F);
            request.rootMotion = CharacterRootMotionIntent{{7, 11},
                                                           {{0.25F, 0, 0}, yaw},
                                                           CharacterRootTranslation::Additive,
                                                           CharacterRootRotation::Additive};
            float expectedRise{};
            SECTION("Backend-free movement") {
                REQUIRE_FALSE(input.query.sweep);
            }
            SECTION("Empty sweep") {
                input.query = probe.Context(spawned.world->Descriptor(), 1);
            }
            SECTION("Ceiling blocks only the vertical part") {
                request.rootMotion->delta.translation.y = 0.1F;
                probe.configuredHits[0] = SweepHit(spawned.world->Descriptor(), 7, {0, -1, 0}, 0.05F);
                probe.configuredHitCount = 1;
                input.query = probe.Context(spawned.world->Descriptor(), 1);
                expectedRise = 0.03F;
            }
            REQUIRE(spawned.world->QueueMovementCommand(request).HasValue());
            REQUIRE(spawned.world->AdvanceFixedTick(input).HasValue());
            const auto snapshot = spawned.world->ControllerLocomotionSnapshot(spawned.controller);
            REQUIRE(snapshot.HasValue());
            const auto &movement = snapshot.Value().movement;
            REQUIRE(movement.rootMotion);
            const auto &feedback = *movement.rootMotion;
            CHECK(movement.finalPosition.x == Catch::Approx(0.0F).margin(1.0e-6F));
            CHECK(feedback.applied.translation.x == Catch::Approx(0.25F));
            CHECK(feedback.applied.translation.y == Catch::Approx(expectedRise));
            CHECK(feedback.applied.rotation.y == Catch::Approx(yaw.y));
            CHECK(feedback.remaining.translation.y == Catch::Approx(request.rootMotion->delta.translation.y - expectedRise));
            CHECK(feedback.remaining.translation.z == Catch::Approx(0.0F).margin(1.0e-6F));
            CHECK(feedback.remaining.rotation.w == Catch::Approx(1.0F));
        }

        TEST_CASE("Character retains unswept root travel below the minimum movement distance", "[physics][character][root-motion]") {
            auto spawned = SpawnedActiveWorldWithController();
            SweepProbe probe;
            auto input = FixedTick(1);
            input.query = probe.Context(spawned.world->Descriptor(), 1);
            auto request = Movement(spawned.controller, 1, 1);
            request.rootMotion = CharacterRootMotionIntent{{7, 11}, {{0.0005F, 0, 0}, {}}, CharacterRootTranslation::Override};
            REQUIRE(spawned.world->QueueMovementCommand(request).HasValue());
            REQUIRE(spawned.world->AdvanceFixedTick(input).HasValue());
            const auto snapshot = spawned.world->ControllerLocomotionSnapshot(spawned.controller);
            REQUIRE(snapshot.HasValue());
            const auto &movement = snapshot.Value().movement;
            REQUIRE(movement.rootMotion);
            CHECK(movement.rootMotion->applied.translation == Math::Vec3{});
            CHECK(movement.rootMotion->remaining.translation == request.rootMotion->delta.translation);
        }

        TEST_CASE("Character root motion distinguishes explicit zero intent and preserves capsule up",
                  "[physics][character][root-motion]") {
            auto spawned = SpawnedActiveWorldWithController();
            auto request = Movement(spawned.controller, 1, 1);
            request.desiredVelocityMetersPerSecond = Math::Vec3{};
            const auto rootSwing = Math::Quaternion::FromAxisAngle({1, 0, 0}, Math::Pi / 3.0F);
            request.rootMotion = CharacterRootMotionIntent{{7, 11},
                                                           {{0.1F, 0, 0}, rootSwing},
                                                           CharacterRootTranslation::Suggest,
                                                           CharacterRootRotation::Additive};
            REQUIRE(spawned.world->QueueMovementCommand(request).HasValue());
            REQUIRE(spawned.world->AdvanceFixedTick(FixedTick(1)).HasValue());
            const auto first = spawned.world->ControllerLocomotionSnapshot(spawned.controller);
            REQUIRE(first.HasValue());
            REQUIRE(first.Value().movement.rootMotion.has_value());
            CHECK(first.Value().movement.finalPosition == Math::Vec3{});
            CHECK(first.Value().movement.finalHeading == Math::Quaternion::Identity());
            CHECK(first.Value().movement.rootMotion->remaining.translation.x == Catch::Approx(0.1F));
            CHECK(first.Value().movement.rootMotion->remaining.rotation.x == Catch::Approx(rootSwing.x));

            request.tick = 2;
            request.sequence = 2;
            request.desiredHeading = Math::Quaternion::FromAxisAngle({0, 1, 0}, Math::Pi);
            const auto yaw = Math::Quaternion::FromAxisAngle({0, 1, 0}, Math::Pi / 2.0F);
            request.rootMotion = CharacterRootMotionIntent{{8, 12},
                                                           {{0.1F, 0, 0}, yaw},
                                                           CharacterRootTranslation::Override,
                                                           CharacterRootRotation::Override};
            REQUIRE(spawned.world->QueueMovementCommand(request).HasValue());
            REQUIRE(spawned.world->AdvanceFixedTick(FixedTick(2)).HasValue());
            const auto second = spawned.world->ControllerLocomotionSnapshot(spawned.controller);
            REQUIRE(second.HasValue());
            REQUIRE(second.Value().movement.rootMotion.has_value());
            CHECK(second.Value().movement.finalPosition.x == Catch::Approx(0.1F));
            CHECK(second.Value().movement.finalHeading.y == Catch::Approx(yaw.y));
            CHECK(second.Value().movement.up == Math::Vec3{0, 1, 0});
            CHECK(second.Value().movement.rootMotion->remaining.rotation.w == Catch::Approx(1.0F));
        }

        TEST_CASE("Scene Character teleport publishes only on commit and retries after abort", "[physics][character][scene-teleport]") {
            using Detail::CharacterSceneFixedAccess;
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            const auto before = world.ControllerTransform(spawned.controller).Value();
            OverlapProbe probe{.calls = 1};
            const CharacterTeleportRequest request{spawned.controller, 1, {0.25F, 1, 0.5F}};
            const Detail::CharacterSceneFixedInput input{.delta = FixedTick(1).fixedDelta,
                                                         .query = probe.Context(world.Descriptor(), 1),
                                                         .teleport = request};
            REQUIRE(CharacterSceneFixedAccess::Stage(world, {1, 1}, input).HasValue());
            CHECK(world.ControllerTransform(spawned.controller).Value().position == before.position);
            CHECK(world.PublishedTick().completedTick == 0);
            CHECK(world.QueueMovementCommand(Movement(spawned.controller, 1, 1)).HasError());

            CharacterSceneFixedAccess::Abort(world, {1, 1});
            CHECK(world.ControllerTransform(spawned.controller).Value().position == before.position);
            CHECK(world.PublishedTick().completedTick == 0);
            REQUIRE(CharacterSceneFixedAccess::Stage(world, {1, 2}, input).HasValue());
            CharacterSceneFixedAccess::Commit(world, {1, 2});
            const auto placed = world.ControllerTransform(spawned.controller).Value();
            CHECK(placed.position == request.targetPosition);
            CHECK(placed.sourceTick == 1);
            CHECK(placed.publicationRevision == before.publicationRevision + 1);
            CHECK(placed.groundingRevalidationRequired);
            CHECK(world.PublishedTick().completedTick == 1);
            CHECK(world.PublishedTick().appliedCommands == 1);
        }

        TEST_CASE("An obstructed scene teleport leaves Character state and tick available for a clear retry",
                  "[physics][character][scene-teleport]") {
            using Detail::CharacterSceneFixedAccess;
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            const auto before = world.ControllerTransform(spawned.controller).Value();
            OverlapProbe probe{.alwaysOverlapping = true};
            const CharacterTeleportRequest request{spawned.controller, 1, {0.25F, 1, 0.5F}};
            const Detail::CharacterSceneFixedInput input{.delta = FixedTick(1).fixedDelta,
                                                         .query = probe.Context(world.Descriptor(), 1),
                                                         .teleport = request};
            RequireError(CharacterSceneFixedAccess::Stage(world, {1, 1}, input), CharacterErrors::PlacementInvalid);
            CHECK(world.ControllerTransform(spawned.controller).Value().position == before.position);
            CHECK(world.PublishedTick().completedTick == 0);
            probe.alwaysOverlapping = false;
            REQUIRE(CharacterSceneFixedAccess::Stage(world, {1, 2}, input).HasValue());
            CharacterSceneFixedAccess::Commit(world, {1, 2});
            CHECK(world.ControllerTransform(spawned.controller).Value().position == request.targetPosition);
        }

        TEST_CASE("An optional blocked teleport leaves the paired Scene tick able to commit", "[physics][character][scene-teleport]") {
            using Detail::CharacterSceneFixedAccess;
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            const auto before = world.ControllerTransform(spawned.controller).Value();
            OverlapProbe probe{.alwaysOverlapping = true};
            const CharacterTeleportRequest request{spawned.controller, 1, {0.25F, 1, 0.5F}};
            const Detail::CharacterSceneFixedInput input{.delta = FixedTick(1).fixedDelta,
                                                         .query = probe.Context(world.Descriptor(), 1),
                                                         .teleport = request,
                                                         .skipUnavailableTeleport = true};
            REQUIRE(CharacterSceneFixedAccess::Stage(world, {1, 1}, input).HasValue());
            CharacterSceneFixedAccess::Commit(world, {1, 1});
            CHECK(world.ControllerTransform(spawned.controller).Value().position == before.position);
            CHECK(world.PublishedTick().completedTick == 1);
            CHECK(world.PublishedTick().appliedCommands == 0);
        }

        TEST_CASE("Cancellation after teleport staging leaves only the tick publication", "[physics][character][scene-teleport]") {
            using Detail::CharacterSceneFixedAccess;
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            const auto before = world.ControllerTransform(spawned.controller).Value();
            OverlapProbe probe{.calls = 1};
            CancellationSource lifetime;
            const Detail::CharacterSceneFixedInput input{.delta = FixedTick(1).fixedDelta,
                                                         .query = probe.Context(world.Descriptor(), 1),
                                                         .teleport = CharacterTeleportRequest{spawned.controller, 1, {0.25F, 1, 0.5F}},
                                                         .teleportLifetime = lifetime.Token()};
            REQUIRE(CharacterSceneFixedAccess::Stage(world, {1, 1}, input).HasValue());
            lifetime.RequestCancellation();
            CharacterSceneFixedAccess::Commit(world, {1, 1});
            const auto after = world.ControllerTransform(spawned.controller).Value();
            CHECK(after.position == before.position);
            CHECK(after.publicationRevision == before.publicationRevision);
            CHECK(world.PublishedTick().completedTick == 1);
            CHECK(world.PublishedTick().appliedCommands == 0);
        }

        TEST_CASE("Scene Character teleport rejects game and Animation movement for the same controller and tick",
                  "[physics][character][scene-teleport]") {
            using Detail::CharacterSceneFixedAccess;
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            OverlapProbe probe{.calls = 1};
            const auto quantum = FixedTick(1).fixedDelta;
            const CharacterTeleportRequest request{spawned.controller, 1, {0.25F, 1, 0.5F}};
            const std::array roots{
                Detail::CharacterSceneRootMotion{spawned.controller, CharacterRootMotionIntent{{1, 1}, {{0.1F, 0, 0}, {}}}}};
            Detail::CharacterSceneFixedInput input{.delta = quantum,
                                                   .query = probe.Context(world.Descriptor(), 1),
                                                   .rootMotion = roots,
                                                   .teleport = request};
            RequireError(CharacterSceneFixedAccess::Stage(world, {1, 1}, input), CharacterErrors::CommandOrderInvalid);
            input.rootMotion = {};
            REQUIRE(world.QueueMovementCommand(Movement(spawned.controller, 1, 1)).HasValue());
            RequireError(CharacterSceneFixedAccess::Stage(world, {1, 2}, input), CharacterErrors::CommandOrderInvalid);
            CHECK(probe.calls == 1);
            CHECK(world.PublishedTick().completedTick == 0);
            CHECK(world.TickStatistics().pendingCommands == 1);

            REQUIRE(CharacterSceneFixedAccess::Stage(world, {1, 3}, {.delta = quantum}).HasValue());
            CharacterSceneFixedAccess::Commit(world, {1, 3});
            CHECK(world.PublishedTick().completedTick == 1);
        }

        TEST_CASE("Character movement journal owns complete ordered frames and retries through the ordinary Scene solver",
                  "[physics][character][journal]") {
            using Access = Detail::CharacterSceneFixedAccess;
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            const auto delta = FixedTick(1).fixedDelta;
            auto journal = Access::PrepareJournal(world, 2, 2).Value();
            std::array commands{Movement(spawned.controller, 1, 2), Movement(spawned.controller, 1, 1)};
            commands[0].desiredVelocityMetersPerSecond = Math::Vec3{6, 0, 0};
            const Detail::CharacterSceneFixedInput input{.delta = delta, .history = journal.get()};
            CHECK(Access::Stage(world, {1, 1}, input).HasError());
            const auto before = Tests::AllocationProbe::Count();
            const auto recorded = Access::Record(world, *journal, 1, delta, commands);
            const auto after = Tests::AllocationProbe::Count();
            REQUIRE(recorded.HasValue());
            CHECK(after == before);
            CHECK(journal->Size() == 1);
            CHECK(Access::Record(world, *journal, 1, delta, commands).HasError());
            commands[0].desiredVelocityMetersPerSecond = Math::Vec3{30, 0, 0};
            REQUIRE(Access::Stage(world, {1, 2}, input).HasValue());
            CHECK(world.QueueMovementCommand(Movement(spawned.controller, 2, 1)).HasError());
            const auto staged = Access::ReadMovement(world, {1, 2}, spawned.controller);
            REQUIRE(staged.HasValue());
            REQUIRE(staged.Value());
            CHECK(staged.Value()->finalPosition.x == Catch::Approx(0.1F));
            Access::Abort(world, {1, 2});
            CHECK(world.PublishedTick().completedTick == 0);
            CHECK(world.TickStatistics().pendingCommands == 0);
            REQUIRE(Access::Stage(world, {1, 3}, input).HasValue());
            Access::Commit(world, {1, 3});
            REQUIRE(world.PublishedTick().appliedCommands == 1);
            CHECK(world.ControllerTransform(spawned.controller).Value().position.x == Catch::Approx(0.1F));
            CHECK(world.QueueMovementCommand(Movement(spawned.controller, 2, 2)).HasError());
            const auto next = Movement(spawned.controller, 2, 3);
            const auto full = Access::Record(world, *journal, 2, delta, std::array{next});
            REQUIRE(full.HasError());
            CHECK(full.ErrorValue().code.Value() == CharacterErrors::CapacityExceeded.code.Value());
            REQUIRE(Access::Record(world, *journal, 2, delta, {}).HasValue());
            REQUIRE(Access::Stage(world, {2, 4}, input).HasValue());
            Access::Commit(world, {2, 4});
            CHECK(world.PublishedTick().appliedCommands == 0);
            CHECK(world.ControllerTransform(spawned.controller).Value().position.x == Catch::Approx(0.1F));
            CHECK(Access::Record(world, *journal, 3, delta, {}).HasError());
        }

        TEST_CASE("Character movement journal rejects incomplete history and stale routing without consuming live input",
                  "[physics][character][journal]") {
            using Access = Detail::CharacterSceneFixedAccess;
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            const auto delta = FixedTick(1).fixedDelta;
            auto journal = Access::PrepareJournal(world, 2, 2).Value();
            const auto first = Movement(spawned.controller, 1, 1);
            CHECK(Access::Record(world, *journal, 2, delta, {}).HasError());
            CHECK(Access::Record(world, *journal, 1, delta, std::array{first, first}).HasError());
            const auto gap = Movement(spawned.controller, 1, 3);
            CHECK(Access::Record(world, *journal, 1, delta, std::array{first, gap}).HasError());
            CHECK(journal->Size() == 0);
            REQUIRE(Access::Record(world, *journal, 1, delta, std::array{first}).HasValue());
            const Detail::CharacterSceneFixedInput input{.delta = delta, .history = journal.get()};
            SECTION("A reused slot never receives its previous generation's command") {
                auto prepared = PreparedWorld(1);
                const auto descriptor = ControllerDescriptor(prepared->Descriptor());
                const auto old = prepared->CreateController(descriptor).Value();
                REQUIRE(prepared->DestroyController(old).HasValue());
                const auto replacement = prepared->CreateController(descriptor).Value();
                CHECK(replacement.slot.index == old.slot.index);
                CHECK(replacement.slot.generation != old.slot.generation);
                REQUIRE(prepared->Activate().HasValue());
                auto recorded = Access::PrepareJournal(*prepared, 1, 1).Value();
                RequireError(Access::Record(*prepared, *recorded, 1, delta, std::array{Movement(old, 1, 1)}), CharacterErrors::HandleStale);
                CHECK(recorded->Size() == 0);
                REQUIRE(Access::Record(*prepared, *recorded, 1, delta, std::array{Movement(replacement, 1, 1)}).HasValue());
            }
            SECTION("Live commands remain available after rejected replay") {
                REQUIRE(world.QueueMovementCommand(first).HasValue());
                CHECK(Access::Stage(world, {1, 1}, input).HasError());
                CHECK(world.TickStatistics().pendingCommands == 1);
                REQUIRE(Access::Stage(world, {1, 2}, {.delta = delta}).HasValue());
                Access::Commit(world, {1, 2});
                CHECK(world.PublishedTick().appliedCommands == 1);
            }
            SECTION("Only live input blocks replay and revoked future commands cannot occupy the queue") {
                auto cancelled = world.IssueCapability().Value();
                auto active = world.IssueCapability().Value();
                REQUIRE(cancelled.QueueMovementCommand(Movement(spawned.controller, 2, 2)).Value().status ==
                        CharacterCommandAdmissionStatus::Deferred);
                REQUIRE(active.QueueMovementCommand(first).Value().status == CharacterCommandAdmissionStatus::Deferred);
                cancelled.Revoke();
                RequireError(Access::Stage(world, {1, 1}, input), CharacterErrors::InvalidState);
                CHECK(world.TickStatistics().pendingCommands == 1);
                active.Revoke();
                REQUIRE(Access::Stage(world, {1, 2}, input).HasValue());
                Access::Abort(world, {1, 2});
                CHECK(world.TickStatistics().pendingCommands == 0);
                CHECK(world.PublishedTick().completedTick == 0);
                REQUIRE(Access::Stage(world, {1, 3}, input).HasValue());
                Access::Commit(world, {1, 3});
                CHECK(world.PublishedTick().appliedCommands == 1);
                CHECK(world.PublishedTick().completedTick == 1);
            }
            SECTION("Mismatched quantum and world identity never stage") {
                CHECK(Access::Stage(world, {1, 1}, {.delta = Duration::FromNanoseconds(1), .history = journal.get()}).HasError());
                auto foreign = SpawnedActiveWorldWithController();
                CHECK(Access::Stage(*foreign.world, {1, 1}, input).HasError());
                CHECK(world.PublishedTick().completedTick == 0);
                CHECK(foreign.world->PublishedTick().completedTick == 0);
            }
        }

        TEST_CASE("Scene Character root feedback stays private until the exact attempt commits", "[physics][character][root-motion]") {
            using Detail::CharacterSceneFixedAccess;
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            const auto original = world.ControllerTransform(spawned.controller);
            REQUIRE(original.HasValue());
            const auto fixed = FixedTick(1);
            const Detail::CharacterSceneFixedInput input{.delta = fixed.fixedDelta};
            const Detail::CharacterSceneTickAttempt first{1, 11};
            const Detail::CharacterSceneTickAttempt staleIntent{1, 12};
            const Detail::CharacterSceneTickAttempt retry{1, 13};
            auto request = Movement(spawned.controller, 1, 1);
            request.rootMotion = CharacterRootMotionIntent{{7, first.attempt}, {{0.1F, 0, 0}, {}}};
            REQUIRE(world.QueueMovementCommand(request).HasValue());
            REQUIRE(CharacterSceneFixedAccess::Stage(world, first, input).HasValue());
            const auto pending = CharacterSceneFixedAccess::ReadRootMotion(world, first, spawned.controller);
            REQUIRE(pending.HasValue());
            REQUIRE(pending.Value().has_value());
            CHECK(pending.Value()->applied.translation.x == Catch::Approx(0.1F));
            const auto beforeCommit = world.ControllerTransform(spawned.controller);
            REQUIRE(beforeCommit.HasValue());
            CHECK(beforeCommit.Value().position == original.Value().position);
            CHECK(beforeCommit.Value().publicationRevision == original.Value().publicationRevision);
            CHECK(world.PublishedTick().completedTick == 0);
            CHECK(world.TickStatistics().pendingCommands == 1);
            CHECK(world.AdvanceFixedTick(fixed).HasError());

            ++request.sequence;
            request.rootMotion->source.attempt = retry.attempt;
            CHECK(world.QueueMovementCommand(request).HasError());
            CharacterSceneFixedAccess::Abort(world, first);
            CHECK(CharacterSceneFixedAccess::ReadRootMotion(world, first, spawned.controller).HasError());
            CHECK(CharacterSceneFixedAccess::Stage(world, first, input).HasError());
            CHECK(CharacterSceneFixedAccess::Stage(world, staleIntent, input).HasError());
            REQUIRE(world.QueueMovementCommand(request).HasValue());
            REQUIRE(CharacterSceneFixedAccess::Stage(world, retry, input).HasValue());
            CharacterSceneFixedAccess::Abort(world, first);
            CHECK(CharacterSceneFixedAccess::ReadRootMotion(world, first, spawned.controller).HasError());
            const auto replacement = CharacterSceneFixedAccess::ReadRootMotion(world, retry, spawned.controller);
            REQUIRE(replacement.HasValue());
            REQUIRE(replacement.Value().has_value());
            CHECK(replacement.Value()->source == request.rootMotion->source);
            CharacterSceneFixedAccess::Commit(world, retry);
            CHECK(world.ControllerTransform(spawned.controller).Value().position.x == Catch::Approx(0.1F));
            CHECK(world.PublishedTick().completedTick == 1);
            CHECK(world.PublishedTick().appliedCommands == 1);
            CHECK(world.TickStatistics().pendingCommands == 0);
            CHECK(CharacterSceneFixedAccess::ReadRootMotion(world, retry, spawned.controller).HasError());
        }

        TEST_CASE("Scene Character shutdown retires the staged attempt and drains commands", "[physics][character][root-motion]") {
            using Detail::CharacterSceneFixedAccess;
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            const Detail::CharacterSceneTickAttempt attempt{1, 1};
            REQUIRE(world.QueueMovementCommand(Movement(spawned.controller, 1, 1)).HasValue());
            REQUIRE(CharacterSceneFixedAccess::Stage(world, attempt, {.delta = FixedTick(1).fixedDelta}).HasValue());
            world.Shutdown();
            CharacterSceneFixedAccess::Abort(world, attempt);
            CHECK(world.State() == CharacterWorldState::Destroyed);
            CHECK(world.ActiveControllerCount() == 0);
            CHECK(world.TickStatistics().pendingCommands == 0);
            CHECK(world.PublishedTick().completedTick == 0);
            CHECK(CharacterSceneFixedAccess::ReadRootMotion(world, attempt, spawned.controller).HasError());
        }

        TEST_CASE("Character rechecks queued root motion after a Scene-only source advances",
                  "[physics][character][root-motion]") {
            using Detail::CharacterSceneFixedAccess;
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            auto future = Movement(spawned.controller, 2, 1);
            future.rootMotion = CharacterRootMotionIntent{{8, 2}, {{0.2F, 0, 0}, {}}, CharacterRootTranslation::Override};
            REQUIRE(world.QueueMovementCommand(future).HasValue());

            const std::array roots{Detail::CharacterSceneRootMotion{spawned.controller, {{8, 1}, {{0.1F, 0, 0}, {}}}}};
            REQUIRE(CharacterSceneFixedAccess::Stage(world, {1, 1}, {.delta = FixedTick(1).fixedDelta, .rootMotion = roots}).HasValue());
            CharacterSceneFixedAccess::Commit(world, {1, 1});

            const Detail::CharacterSceneFixedInput input{.delta = FixedTick(2).fixedDelta};
            const auto stale = CharacterSceneFixedAccess::Stage(world, {2, 2}, input);
            REQUIRE(stale.HasError());
            CHECK(stale.ErrorValue().code.Value() == CharacterErrors::CommandOrderInvalid.code.Value());
            CHECK(world.PublishedTick().completedTick == 1);
            CHECK(world.TickStatistics().pendingCommands == 1);
            CHECK(world.ControllerTransform(spawned.controller).Value().position.x == Catch::Approx(0.1F));

            ++future.sequence;
            future.rootMotion->source = {9, 3};
            REQUIRE(world.QueueMovementCommand(future).HasValue());
            REQUIRE(CharacterSceneFixedAccess::Stage(world, {2, 3}, input).HasValue());
            CharacterSceneFixedAccess::Commit(world, {2, 3});
            CHECK(world.ControllerTransform(spawned.controller).Value().position.x == Catch::Approx(0.3F));
            CHECK(world.TickStatistics().pendingCommands == 0);
        }

        TEST_CASE("Scene root motion combines with the selected gameplay command and preserves its sequence",
                  "[physics][character][root-motion]") {
            using Detail::CharacterSceneFixedAccess;
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            const std::array roots{Detail::CharacterSceneRootMotion{spawned.controller, {{8, 1}, {{0.1F, 0, 0}, {}}}}};
            REQUIRE(CharacterSceneFixedAccess::Stage(world, {1, 1}, {.delta = FixedTick(1).fixedDelta, .rootMotion = roots}).HasValue());
            CharacterSceneFixedAccess::Commit(world, {1, 1});
            CHECK(world.ControllerTransform(spawned.controller).Value().position.x == Catch::Approx(0.1F));

            auto gameplay = Movement(spawned.controller, 2, 1);
            gameplay.desiredVelocityMetersPerSecond = Math::Vec3{};
            REQUIRE(world.QueueMovementCommand(gameplay).HasValue());
            auto following = roots;
            following.front().intent.source = {9, 2};
            REQUIRE(
                CharacterSceneFixedAccess::Stage(world, {2, 2}, {.delta = FixedTick(2).fixedDelta, .rootMotion = following}).HasValue());
            const auto feedback = CharacterSceneFixedAccess::ReadRootMotion(world, {2, 2}, spawned.controller);
            REQUIRE(feedback.HasValue());
            REQUIRE(feedback.Value());
            CHECK(feedback.Value()->applied.translation == Math::Vec3{});
            CHECK(feedback.Value()->remaining.translation.x == Catch::Approx(0.1F));
            CharacterSceneFixedAccess::Commit(world, {2, 2});
            CHECK(world.ControllerTransform(spawned.controller).Value().position.x == Catch::Approx(0.1F));
            CHECK(world.QueueMovementCommand(Movement(spawned.controller, 3, 1)).HasError());
        }

        TEST_CASE("Character capsule sweep rejects stale snapshots and malformed hit evidence without publication",
                  "[physics][character][world][sweep][validation]") {
            auto spawned = SpawnedActiveWorldWithController();
            SweepProbe probe;
            probe.configuredHits[0] = SweepHit(spawned.world->Descriptor(), 7, {}, 0.05F);
            probe.configuredHitCount = 1;
            auto request = Movement(spawned.controller, 1, 1);
            request.desiredVelocityMetersPerSecond = Math::Vec3{6, 0, 0};
            auto input = FixedTick(1);
            input.query = probe.Context(spawned.world->Descriptor(), 2);
            REQUIRE(spawned.world->QueueMovementCommand(request).HasValue());
            RequireError(spawned.world->AdvanceFixedTick(input), CharacterErrors::QuerySnapshotStale);
            REQUIRE((spawned.world->PublishedTick() == CharacterPublishedTick{}));

            request = Movement(spawned.controller, 2, 2);
            request.desiredVelocityMetersPerSecond = Math::Vec3{6, 0, 0};
            REQUIRE(spawned.world->QueueMovementCommand(request).HasValue());
            input = FixedTick(2);
            input.query = probe.Context(spawned.world->Descriptor(), 2);
            RequireError(spawned.world->AdvanceFixedTick(input), CharacterErrors::DescriptorInvalid);
            REQUIRE((spawned.world->PublishedTick() == CharacterPublishedTick{}));
        }

        TEST_CASE("Character rejects malformed movement evidence without publishing and shuts down terminally",
                  "[physics][character][world][snapshot][lifecycle]") {
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            auto resolver = GroundedMovementResolver(world.Descriptor());
            resolver.invalidIdentity = true;
            const CharacterTickObserver observer{.context = &resolver, .movementResult = MovementResolver::Resolve};
            REQUIRE(world.QueueMovementCommand(Movement(spawned.controller, 1, 1)).HasValue());
            RequireError(world.AdvanceFixedTick(FixedTick(1, observer)), CharacterErrors::RequestInvalid);
            REQUIRE((world.PublishedTick() == CharacterPublishedTick{}));
            REQUIRE(world.ControllerTransform(spawned.controller).Value().position == Math::Vec3{});
            RequireError(world.ControllerLocomotionSnapshot(spawned.controller), CharacterErrors::InvalidState);

            world.Shutdown();
            REQUIRE(world.State() == CharacterWorldState::Destroyed);
            RequireError(world.ControllerTransform(spawned.controller), CharacterErrors::InvalidState);
            RequireError(world.ControllerLocomotionSnapshot(spawned.controller), CharacterErrors::InvalidState);
            world.Shutdown();
        }

        TEST_CASE("Character rejects movement results outside the Physics local-origin envelope",
                  "[physics][character][world][snapshot][validation]") {
            RequireRejectedMovementResult(InvalidMovementEvidence::OutOfBounds);
        }

        TEST_CASE("Character rejects movement results beyond the fixed-tick displacement bound",
                  "[physics][character][world][snapshot][validation]") {
            RequireRejectedMovementResult(InvalidMovementEvidence::ExcessiveDisplacement);
        }

        TEST_CASE("Character rejects movement results that change the controller up axis",
                  "[physics][character][world][snapshot][validation]") {
            RequireRejectedMovementResult(InvalidMovementEvidence::InvalidUp);
        }

        TEST_CASE("Character steady-state command movement does not allocate after preparation",
                  "[physics][character][world][command][allocation]") {
            auto [world, controllers] = ActiveWorldWithControllers();
            const auto before = Tests::AllocationProbe::Count();

            REQUIRE(world->QueueMovementCommand(Movement(controllers.front(), 1, 1)).HasValue());
            REQUIRE(world->AdvanceFixedTick(FixedTick(1)).HasValue());
            REQUIRE(Tests::AllocationProbe::Count() == before);
        }

        TEST_CASE("Character capsule sweep resolution does not allocate after preparation",
                  "[physics][character][world][sweep][allocation]") {
            auto spawned = SpawnedActiveWorldWithController();
            SweepProbe probe;
            probe.configuredHits[0] = SweepHit(spawned.world->Descriptor(), 7, {-1, 0, 0}, 0.05F);
            probe.configuredHitCount = 1;
            auto request = Movement(spawned.controller, 1, 1);
            request.desiredVelocityMetersPerSecond = Math::Vec3{6, 0, 0};
            auto input = FixedTick(1);
            input.query = probe.Context(spawned.world->Descriptor(), 1);
            const auto before = Tests::AllocationProbe::Count();

            REQUIRE(spawned.world->QueueMovementCommand(request).HasValue());
            REQUIRE(spawned.world->AdvanceFixedTick(input).HasValue());
            REQUIRE(Tests::AllocationProbe::Count() == before);
        }

        TEST_CASE("Resolve observers cannot see controller state from a later tick than the published marker",
                  "[physics][character][world][publication-fence]") {
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;

            struct Observation final {
                CharacterWorld &world;
                CharacterControllerHandle handle;
                MovementResolver resolver;
                std::array<std::uint64_t, 3> markers{}, snapshots{}, revisions{};
                std::array<float, 3> positions{};
                bool stop{};
            } observed{world, spawned.controller, GroundedMovementResolver(world.Descriptor())};

            CharacterTickObserver observer{.context = &observed};
            observer.movementResult = [](void *context, const CharacterMovementRequest &command,
                                         const CharacterTransformPublication &previous) noexcept {
                return MovementResolver::Resolve(&static_cast<Observation *>(context)->resolver, command, previous);
            };
            observer.phase = [](void *context, CharacterTickPhase phase, std::uint64_t) noexcept {
                auto &state = *static_cast<Observation *>(context);
                const auto index = static_cast<std::size_t>(phase);
                state.markers[index] = state.world.PublishedTick().completedTick;
                state.positions[index] = state.world.ControllerTransform(state.handle).Value().position.x;
                if (const auto copy = state.world.ControllerLocomotionSnapshot(state.handle); copy.HasValue()) {
                    state.snapshots[index] = copy.Value().tick;
                    state.revisions[index] = copy.Value().stateRevision;
                }
                if (state.stop && phase == CharacterTickPhase::ResolveMovement)
                    state.world.Shutdown();
            };
            REQUIRE(world.QueueMovementCommand(Movement(spawned.controller, 1, 1)).HasValue());
            REQUIRE(world.AdvanceFixedTick(FixedTick(1, observer)).HasValue());
            CHECK(observed.markers == std::array<std::uint64_t, 3>{0, 0, 1});
            CHECK(observed.snapshots == observed.markers);
            CHECK(observed.positions == std::array<float, 3>{0, 0, 1});
            REQUIRE(world.QueueMovementCommand(Movement(spawned.controller, 2, 2)).HasValue());
            SECTION("a completed step publishes both the record and its marker") {
                REQUIRE(world.AdvanceFixedTick(FixedTick(2, observer)).HasValue());
                CHECK(observed.markers == std::array<std::uint64_t, 3>{1, 1, 2});
                CHECK(observed.snapshots == observed.markers);
                CHECK(observed.revisions == observed.markers);
                CHECK(observed.positions == std::array<float, 3>{1, 1, 2});
            }
            SECTION("shutdown in the observer exposes only the previous completed state") {
                observed.stop = true;
                RequireError(world.AdvanceFixedTick(FixedTick(2, observer)), CharacterErrors::InvalidState);
                CHECK(observed.snapshots[1] == 1);
                CHECK(observed.positions[1] == 1);
                CHECK(world.State() == CharacterWorldState::Destroyed);
                CHECK(world.PublishedTick().completedTick == 1);
            }
        }

        TEST_CASE("Character fixed ticks canonically order commands and select the final replacement",
                  "[physics][character][world][command]") {
            auto [world, controllers] = ActiveWorldWithControllers(2);
            const auto [first, second] = controllers;

            REQUIRE(world->QueueMovementCommand(Movement(second, 1, 5)).Value().status == CharacterCommandAdmissionStatus::Deferred);
            REQUIRE(world->QueueMovementCommand(Movement(first, 1, 2)).Value().status == CharacterCommandAdmissionStatus::Deferred);
            REQUIRE(world->QueueMovementCommand(Movement(first, 1, 3)).Value().status == CharacterCommandAdmissionStatus::Deferred);

            CommandTrace trace;
            REQUIRE(world->AdvanceFixedTick(FixedTick(1, trace.Observer())).HasValue());
            REQUIRE(trace.phaseCount == 3);
            REQUIRE(trace.phases == std::array{CharacterTickPhase::FreezeCommands, CharacterTickPhase::ResolveMovement,
                                               CharacterTickPhase::PublishCompletedTick});
            REQUIRE(trace.movementCount == 2);
            REQUIRE(trace.movements[0].controller == first);
            REQUIRE(trace.movements[0].sequence == 3);
            REQUIRE(trace.movements[1].controller == second);
            REQUIRE(trace.movements[1].sequence == 5);
            REQUIRE((world->PublishedTick() == CharacterPublishedTick{1, 1, 2}));

            RequireError(world->QueueMovementCommand(Movement(first, 2, 2)), CharacterErrors::CommandOrderInvalid);
            trace = {};
            REQUIRE(world->AdvanceFixedTick(FixedTick(2, trace.Observer())).HasValue());
            REQUIRE(trace.movementCount == 0);
            REQUIRE((world->PublishedTick() == CharacterPublishedTick{2, 2, 0}));
            RequireError(world->QueueMovementCommand(Movement(first, 2, 6)), CharacterErrors::CommandOrderInvalid);

            const auto statistics = world->TickStatistics();
            REQUIRE(statistics.completedTicks == 2);
            REQUIRE(statistics.admittedCommands == 3);
            REQUIRE(statistics.rejectedCommands == 2);
            REQUIRE(statistics.pendingCommands == 0);
            REQUIRE(statistics.maximumCommandDepth == 3);
        }

        TEST_CASE("Character fixed ticks reject foreign owner threads without closing the command frame",
                  "[physics][character][world][command][thread]") {
            auto [world, controllers] = ActiveWorldWithControllers();
            const auto handle = controllers.front();
            REQUIRE(world->QueueMovementCommand(Movement(handle, 1, 1)).HasValue());

            std::optional<Result<void>> tickResult;
            std::thread foreign([&] {
                tickResult = world->AdvanceFixedTick(FixedTick(1));
            });
            foreign.join();
            REQUIRE(tickResult.has_value());
            RequireError(*tickResult, CharacterErrors::InvalidState);
            REQUIRE((world->PublishedTick() == CharacterPublishedTick{}));
            REQUIRE(world->TickStatistics().pendingCommands == 1);
            REQUIRE(world->AdvanceFixedTick(FixedTick(1)).HasValue());
            REQUIRE((world->PublishedTick() == CharacterPublishedTick{1, 1, 1}));
        }

        TEST_CASE("Character admission leaves every accepted tick drainable under command pressure",
                  "[physics][character][world][command][capacity]") {
            CharacterWorldSettingsDescriptor values;
            values.capacities.maximumControllers = 2;
            values.capacities.maximumQueuedCommands = 2;
            values.work.maximumCommandsPerTick = 1;
            const auto settings = CharacterWorldSettings::Capture(values);
            REQUIRE(settings.HasValue());
            auto prepared = CharacterWorld::Prepare(WorldDescriptor(), settings.Value());
            REQUIRE(prepared.HasValue());
            auto world = std::move(prepared).Value();
            const auto first = world->CreateController(ControllerDescriptor(world->Descriptor())).Value();
            const auto second = world->CreateController(ControllerDescriptor(world->Descriptor())).Value();
            REQUIRE(world->Activate().HasValue());

            REQUIRE(world->QueueMovementCommand(Movement(first, 1, 1)).HasValue());
            RequireError(world->QueueMovementCommand(Movement(first, 1, 1)), CharacterErrors::CommandOrderInvalid);
            const auto overflow = world->QueueMovementCommand(Movement(second, 1, 1));
            REQUIRE(overflow.HasValue());
            REQUIRE(overflow.Value().status == CharacterCommandAdmissionStatus::RejectedFull);
            CHECK(overflow.Value().pendingCommands == 1);
            // The rejected sequence remains available for a future frame.
            REQUIRE(world->QueueMovementCommand(Movement(second, 2, 1)).Value().status == CharacterCommandAdmissionStatus::Deferred);
            REQUIRE(world->QueueMovementCommand(Movement(first, 3, 2)).Value().status == CharacterCommandAdmissionStatus::RejectedFull);
            CHECK(world->TickStatistics().commandOverflowCount == 2);
            REQUIRE(world->TickStatistics().pendingCommands == 2);
            RequireError(world->AdvanceFixedTick(FixedTick(2)), CharacterErrors::CommandOrderInvalid);
            auto invalid = FixedTick(1);
            invalid.fixedDelta = {};
            RequireError(world->AdvanceFixedTick(invalid), CharacterErrors::CommandOrderInvalid);
            REQUIRE((world->PublishedTick() == CharacterPublishedTick{}));
            REQUIRE(world->AdvanceFixedTick(FixedTick(1)).HasValue());
            CHECK(world->PublishedTick().appliedCommands == 1);
            REQUIRE(world->AdvanceFixedTick(FixedTick(2)).HasValue());
            CHECK(world->PublishedTick().appliedCommands == 1);
            CHECK(world->TickStatistics().pendingCommands == 0);
        }

        TEST_CASE("Revocation after scene freeze preserves the pending sequence until commit or abort",
                  "[physics][character][world][command][frozen-grant]") {
            using Access = Detail::CharacterSceneFixedAccess;
            auto spawned = SpawnedActiveWorldWithController();
            auto &world = *spawned.world;
            auto grant = world.IssueCapability().Value();
            const auto first = Movement(spawned.controller, 1, 2);
            REQUIRE(grant.QueueMovementCommand(first).Value().status == CharacterCommandAdmissionStatus::Deferred);
            REQUIRE(Access::Stage(world, {1, 1}, {.delta = FixedTick(1).fixedDelta}).HasValue());
            grant.Revoke();
            const auto duplicate = Movement(spawned.controller, 2, 2);
            const auto stale = Movement(spawned.controller, 2, 1);
            RequireError(world.QueueMovementCommand(duplicate), CharacterErrors::CommandOrderInvalid);
            RequireError(world.QueueMovementCommand(stale), CharacterErrors::CommandOrderInvalid);
            CHECK(world.TickStatistics().pendingCommands == 1);
            SECTION("Commit retires the sequence and allows newer movement") {
                REQUIRE(world.QueueMovementCommand(Movement(spawned.controller, 2, 3)).Value().status ==
                        CharacterCommandAdmissionStatus::Deferred);
                Access::Commit(world, {1, 1});
                CHECK(world.PublishedTick().appliedCommands == 1);
                RequireError(world.QueueMovementCommand(duplicate), CharacterErrors::CommandOrderInvalid);
                REQUIRE(world.AdvanceFixedTick(FixedTick(2)).HasValue());
                CHECK(world.PublishedTick().appliedCommands == 1);
            }
            SECTION("Abort releases the revoked reservation for a retry") {
                Access::Abort(world, {1, 1});
                REQUIRE(world.QueueMovementCommand(first).Value().status == CharacterCommandAdmissionStatus::Deferred);
                REQUIRE(Access::Stage(world, {1, 2}, {.delta = FixedTick(1).fixedDelta}).HasValue());
                Access::Commit(world, {1, 2});
                CHECK(world.TickStatistics().pendingCommands == 0);
                CHECK(world.PublishedTick().appliedCommands == 1);
            }
        }

        TEST_CASE("Per-tick reservations count replacements and release revoked slots before the queue is full",
                  "[physics][character][world][command][capacity]") {
            CharacterWorldSettingsDescriptor values;
            values.capacities.maximumControllers = 1;
            values.capacities.maximumQueuedCommands = 8;
            values.work.maximumCommandsPerTick = 2;
            auto world = CharacterWorld::Prepare(WorldDescriptor(), CharacterWorldSettings::Capture(values).Value()).Value();
            const auto handle = world->CreateController(ControllerDescriptor(world->Descriptor())).Value();
            REQUIRE(world->Activate().HasValue());
            auto grant = world->IssueCapability().Value();
            auto first = Movement(handle, 1, 1);
            auto second = Movement(handle, 1, 2);
            auto final = Movement(handle, 1, 3);
            const auto before = Tests::AllocationProbe::Count();
            const auto original = world->QueueMovementCommand(first);
            const auto replacement = grant.QueueMovementCommand(second);
            const auto full = world->QueueMovementCommand(final);
            grant.Revoke();
            const auto retry = world->QueueMovementCommand(final);
            const auto after = Tests::AllocationProbe::Count();
            REQUIRE(original.HasValue());
            REQUIRE(replacement.HasValue());
            REQUIRE(full.HasValue());
            REQUIRE(retry.HasValue());
            REQUIRE(original.Value().status == CharacterCommandAdmissionStatus::Deferred);
            REQUIRE(replacement.Value().status == CharacterCommandAdmissionStatus::Deferred);
            CHECK(full.Value().status == CharacterCommandAdmissionStatus::RejectedFull);
            CHECK(retry.Value().status == CharacterCommandAdmissionStatus::Deferred);
            CHECK(after == before);
            CommandTrace trace;
            REQUIRE(world->AdvanceFixedTick(FixedTick(1, trace.Observer())).HasValue());
            REQUIRE(trace.movementCount == 1);
            CHECK(trace.movements[0].sequence == 3);
            CHECK(world->TickStatistics().commandOverflowCount == 1);
            CHECK(world->TickStatistics().pendingCommands == 0);
        }

        struct ReentrantProducer final {
            CharacterWorld *world{};
            CharacterMovementRequest closed;
            CharacterMovementRequest future;
            std::optional<Result<CharacterCommandAdmission>> closedResult;
            std::optional<Result<CharacterCommandAdmission>> futureResult;

            static void Movement(void *context, const CharacterMovementRequest &) noexcept {
                auto &producer = *static_cast<ReentrantProducer *>(context);
                producer.closedResult = producer.world->QueueMovementCommand(producer.closed);
                producer.futureResult = producer.world->QueueMovementCommand(producer.future);
            }
        };

        TEST_CASE("Character closes the current command frame before producer callbacks execute",
                  "[physics][character][world][command][thread]") {
            auto [world, controllers] = ActiveWorldWithControllers();
            const auto handle = controllers.front();
            REQUIRE(world->QueueMovementCommand(Movement(handle, 1, 1)).HasValue());

            ReentrantProducer producer{world.get(), Movement(handle, 1, 2), Movement(handle, 2, 2)};
            const CharacterTickObserver observer{.context = &producer, .movement = ReentrantProducer::Movement};
            REQUIRE(world->AdvanceFixedTick(FixedTick(1, observer)).HasValue());
            REQUIRE(producer.closedResult.has_value());
            RequireError(*producer.closedResult, CharacterErrors::CommandOrderInvalid);
            REQUIRE(producer.futureResult.has_value());
            REQUIRE(producer.futureResult->Value().status == CharacterCommandAdmissionStatus::Deferred);
            REQUIRE(world->TickStatistics().pendingCommands == 1);
            REQUIRE(world->AdvanceFixedTick(FixedTick(2)).HasValue());
            REQUIRE((world->PublishedTick() == CharacterPublishedTick{2, 2, 1}));
        }

        TEST_CASE("Concurrent Character producers receive bounded non-blocking admission outcomes",
                  "[physics][character][world][command][thread]") {
            constexpr std::size_t ProducerCount = 16;
            auto world = PreparedWorld(1);
            const auto handle = world->CreateController(ControllerDescriptor(world->Descriptor())).Value();
            REQUIRE(world->Activate().HasValue());

            std::barrier start{static_cast<std::ptrdiff_t>(ProducerCount + 1)};
            std::array<std::optional<Result<CharacterCommandAdmission>>, ProducerCount> results;
            std::vector<std::thread> producers;
            producers.reserve(ProducerCount);
            for (std::size_t index = 0; index < ProducerCount; ++index) {
                producers.emplace_back([&, index] {
                    start.arrive_and_wait();
                    results[index] = world->QueueMovementCommand(Movement(handle, 1, index + 1));
                });
            }
            start.arrive_and_wait();
            for (std::thread &producer : producers)
                producer.join();

            std::uint32_t deferred{};
            for (const auto &result : results) {
                REQUIRE(result.has_value());
                REQUIRE(result->HasValue());
                const auto status = result->Value().status;
                REQUIRE((status == CharacterCommandAdmissionStatus::Deferred || status == CharacterCommandAdmissionStatus::RejectedBusy));
                deferred += static_cast<std::uint32_t>(status == CharacterCommandAdmissionStatus::Deferred);
            }
            REQUIRE(deferred != 0);
            REQUIRE(world->AdvanceFixedTick(FixedTick(1)).HasValue());
            REQUIRE(world->PublishedTick().appliedCommands == 1);
            REQUIRE(world->TickStatistics().pendingCommands == 0);
        }

        struct TrackedRecord final {
            explicit TrackedRecord(std::uint32_t &live) noexcept : live_(&live) {
                ++*live_;
            }

            TrackedRecord(const TrackedRecord &) = delete;
            TrackedRecord &operator=(const TrackedRecord &) = delete;

            TrackedRecord(TrackedRecord &&other) noexcept : live_(std::exchange(other.live_, nullptr)) {}

            TrackedRecord &operator=(TrackedRecord &&) noexcept = delete;

            ~TrackedRecord() noexcept {
                Release();
            }

        private:
            void Release() noexcept {
                if (live_ != nullptr)
                    --*live_;
                live_ = nullptr;
            }

            std::uint32_t *live_{};
        };

        TEST_CASE("Character registry drains owned records and retires non-wrapping generations",
                  "[physics][character][world][lifecycle]") {
            using Registry = Detail::CharacterControllerRegistry<TrackedRecord>;
            std::uint32_t live{};
            Registry source{61, WorldId(), {.maximumSlots = 1, .maximumGeneration = 2}};
            auto registry = std::move(source);
            RequireError(source.Acquire(TrackedRecord{live}), CharacterErrors::CapacityExceeded);
            const auto first = registry.Acquire(TrackedRecord{live});
            REQUIRE(first.HasValue());
            REQUIRE(live == 1);
            REQUIRE(registry.Remove(first.Value()).HasValue());
            REQUIRE(live == 0);
            const auto last = registry.Acquire(TrackedRecord{live});
            REQUIRE(last.HasValue());
            REQUIRE(last.Value().slot.generation == 2);
            REQUIRE(registry.Remove(last.Value()).HasValue());
            REQUIRE(live == 0);
            RequireError(registry.Acquire(TrackedRecord{live}), CharacterErrors::GenerationExhausted);
            REQUIRE(live == 0);

            Registry drainable{61, WorldId(), {.maximumSlots = 1}};
            REQUIRE(drainable.Acquire(TrackedRecord{live}).HasValue());
            REQUIRE(live == 1);
            drainable.Drain();
            REQUIRE(live == 0);
            REQUIRE(drainable.Statistics().active == 0);
        }

    }  // namespace
}  // namespace Horo::Character
