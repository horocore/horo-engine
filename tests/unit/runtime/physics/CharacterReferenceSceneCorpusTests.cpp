#include "CharacterReferenceSceneCorpus.h"
#include "CharacterReferenceSceneCorpusTestHelpers.h"
#include "Horo/Physics/CharacterStateProjection.h"
#include "Horo/Physics/PhysicsCollisionSchema.h"
#include "internal/CharacterRestoreInput.h"
#include "internal/CharacterSceneFixedAccess.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>
#include <cmath>
#include <limits>
#include <thread>

namespace Horo::Character {
    namespace {
        using namespace Corpus;

        TEST_CASE("Character reference manifest has canonical stable identities and finite schedules", "[physics][character-reference]") {
            CHECK(Version == 2);
            REQUIRE(Recipes.size() == 16);
            std::array<bool, Recipes.size()> kinds{};
            std::string_view previous;
            for (const auto &recipe : Recipes) {
                INFO("corpus v" << Version << " scene=" << recipe.id);
                CHECK_FALSE(recipe.id.empty());
                CHECK(previous < recipe.id);
                previous = recipe.id;
                CHECK(recipe.controllers > 0);
                CHECK(recipe.controllers <= MaximumControllers);
                CHECK(recipe.ticks > 0);
                CHECK(recipe.ticks <= MaximumTicks);
                const auto kind = static_cast<std::size_t>(recipe.scene);
                REQUIRE(kind < kinds.size());
                CHECK_FALSE(kinds[kind]);
                kinds[kind] = true;
                CHECK(Find(recipe.scene) == &recipe);
                CHECK(recipe.positionToleranceMeters > 0);
                CHECK(recipe.replayToleranceMeters > 0);
            }
            CHECK(std::ranges::all_of(kinds, [](bool present) {
                return present;
            }));
        }

#if HORO_TEST_PHYSICS_NATIVE
        using namespace TestDetail;
        using namespace ReferenceTest;

        /** @brief Normalized outcome excludes native/process identities while retaining tick and logical controller ordinal. */
        struct Observation final {
            std::uint64_t tick{};
            std::uint32_t controller{};
            Math::Vec3 position;
            Math::Vec3 velocity;
            bool grounded{};
            bool attachedToOwnedBody{};
            CharacterMovementTermination termination{};
        };

        struct Trace final {
            std::array<Observation, MaximumControllers * MaximumTicks> values{};
            std::size_t count{};
        };

        /** @brief Owns actual resident native geometry and a bounded multi-controller query world, with no renderer/assets. */
        struct NativeScene final {
            const Recipe &recipe;
            std::unique_ptr<Physics::PhysicsRuntime> runtime;
            std::unique_ptr<Physics::PhysicsWorld> physics;
            std::unique_ptr<CharacterWorld> character;
            std::unique_ptr<CharacterPhysicsQueryAdapter> adapter;
            std::array<CharacterControllerHandle, MaximumControllers> controllers{};
            std::optional<Physics::BodyHandle> body;
            Physics::CollisionLayerId layer;
            Physics::CollisionProfileId profile;
            Physics::PhysicsQueryChannelId channel;

            NativeScene(const Recipe &source, const bool reverse, std::uint32_t impulseCapacity = 0,
                        CharacterWorldHistoryBudgets history = {})
                : recipe(source) {
                auto settings = Physics::Test::SmallWorldSettings().Values();
                settings.world.gravity = {};
                const auto policy = ControllerDescriptor({61, WorldId(), PhysicsWorldId(), 1, 101, 1});
                profile = policy.collisionProfile;
                channel = policy.queryChannel;
                layer = Physics::CollisionLayerId::Parse("42345678-1234-4234-8234-123456789abc").Value();
                Physics::ProjectCollisionSchema
                    schema{.defaultProfile = profile,
                           .layers = {{layer}},
                           .pairs = {{layer, layer, Physics::SimulationPairResponse::Block}},
                           .queryChannels = {{channel}},
                           .profiles = {{profile, layer, true, true, true, {{channel, Physics::CollisionQueryResponse::Block}}}}};
                auto normalized = Physics::NormalizedCollisionSchema::Create(schema);
                REQUIRE(normalized.HasValue());
                runtime = Physics::PhysicsRuntime::Create(Physics::PhysicsRuntimeMode::Canonical).Value();
                physics = runtime
                              ->PrepareWorld(Physics::PhysicsWorldSettings::Capture(settings).Value(),
                                             {std::make_shared<const Physics::NormalizedCollisionSchema>(std::move(normalized).Value()), 1})
                              .Value();
                REQUIRE(physics->Activate(PhysicsWorldId()).HasValue());
                if (reverse)
                    AddResidentBody();
                if (!Platform()) {
                    REQUIRE(physics
                                ->CreateQueryFixture({.shape = Physics::PhysicsStaticPlaneShape{{0, 1, 0}, 0},
                                                      .layer = layer,
                                                      .profile = profile,
                                                      .channel = channel})
                                .HasValue());
                }
                if (!reverse)
                    AddResidentBody();
                REQUIRE(physics
                            ->AdvanceFixedTick(
                                {.simulationTick = 1, .sceneGeneration = 61, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                            .HasValue());
                auto owner = WorldDescriptor();
                owner.collisionFilterGeneration = 1;
                owner.physicsSnapshotRevision = physics->PublishedTick().publicationRevision;
                CharacterWorldSettingsDescriptor configuration;
                configuration.capacities.maximumControllers = recipe.controllers;
                configuration.history = history;
                if (impulseCapacity)
                    configuration.capacities.maximumStagedImpulses = impulseCapacity;
                configuration.work.maximumQueriesPerTick = 512;
                configuration.work.maximumCommandsPerTick = 32;
                character = CharacterWorld::Prepare(owner, CharacterWorldSettings::Capture(configuration).Value()).Value();
                for (std::uint32_t index = 0; index < recipe.controllers; ++index) {
                    const auto ordinal = reverse ? recipe.controllers - index - 1 : index;
                    auto descriptor = ControllerDescriptor(character->Descriptor());
                    descriptor.capsule = {0.25F, 0.5F};
                    descriptor.gravity = {};
                    descriptor.collisionRootPosition = Start(ordinal);
                    descriptor.inheritPlatformHeading = Platform();
                    controllers[ordinal] = character->CreateController(descriptor).Value();
                }
                REQUIRE(character->Activate().HasValue());
                adapter = std::make_unique<CharacterPhysicsQueryAdapter>(*physics);
                for (std::uint32_t ordinal = 0; ordinal < recipe.controllers; ++ordinal)
                    REQUIRE(character->SpawnController(controllers[ordinal], Query(0)).HasValue());
            }

            bool Platform() const {
                return recipe.semantics == Semantics::PredictedKinematicSupport;
            }

            bool Dynamic() const {
                return recipe.semantics == Semantics::DynamicObstacleOnly;
            }

            Math::Vec3 Start(const std::uint32_t ordinal) const {
                if (Platform())
                    return {1, 1.02F, 0};
                if (recipe.semantics == Semantics::PlanarPairs)
                    return {ordinal % 2 == 0 ? -0.5F : 0.5F, 0.77F, static_cast<float>(ordinal / 2) * 2};
                if (recipe.scene == ReferenceScene::Crowd)
                    return {ordinal % 2 == 0 ? -0.25F : 0.25F, 0.77F, static_cast<float>(ordinal / 2) * 2};
                return {0, 0.77F, 0};
            }

            void AddResidentBody() {
                if (!Platform() && !Dynamic())
                    return;
                const auto shape =
                    physics->CreateSceneShape(Physics::PhysicsBoxShape{Platform() ? Math::Vec3{4, 0.25F, 4} : Math::Vec3{0.25F, 2, 2}});
                REQUIRE(shape.HasValue());
                Physics::PhysicsBodyDescriptor descriptor;
                descriptor.shape = shape.Value();
                descriptor.motion = Platform() ? Physics::PhysicsMotionType::Kinematic : Physics::PhysicsMotionType::Dynamic;
                descriptor.mass =
                    Platform() ? Physics::PhysicsMassPolicy{Physics::PhysicsNoMass{}} : Physics::PhysicsMassPolicy{Physics::PhysicsMass{1}};
                if (Dynamic())
                    descriptor.pose.translation = {1, 2, 0};
                Physics::PhysicsSceneCollisionBinding collision{.profile = profile,
                                                                .colliders = {
                                                                    {{}, Physics::PhysicsShapeSubresourceId::FromValue(11), {Material()}}}};
                const auto added = physics->CreateSceneBody({.body = descriptor,
                                                             .initialActivity = recipe.scene == ReferenceScene::DynamicSleeping
                                                                                    ? Physics::PhysicsInitialBodyActivity::Sleeping
                                                                                    : Physics::PhysicsInitialBodyActivity::Awake,
                                                             .collision = std::move(collision)});
                REQUIRE(added.HasValue());
                body = added.Value();
            }

            CharacterPhysicsQueryContext Query(const std::uint64_t tick) {
                return adapter->Context(QueryExpectations(character->Descriptor(), tick));
            }

            Physics::PhysicsKinematicTargetCommand Target(const std::uint64_t tick) const {
                Physics::PhysicsPose pose;
                if (recipe.scene == ReferenceScene::PlatformTranslation)
                    pose.translation.x = static_cast<float>(tick - 1) * 0.25F;
                else
                    pose.rotation = Math::Quaternion::FromAxisAngle({0, 1, 0}, static_cast<float>(tick - 1) * Math::Pi * 0.5F);
                return {{Physics::PhysicsTransformAuthorityProtocolVersion, tick, 61, *body,
                         Physics::PhysicsCommandSourceId::Create(1).Value(), tick},
                        pose};
            }

            Math::Vec3 Expected(const std::uint64_t tick, const std::uint32_t ordinal) const {
                auto expected = Start(ordinal);
                if (recipe.scene == ReferenceScene::PlatformTranslation)
                    expected.x += static_cast<float>(tick - 1) * 0.25F;
                else if (recipe.scene == ReferenceScene::PlatformRotation) {
                    // Quarter turns have exact independently authored axis endpoints, not observed native golds.
                    constexpr std::array positions{Math::Vec3{1, 1.02F, 0}, Math::Vec3{0, 1.02F, -1}, Math::Vec3{-1, 1.02F, 0}};
                    expected = positions[tick - 1];
                } else if (Dynamic())
                    expected.x = 0.48F;
                else if (recipe.semantics == Semantics::PlanarPairs) {
                    // After 240 mm of travel the pair has exactly one skin width between capsules.
                    constexpr std::array offsets{0.4F, 0.3F, 0.26F, 0.26F};
                    expected.x = std::copysign(offsets[tick - 1], expected.x);
                } else
                    expected.x +=
                        static_cast<float>(tick) * 0.1F * (recipe.scene == ReferenceScene::Crowd && ordinal % 2 != 0 ? -1.0F : 1.0F);
                return expected;
            }

            /** @brief Physics alone integrates the admitted platform motion and publishes the next query frame. */
            void CompletePlatformPhysics(const std::uint64_t tick) {
                constexpr auto quantum = 16'666'667;
                constexpr float seconds = static_cast<float>(quantum) / 1'000'000'000.0F;
                Physics::PhysicsBodyMutation mutation{.body = *body};
                mutation.linearVelocity =
                    recipe.scene == ReferenceScene::PlatformTranslation ? Math::Vec3{0.25F / seconds, 0, 0} : Math::Vec3{};
                mutation.angularVelocity =
                    recipe.scene == ReferenceScene::PlatformRotation ? Math::Vec3{0, Math::Pi * 0.5F / seconds, 0} : Math::Vec3{};
                // Physics command source sequences restart at one inside each canonical tick frame.
                const auto admitted =
                    physics->QueueStructuralCommand({.order = {.simulationTick = tick,
                                                               .worldGeneration = physics->Identity().Value(),
                                                               .sceneGeneration = 61,
                                                               .targetKind = Physics::PhysicsCommandTargetKind::Body,
                                                               .targetIdentity = static_cast<std::uint64_t>(body->slot.index) + 1,
                                                               .commandKind = Physics::PhysicsStructuralCommandKind::Change,
                                                               .source = Physics::PhysicsCommandSourceId::Create(1).Value(),
                                                               .sourceSequence = 1},
                                                     .bodyMutation = mutation});
                if (admitted.HasError())
                    UNSCOPED_INFO(admitted.ErrorValue().code.Value() << ": " << admitted.ErrorValue().message);
                REQUIRE(admitted.HasValue());
                const auto stepped = physics->AdvanceFixedTick(
                    {.simulationTick = tick, .sceneGeneration = 61, .fixedDelta = Duration::FromNanoseconds(quantum)});
                if (stepped.HasError())
                    UNSCOPED_INFO(stepped.ErrorValue().code.Value() << ": " << stepped.ErrorValue().message);
                REQUIRE(stepped.HasValue());
                const auto actual = physics->ReadSceneBodyReconciliation(*body).Value().state.pose;
                const auto expected = Target(tick).targetPose;
                CHECK(actual.translation.x == Catch::Approx(expected.translation.x).margin(recipe.positionToleranceMeters));
                CHECK(actual.translation.y == Catch::Approx(expected.translation.y).margin(recipe.positionToleranceMeters));
                CHECK(actual.translation.z == Catch::Approx(expected.translation.z).margin(recipe.positionToleranceMeters));
                const auto heading = actual.rotation.Rotate({0, 0, 1});
                const auto expectedHeading = expected.rotation.Rotate({0, 0, 1});
                CHECK(heading.x == Catch::Approx(expectedHeading.x).margin(recipe.positionToleranceMeters));
                CHECK(heading.y == Catch::Approx(expectedHeading.y).margin(recipe.positionToleranceMeters));
                CHECK(heading.z == Catch::Approx(expectedHeading.z).margin(recipe.positionToleranceMeters));
                REQUIRE(character->RefreshPhysicsSnapshot(physics->Identity(), physics->PublishedTick().publicationRevision).HasValue());
            }

            Trace Run(const bool reverse) {
                Trace trace;
                const auto initial = body ? std::optional{physics->ReadSceneBodyReconciliation(*body).Value().state} : std::nullopt;
                if (Dynamic()) {
                    REQUIRE(initial->activity == (recipe.scene == ReferenceScene::DynamicSleeping ? Physics::PhysicsBodyActivity::Sleeping
                                                                                                  : Physics::PhysicsBodyActivity::Awake));
                    REQUIRE(physics->ReadSceneBodyPolicy(*body).Value().motion == Physics::PhysicsMotionType::Dynamic);
                }
                if (Platform())
                    REQUIRE(physics->ReadSceneBodyPolicy(*body).Value().motion == Physics::PhysicsMotionType::Kinematic);
                for (std::uint64_t tick = 1; tick <= recipe.ticks; ++tick) {
                    INFO("corpus v" << Version << " scene=" << recipe.id << " tick=" << tick);
                    const auto before = body ? std::optional{physics->ReadSceneBodyReconciliation(*body).Value().state} : std::nullopt;
                    const auto physicsPublication = physics->PublishedTick();
                    for (std::uint32_t index = 0; index < recipe.controllers; ++index) {
                        const auto ordinal = reverse ? recipe.controllers - index - 1 : index;
                        auto request = Movement(controllers[ordinal], tick, tick);
                        const float speed =
                            Dynamic()    ? 10.0F
                            : Platform() ? 0.0F
                            : (recipe.scene == ReferenceScene::Crowd || recipe.semantics == Semantics::PlanarPairs) && ordinal % 2 != 0
                                ? -1.0F
                                : 1.0F;
                        request.desiredVelocityMetersPerSecond = Math::Vec3{speed, 0, 0};
                        REQUIRE(character->QueueMovementCommand(request).HasValue());
                    }
                    CharacterMetricCapture capture;
                    auto input = FixedTick(tick);
                    input.fixedDelta = Duration::FromNanoseconds(Platform() ? 16'666'667 : 100'000'000);
                    input.query = Query(tick);
                    input.metrics = &capture;
                    std::array<Physics::PhysicsKinematicTargetCommand, 1> targets{};
                    if (Platform() && tick > 1) {
                        targets[0] = Target(tick);
                        input.platformTargets = targets;
                    }
                    if (recipe.semantics == Semantics::PlanarPairs) {
                        using Access = Detail::CharacterSceneFixedAccess;
                        std::array<Detail::CharacterPeerBinding, MaximumControllers> roster{};
                        for (std::uint32_t index = 0; index < recipe.controllers; ++index) {
                            const auto ordinal = reverse ? recipe.controllers - index - 1 : index;
                            roster[index] = {ordinal + 1, controllers[ordinal]};
                        }
                        const auto staged = Access::Stage(*character, {tick, tick},
                                                          {.delta = input.fixedDelta,
                                                           .query = Query(tick),
                                                           .peers = std::span{roster}.first(recipe.controllers)});
                        if (staged.HasError())
                            UNSCOPED_INFO(staged.ErrorValue().message);
                        REQUIRE(staged.HasValue());
                        Access::Commit(*character, {tick, tick});
                    } else {
                        const auto advanced = character->AdvanceFixedTick(input);
                        if (advanced.HasError())
                            UNSCOPED_INFO(advanced.ErrorValue().message);
                        REQUIRE(advanced.HasValue());
                        RequireMovementBudget(*character, capture);
                        REQUIRE(capture.snapshot.queries > 0);
                        REQUIRE_FALSE(capture.snapshot.failed);
                    }
                    REQUIRE(character->PublishedTick().completedTick == tick);
                    for (std::uint32_t ordinal = 0; ordinal < recipe.controllers; ++ordinal) {
                        INFO("controller ordinal=" << ordinal);
                        const auto snapshot = character->ControllerLocomotionSnapshot(controllers[ordinal]).Value();
                        REQUIRE(ValidateCharacterLocomotionSnapshot(snapshot, character->ControllerDescriptor(controllers[ordinal]).Value())
                                    .HasValue());
                        const auto expected = Expected(tick, ordinal);
                        CHECK(snapshot.transform.position.x == Catch::Approx(expected.x).margin(recipe.positionToleranceMeters));
                        CHECK(snapshot.transform.position.y == Catch::Approx(expected.y).margin(recipe.positionToleranceMeters));
                        CHECK(snapshot.transform.position.z == Catch::Approx(expected.z).margin(recipe.positionToleranceMeters));
                        CHECK(snapshot.movement.grounded);
                        CHECK(snapshot.movement.termination == CharacterMovementTermination::Complete);
                        CHECK(snapshot.movement.sequence == tick);
                        if (recipe.semantics == Semantics::PlanarPairs) {
                            const auto flags = tick < 3 ? CharacterCollisionFlags::Ground
                                                        : CharacterCollisionFlags::Ground | CharacterCollisionFlags::Sides;
                            CHECK(snapshot.movement.collisions == flags);
                            CHECK(std::abs(snapshot.transform.position.x) >= 0.26F - recipe.replayToleranceMeters);
                        }
                        if (Platform()) {
                            CHECK(snapshot.movement.groundBody == body);
                            CHECK(snapshot.movement.platformAttached);
                            CHECK_FALSE(snapshot.movement.platformCarryRejected);
                            if (recipe.scene == ReferenceScene::PlatformRotation) {
                                constexpr std::array headings{Math::Vec3{0, 0, 1}, Math::Vec3{1, 0, 0}, Math::Vec3{0, 0, -1}};
                                const auto heading = snapshot.transform.heading.Rotate({0, 0, 1});
                                CHECK(heading.x == Catch::Approx(headings[tick - 1].x).margin(recipe.positionToleranceMeters));
                                CHECK(heading.y == Catch::Approx(headings[tick - 1].y).margin(recipe.positionToleranceMeters));
                                CHECK(heading.z == Catch::Approx(headings[tick - 1].z).margin(recipe.positionToleranceMeters));
                            }
                        }
                        REQUIRE(trace.count < trace.values.size());
                        trace.values[trace.count++] = {tick,
                                                       ordinal,
                                                       snapshot.transform.position,
                                                       snapshot.movement.achievedVelocityMetersPerSecond,
                                                       snapshot.movement.grounded,
                                                       body && snapshot.movement.groundBody == body,
                                                       snapshot.movement.termination};
                    }
                    if (body) {
                        const auto after = physics->ReadSceneBodyReconciliation(*body).Value().state;
                        CHECK(after.body == before->body);
                        CHECK(after.pose == before->pose);
                        CHECK(after.linearVelocity == before->linearVelocity);
                        CHECK(after.angularVelocity == before->angularVelocity);
                        CHECK(after.activity == before->activity);
                    }
                    CHECK(physics->PublishedTick().publicationRevision == physicsPublication.publicationRevision);
                    CHECK(physics->PublishedTick().completedTick == physicsPublication.completedTick);
                    if (Platform() && tick > 1)
                        CompletePlatformPhysics(tick);
                }
                return trace;
            }
        };

        Trace Run(const Recipe &recipe, const bool reverse) {
            if (static_cast<unsigned>(recipe.scene) < static_cast<unsigned>(ReferenceScene::Flat)) {
                const auto outcome = RunReference(recipe.scene, reverse);
                Trace trace;
                trace.values[trace.count++] =
                    {1, 0, outcome.position, outcome.velocity, outcome.grounded, false, CharacterMovementTermination::Complete};
                return trace;
            }
            NativeScene scene{recipe, reverse};
            return scene.Run(reverse);
        }

        /** @brief Fails one actual query boundary without substituting geometry or mutating the native provider. */
        struct CancelledQuery final {
            CharacterPhysicsQueryContext original;
            unsigned calls{};

            CharacterPhysicsQueryContext Context() {
                auto query = original;
                query.context = this;
                query.overlap = [](void *context, const CharacterOverlapProbeRequest &request) noexcept {
                    auto &self = *static_cast<CancelledQuery *>(context);
                    return self.original.overlap(self.original.context, request);
                };
                query.sweep = [](void *context, const CharacterSweepProbeRequest &) noexcept {
                    ++static_cast<CancelledQuery *>(context)->calls;
                    return Result<CharacterSweepProbeResult>::Failure(MakeError(Physics::PhysicsErrors::QueryCancelled));
                };
                query.platformBody = [](void *context, const Physics::BodyHandle body, const Physics::ShapeHandle shape,
                                        const std::uint64_t revision) noexcept {
                    auto &self = *static_cast<CancelledQuery *>(context);
                    return self.original.platformBody(self.original.context, body, shape, revision);
                };
                return query;
            }
        };

        TEST_CASE("Character checkpoint capture observes disabled and undersized history budgets",
                  "[physics][native][character][checkpoint]") {
            using Access = Detail::CharacterSceneFixedAccess;
            const auto &recipe = *Find(ReferenceScene::Flat);
            SECTION("no history") {
                NativeScene scene(recipe, false);
                RequireError(Access::CaptureCheckpoint(*scene.character, *scene.physics), CharacterErrors::OperationUnsupported);
            }
            SECTION("one byte cannot retain the roster") {
                NativeScene scene(recipe, false, 0, {1, 1, 1});
                RequireError(Access::CaptureCheckpoint(*scene.character, *scene.physics), CharacterErrors::CapacityExceeded);
                CHECK(scene.character->PublishedTick().completedTick == 0);
            }
        }

        TEST_CASE("Revoked commands cannot exhaust a checkpoint or remove live queued input",
                  "[physics][native][character][checkpoint][checkpoint-revocation]") {
            using Access = Detail::CharacterSceneFixedAccess;
            NativeScene scene(*Find(ReferenceScene::Flat), false, 0, {1, 32768, 1});
            auto &world = *scene.character;
            auto &physics = *scene.physics;
            const auto controller = scene.controllers[0];
            auto grant = world.IssueCapability().Value();
            REQUIRE(world.QueueMovementCommand(Movement(controller, 1, 1)).Value().status == CharacterCommandAdmissionStatus::Deferred);
            for (std::uint64_t tick = 2; tick <= 257; ++tick) {
                const auto admitted = grant.QueueMovementCommand(Movement(controller, tick, tick));
                REQUIRE(admitted.HasValue());
                REQUIRE(admitted.Value().status == CharacterCommandAdmissionStatus::Deferred);
            }
            RequireError(Access::CaptureCheckpoint(world, physics), CharacterErrors::CapacityExceeded);
            grant.Revoke();
            auto checkpoint = Access::CaptureCheckpoint(world, physics);
            REQUIRE(checkpoint.HasValue());
            auto restored = Access::RestoreCheckpoint(world, physics, *checkpoint.Value());
            REQUIRE(restored.HasValue());
            CHECK(restored.Value().world->TickStatistics().pendingCommands == 1);
            CHECK(world.TickStatistics().pendingCommands == 257);
            CHECK(world.PublishedTick().completedTick == 0);
        }

        TEST_CASE("An in-process Character checkpoint restores a fresh roster with exact pending input and no live writes",
                  "[physics][native][character][checkpoint]") {
            using Access = Detail::CharacterSceneFixedAccess;
            auto recipe = *Find(ReferenceScene::Crowd);
            recipe.controllers = 2;
            NativeScene scene(recipe, true, 0, {1, 131072, 1});
            auto &world = *scene.character;
            auto &physics = *scene.physics;
            const auto first = scene.controllers[1];
            const auto second = scene.controllers[0];
            auto command = Movement(first, 1, 1);
            command.desiredVelocityMetersPerSecond = Math::Vec3{1, 0, 0};
            command.shapeChange = CharacterShapeChangeRequest{{0.25F, 0.3F}};
            REQUIRE(world.QueueMovementCommand(command).HasValue());
            auto input = FixedTick(1);
            input.query = scene.Query(1);
            REQUIRE(world.AdvanceFixedTick(input).HasValue());
            auto snapshot = world.ControllerLocomotionSnapshot(first).Value();
            REQUIRE(snapshot.stance == CharacterStance::Custom);
            auto next = Movement(first, 2, 2);
            next.desiredVelocityMetersPerSecond = Math::Vec3{-1, 0, 0};
            REQUIRE(world.QueueMovementCommand(next).HasValue());
            CancellationSource producer;
            auto capability = world.IssueCapability(producer.Token()).Value();
            REQUIRE(capability.QueueMovementCommand(Movement(second, 2, 1)).HasValue());
            auto checkpoint = Access::CaptureCheckpoint(world, physics).Value();
            REQUIRE(checkpoint);
            RequireError(Access::CaptureCheckpoint(world, physics), CharacterErrors::CapacityExceeded);
            const auto published = world.PublishedTick();
            auto restored = Access::RestoreCheckpoint(world, physics, *checkpoint);
            REQUIRE(restored.HasValue());
            auto &fork = *restored.Value().world;
            REQUIRE(restored.Value().controllers.size() == 2);
            CHECK(restored.Value().controllers[0].first == first);
            CHECK(restored.Value().controllers[1].first == second);
            const auto mapped = restored.Value().controllers[0].second;
            CHECK(mapped.world != first.world);
            CHECK(fork.PublishedTick() == published);
            CHECK(fork.TickStatistics().pendingCommands == 2);
            REQUIRE(fork.ControllerLocomotionSnapshot(first).HasError());
            const auto copy = fork.ControllerLocomotionSnapshot(mapped).Value();
            CHECK(copy.controller == mapped);
            CHECK(copy.transform.controller == mapped);
            CHECK(copy.movement.controller == mapped);
            CHECK(copy.transform.position == snapshot.transform.position);
            CHECK(copy.movement.achievedVelocityMetersPerSecond == snapshot.movement.achievedVelocityMetersPerSecond);
            CHECK(copy.movement.grounded == snapshot.movement.grounded);
            CHECK(copy.stance == snapshot.stance);
            CHECK(copy.capsule.radiusMeters == snapshot.capsule.radiusMeters);
            CHECK(copy.capsule.cylindricalHalfHeightMeters == snapshot.capsule.cylindricalHalfHeightMeters);
            RequireError(fork.QueueMovementCommand(Movement(mapped, 2, 1)), CharacterErrors::CommandOrderInvalid);
            producer.RequestCancellation();
            auto revoked = Access::RestoreCheckpoint(world, physics, *checkpoint);
            REQUIRE(revoked.HasValue());
            CHECK(revoked.Value().world->TickStatistics().pendingCommands == 1);
            input = FixedTick(2);
            input.query = scene.adapter->Context(QueryExpectations(fork.Descriptor(), 2));
            REQUIRE(fork.AdvanceFixedTick(input).HasValue());
            CHECK(fork.PublishedTick().appliedCommands == 1);
            CHECK(world.PublishedTick() == published);
            CHECK(world.TickStatistics().pendingCommands == 2);
            input.query = scene.Query(2);
            REQUIRE(world.AdvanceFixedTick(input).HasValue());
            const auto live = world.ControllerLocomotionSnapshot(first).Value();
            CHECK(fork.ControllerLocomotionSnapshot(mapped).Value().transform.position == live.transform.position);
            auto rewind = Access::RestoreCheckpoint(world, physics, *checkpoint);
            REQUIRE(rewind.HasValue());
            CHECK(rewind.Value().world->PublishedTick() == published);
            CHECK(world.PublishedTick().completedTick == 2);
            checkpoint.reset();
            CHECK(Access::CaptureCheckpoint(world, physics).HasValue());
        }

        void VerifyPortableResume(NativeScene &scene, const CharacterControllerStateV1 &row, const CharacterCheckpointHeaderV1 &cut,
                                  std::span<const std::byte> bytes, const CharacterSupportResolution &resolution) {
            auto &world = *scene.character;
            const auto &owner = world.Descriptor();
            const auto actor = scene.controllers.front();
            const auto before = world.ControllerLocomotionSnapshot(actor).Value().movement;
            const auto prepare = [&](const bool wrongSupport) {
                auto candidate = CharacterWorld::Prepare({owner.sceneGeneration, owner.physicsWorld, owner.collisionFilterGeneration,
                                                          owner.originGeneration, owner.physicsSnapshotRevision},
                                                         world.Settings())
                                     .Value();
                auto descriptor = world.ControllerDescriptor(actor).Value();
                descriptor.characterWorld = candidate->Descriptor().identity;
                const auto handle = candidate->CreateController(descriptor).Value();
                Detail::RestoredSupport ground{resolution,           *before.groundMaterial,     before.groundMaterialSource,
                                               before.groundSurface, before.groundSurfaceSource, before.groundPoint};
                if (wrongSupport)
                    ++ground.resolution.binding.shape;
                const std::array targets{Detail::CharacterRestoreTarget{handle, ground}};
                const std::array roster{row.binding};
                auto result = Detail::CharacterSceneFixedAccess::PreparePortableRestore(std::move(candidate), *scene.physics,
                                                                                        {bytes, cut, roster, targets});
                if (wrongSupport) {
                    RequireError(result, CharacterErrors::HandleStale);
                    return;
                }
                REQUIRE(result.HasValue());
                auto &fresh = *result.Value();
                REQUIRE(fresh.State() == CharacterWorldState::Prepared);
                REQUIRE(fresh.Activate().HasValue());
                CHECK(fresh.PublishedTick().completedTick == cut.committedTick);
                CHECK(fresh.ControllerLocomotionSnapshot(actor).HasError());
                const auto restored = fresh.ControllerLocomotionSnapshot(handle);
                REQUIRE(restored.HasValue());
                CHECK(restored.Value().movement.platformAttached);
                CHECK(restored.Value().transform.position == row.position);
                CHECK(fresh.QueueMovementCommand(Movement(handle, 2, 1)).HasError());
                CHECK(fresh.QueueMovementCommand(Movement(handle, 2, 2)).HasValue());
            };
            prepare(true);
            prepare(false);
        }

        void VerifyPlatformPose(const CharacterControllerStateV1 &row, const CharacterSupportResolution &current,
                                const CharacterPhysicsQueryContext &query, const CharacterPlatformAttachment &support) {
            const auto resolved = ResolveCharacterSupport(*row.ground, current, query, row.sourceTick);
            REQUIRE(resolved.HasValue());
            REQUIRE(resolved.Value());
            CHECK(resolved.Value()->localRoot == support.localRoot);

            auto moved = *row.ground;
            auto &q = moved.platform->sampledPose.rotation;
            q = {-q.x, -q.y, -q.z, -q.w};
            CHECK(ResolveCharacterSupport(moved, current, query, row.sourceTick).HasValue());
            moved.platform->sampledPose.translation.x += 1;
            RequireError(ResolveCharacterSupport(moved, current, query, row.sourceTick), CharacterErrors::QuerySnapshotStale);
        }

        TEST_CASE("Character state projects stable identity and verifies the paired moving support before resume",
                  "[physics][native][character][portable]") {
            NativeScene scene(*Find(ReferenceScene::PlatformTranslation), false, 0, {2, 131072, 2});
            auto &world = *scene.character;
            const auto actor = scene.controllers.front();
            REQUIRE(world.QueueMovementCommand(Movement(actor, 1, 1)).HasValue());
            auto input = FixedTick(1);
            input.query = scene.Query(1);
            REQUIRE(world.AdvanceFixedTick(input).HasValue());
            const auto snapshot = world.ControllerLocomotionSnapshot(actor).Value();
            REQUIRE(snapshot.movement.platformAttachment);
            const auto &support = *snapshot.movement.platformAttachment;
            const CharacterCheckpointHeaderV1 cut{.committedTick = 1,
                                                  .sceneRevision = 3,
                                                  .structuralRevision = 4,
                                                  .worldIdentity = 7,
                                                  .originRevision = world.Descriptor().originGeneration,
                                                  .collisionSchema = 1,
                                                  .profileRevision = 2,
                                                  .physicsCheckpoint = {{1}},
                                                  .determinismFingerprint = {{2}}};
            const CharacterStateBinding binding{42, 3, 7, 9};
            std::array sources{CharacterStateSource{binding, actor, Physics::PhysicsStateBodyBinding{55, support.body},
                                                    Physics::PhysicsStateShapeBinding{77, support.shape}}};
            const auto bytes = CaptureCharacterState(world, *scene.physics, cut, sources);
            REQUIRE(bytes.HasValue());
            const auto restored = CharacterStateCodecV1::Decode(bytes.Value(), cut, std::array{binding});
            REQUIRE(restored.HasValue());
            const auto &row = restored.Value().controllers.front();
            REQUIRE(row.ground);
            REQUIRE(row.ground->platform);
            CHECK(row.position == snapshot.transform.position);
            CHECK(row.sequence == 1);
            CHECK(row.ground->binding.body == 55);
            CHECK(row.ground->binding.shape == 77);
            const CharacterSupportResolution current{row.ground->binding, support.shape, support.body};
            VerifyPlatformPose(row, current, input.query, support);
            VerifyPortableResume(scene, row, cut, bytes.Value(), current);
            sources.front().body.reset();
            RequireError(CaptureCharacterState(world, *scene.physics, cut, sources), CharacterErrors::HandleStale);
            CHECK(world.PublishedTick().completedTick == 1);
        }

        TEST_CASE("Character continuation rejects foreign owners, stale publications, cancellation and open attempts atomically",
                  "[physics][native][character][checkpoint]") {
            using Access = Detail::CharacterSceneFixedAccess;
            const auto &recipe = *Find(ReferenceScene::PlatformTranslation);
            NativeScene scene(recipe, false, 0, {2, 131072, 2});
            auto &world = *scene.character;
            auto &physics = *scene.physics;
            auto controller = scene.controllers[0];
            REQUIRE(world.QueueMovementCommand(Movement(controller, 1, 1)).HasValue());
            auto input = FixedTick(1);
            input.query = scene.Query(1);
            REQUIRE(world.AdvanceFixedTick(input).HasValue());
            auto support = world.ControllerLocomotionSnapshot(controller).Value().movement.platformAttachment;
            REQUIRE(support.has_value());
            const auto before = world.PublishedTick();
            auto checkpoint = Access::CaptureCheckpoint(world, physics);
            REQUIRE(checkpoint.HasValue());
            auto candidate = Access::RestoreCheckpoint(world, physics, *checkpoint.Value());
            REQUIRE(candidate.HasValue());
            const auto mapped = candidate.Value().controllers.front().second;
            const auto copy = candidate.Value().world->ControllerLocomotionSnapshot(mapped).Value();
            REQUIRE(copy.movement.platformAttachment);
            CHECK(copy.movement.platformAttachment->body == support->body);
            CHECK(copy.movement.platformAttachment->sampledBodyPose == support->sampledBodyPose);
            CHECK(copy.movement.platformAttachment->localRoot == support->localRoot);
            SECTION("same Physics generation cannot substitute another controller owner") {
                RequireError(Access::RestoreCheckpoint(*candidate.Value().world, physics, *checkpoint.Value()),
                             CharacterErrors::CapabilityStale);
            }
            SECTION("foreign lanes cannot read the registry or issue a checkpoint") {
                bool captureRejected{}, restoreRejected{};
                std::jthread reader([&] {
                    captureRejected = Access::CaptureCheckpoint(world, physics).HasError();
                    restoreRejected = Access::RestoreCheckpoint(world, physics, *checkpoint.Value()).HasError();
                });
                reader.join();
                CHECK(captureRejected);
                CHECK(restoreRejected);
            }
            SECTION("reset cannot revive an earlier checkpoint by reusing the numeric IDs") {
                const auto original = physics.PublishedTick();
                REQUIRE(physics.Reset().HasValue());
                REQUIRE(physics.Activate(PhysicsWorldId()).HasValue());
                scene.AddResidentBody();
                REQUIRE(physics.AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 61, .fixedDelta = input.fixedDelta}).HasValue());
                CHECK(physics.PublishedTick().publicationRevision == original.publicationRevision);
                REQUIRE(Access::RestoreCheckpoint(world, physics, *checkpoint.Value()).HasError());
            }
            SECTION("producer cancellation never installs a partial roster") {
                CancellationSource cancelled;
                cancelled.RequestCancellation();
                RequireError(Access::CaptureCheckpoint(world, physics, cancelled.Token()), Physics::PhysicsErrors::QueryCancelled);
                RequireError(Access::RestoreCheckpoint(world, physics, *checkpoint.Value(), cancelled.Token()),
                             Physics::PhysicsErrors::QueryCancelled);
            }
            SECTION("the owner fence remains closed while an attempt is staged") {
                REQUIRE(Access::Stage(world, {2, 2}, {.delta = input.fixedDelta, .query = scene.Query(2)}).HasValue());
                RequireError(Access::CaptureCheckpoint(world, physics), CharacterErrors::InvalidState);
                RequireError(Access::RestoreCheckpoint(world, physics, *checkpoint.Value()), CharacterErrors::InvalidState);
                Access::Abort(world, {2, 2});
            }
            SECTION("new Physics evidence invalidates the entire saved roster") {
                REQUIRE(physics.AdvanceFixedTick({.simulationTick = 2, .sceneGeneration = 61, .fixedDelta = input.fixedDelta}).HasValue());
                RequireError(Access::RestoreCheckpoint(world, physics, *checkpoint.Value()), CharacterErrors::QuerySnapshotStale);
            }
            CHECK(world.PublishedTick() == before);
            CHECK(world.ControllerLocomotionSnapshot(controller).Value().movement.platformAttachment->body == support->body);
        }

        TEST_CASE("Detached resimulation counts from the captured tick and preserves the published source",
                  "[physics][native][character][checkpoint-replay]") {
            using Access = Detail::CharacterSceneFixedAccess;
            auto recipe = *Find(ReferenceScene::Crowd);
            recipe.controllers = 2;
            NativeScene scene(recipe, true, 0, {4, 131072, 2});
            auto &world = *scene.character;
            auto &physics = *scene.physics;
            auto history = Access::PrepareJournal(world, 3, 4).Value();
            const auto actor = scene.controllers[0];
            const auto idle = scene.controllers[1];
            auto first = Movement(actor, 1, 1);
            first.desiredVelocityMetersPerSecond = Math::Vec3{2, 0, 0};
            REQUIRE(world.QueueMovementCommand(first).HasValue());
            auto input = FixedTick(1);
            input.query = scene.Query(1);
            REQUIRE(world.AdvanceFixedTick(input).HasValue());
            const auto checkpoint = Access::CaptureCheckpoint(world, physics).Value();
            auto second = Movement(actor, 2, 2);
            second.desiredVelocityMetersPerSecond = Math::Vec3{-1, 0, 0};
            REQUIRE(Access::Record(world, *history, 2, input.fixedDelta, std::span{&second, 1}).HasValue());
            REQUIRE(world.QueueMovementCommand(second).HasValue());
            const auto queued = Access::CaptureCheckpoint(world, physics).Value();
            input = FixedTick(2);
            input.query = scene.Query(2);
            REQUIRE(world.AdvanceFixedTick(input).HasValue());
            const auto expected = world.ControllerLocomotionSnapshot(actor).Value();
            auto gap = Access::PrepareJournal(world, 1, 0).Value();
            REQUIRE(Access::Record(world, *gap, 3, input.fixedDelta, {}).HasValue());
            REQUIRE(Access::Record(world, *history, 3, input.fixedDelta, {}).HasValue());
            input = FixedTick(3);
            input.query = scene.Query(3);
            REQUIRE(world.AdvanceFixedTick(input).HasValue());
            auto fourth = Movement(actor, 4, 3);
            fourth.desiredVelocityMetersPerSecond = Math::Vec3{3, 0, 0};
            REQUIRE(Access::Record(world, *history, 4, input.fixedDelta, std::span{&fourth, 1}).HasValue());
            REQUIRE(world.QueueMovementCommand(fourth).HasValue());
            input = FixedTick(4);
            input.query = scene.Query(4);
            REQUIRE(world.AdvanceFixedTick(input).HasValue());
            const auto before = world.PublishedTick();
            const auto position = world.ControllerLocomotionSnapshot(actor).Value().transform.position;
            REQUIRE(position != expected.transform.position);
            RequireError(Access::ReplayFromCheckpoint(world, physics, *checkpoint, *history, 1), CharacterErrors::CommandOrderInvalid);
            RequireError(Access::ReplayFromCheckpoint(world, physics, *checkpoint, *history, 4), CharacterErrors::CapacityExceeded);
            RequireError(Access::ReplayFromCheckpoint(world, physics, *checkpoint, *history, 5), CharacterErrors::CommandOrderInvalid);
            RequireError(Access::ReplayFromCheckpoint(world, physics, *queued, *history, 2), CharacterErrors::InvalidState);
            RequireError(Access::ReplayFromCheckpoint(world, physics, *checkpoint, *gap, 2), CharacterErrors::CommandOrderInvalid);
            CancellationSource cancelled;
            cancelled.RequestCancellation();
            RequireError(Access::ReplayFromCheckpoint(world, physics, *checkpoint, *history, 3, cancelled.Token()),
                         Physics::PhysicsErrors::QueryCancelled);
            for (std::uint64_t through : {2, 3}) {
                auto result = Access::ReplayFromCheckpoint(world, physics, *checkpoint, *history, through);
                REQUIRE(result.HasValue());
                const auto &fork = result.Value();
                REQUIRE(fork.controllers.size() == 2);
                CHECK(fork.controllers[0].first == idle);
                CHECK(fork.controllers[1].first == actor);
                CHECK(fork.world->PublishedTick().completedTick == through);
                CHECK(fork.world->PublishedTick().appliedCommands == (through == 2 ? 1 : 0));
                const auto copy = fork.world->ControllerLocomotionSnapshot(fork.controllers[1].second).Value();
                CHECK(copy.transform.position == expected.transform.position);
                CHECK(copy.movement.achievedVelocityMetersPerSecond == expected.movement.achievedVelocityMetersPerSecond);
                CHECK(copy.stateRevision == expected.stateRevision);
                CHECK(copy.movement.sequence == 2);
            }
            CHECK(world.PublishedTick() == before);
            CHECK(world.ControllerLocomotionSnapshot(actor).Value().transform.position == position);
            REQUIRE(world.TeleportController({idle, 5, {8, 0.77F, 0}}, scene.Query(5)).HasValue());
            RequireError(Access::ReplayFromCheckpoint(world, physics, *checkpoint, *history, 2), CharacterErrors::OperationUnsupported);
        }

        TEST_CASE("Replay from spawn restores a command prefix against a pinned native floor without publishing live effects",
                  "[physics][native][character][spawn-replay]") {
            using Access = Detail::CharacterSceneFixedAccess;
            auto recipe = *Find(ReferenceScene::Crowd);
            recipe.controllers = 2;
            NativeScene scene(recipe, true, 0, {4, 65536, 3});
            auto &world = *scene.character;
            auto &physics = *scene.physics;
            const auto physicsTick = physics.PublishedTick();
            const auto delta = Duration::FromNanoseconds(100'000'000);
            auto history = Access::PrepareSpawnReplay(world, 4, 8).Value();
            RequireError(Access::ReplayFromSpawn(world, physics, *history, 1), CharacterErrors::CommandOrderInvalid);
            std::array<std::array<CharacterLocomotionSnapshot, 2>, 3> samples{};
            for (std::uint64_t tick = 1; tick <= 4; ++tick) {
                std::array<CharacterMovementRequest, 2> commands{};
                for (std::size_t i = 0; i < commands.size(); ++i) {
                    commands[i] = Movement(scene.controllers[i], tick, tick == 1 ? 1 : tick - 1);
                    commands[i].desiredVelocityMetersPerSecond = Math::Vec3{i == 0 ? 1.F : -1.F, 0, 0};
                }
                const auto frame = std::span{commands}.first(tick == 2 ? 0 : commands.size());
                REQUIRE(Access::Record(world, *history, tick, delta, frame).HasValue());
                for (const auto &command : frame)
                    REQUIRE(world.QueueMovementCommand(command).HasValue());
                auto input = FixedTick(tick);
                input.fixedDelta = delta;
                input.query = scene.Query(tick);
                REQUIRE(world.AdvanceFixedTick(input).HasValue());
                if (tick <= samples.size()) {
                    for (std::size_t i = 0; i < samples.front().size(); ++i)
                        samples[tick - 1][i] = world.ControllerLocomotionSnapshot(scene.controllers[i]).Value();
                }
            }
            const auto current = world.PublishedTick();
            const auto live = world.ControllerLocomotionSnapshot(scene.controllers[0]).Value();
            RequireError(Access::PrepareSpawnReplay(world, 1, 1), CharacterErrors::InvalidState);
            RequireError(Access::ReplayFromSpawn(world, physics, *history, 4), CharacterErrors::CapacityExceeded);
            RequireError(Access::ReplayFromSpawn(world, physics, *history, 0), CharacterErrors::CommandOrderInvalid);
            CancellationSource cancelled;
            cancelled.RequestCancellation();
            RequireError(Access::ReplayFromSpawn(world, physics, *history, 3, cancelled.Token()), Physics::PhysicsErrors::QueryCancelled);
            for (std::uint64_t tick = 1; tick <= 3; ++tick) {
                const auto result = Access::ReplayFromSpawn(world, physics, *history, tick);
                if (result.HasError())
                    UNSCOPED_INFO(result.ErrorValue().message);
                REQUIRE(result.HasValue());
                REQUIRE(result.Value().size() == 2);
                for (std::size_t i = 0; i < 2; ++i) {
                    const auto &endpoint = result.Value()[1 - i];
                    CHECK(endpoint.source == scene.controllers[i]);
                    CHECK(endpoint.grounded);
                    CHECK(endpoint.stance == samples[tick - 1][i].stance);
                    CHECK(endpoint.velocity == samples[tick - 1][i].movement.achievedVelocityMetersPerSecond);
                    CHECK(endpoint.heading == samples[tick - 1][i].transform.heading);
                    CHECK(endpoint.position == samples[tick - 1][i].transform.position);
                    if (tick == 3)
                        CHECK(endpoint.position.x == Catch::Approx(i == 0 ? -0.05F : 0.05F).margin(0.00001F));
                }
            }
            CHECK(physics.PublishedTick().publicationRevision == physicsTick.publicationRevision);
            REQUIRE(
                physics.AdvanceFixedTick({.simulationTick = 2, .sceneGeneration = 61, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                    .HasValue());
            RequireError(Access::ReplayFromSpawn(world, physics, *history, 1), CharacterErrors::QuerySnapshotStale);
            CHECK(world.PublishedTick() == current);
            const auto after = world.ControllerLocomotionSnapshot(scene.controllers[0]).Value();
            CHECK(after.transform.position == live.transform.position);
            CHECK(after.stateRevision == live.stateRevision);
            CHECK(history->Size() == 4);
        }

        TEST_CASE("Spawn replay rejects committed external teleports but preserves rejected placement eligibility",
                  "[physics][native][character][spawn-replay]") {
            using Access = Detail::CharacterSceneFixedAccess;
            auto recipe = *Find(ReferenceScene::Crowd);
            recipe.controllers = 2;
            NativeScene scene(recipe, false, 0, {2, 65536, 2});
            auto &world = *scene.character;
            auto &physics = *scene.physics;
            auto history = Access::PrepareSpawnReplay(world, 2, 0).Value();
            const auto controller = scene.controllers[1];
            auto input = FixedTick(1);
            input.query = scene.Query(1);
            REQUIRE(Access::Record(world, *history, 1, input.fixedDelta, {}).HasValue());
            const CharacterTeleportRequest teleport{controller, 1, {8, 0.77F, 0}};
            bool committed = false;
            SECTION("a committed placement on the second controller is absent from the movement journal") {
                REQUIRE(world.TeleportController(teleport, input.query).HasValue());
                committed = true;
            }
            SECTION("cancelled clearance releases the reservation without changing the source") {
                auto cancelled = input.query;
                cancelled.overlap = [](void *, const CharacterOverlapProbeRequest &) noexcept {
                    return Result<CharacterOverlapProbeResult>::Failure(MakeError(Physics::PhysicsErrors::QueryCancelled));
                };
                RequireError(world.TeleportController(teleport, cancelled), Physics::PhysicsErrors::QueryCancelled);
            }
            SECTION("overlap rejection leaves the roster replayable") {
                auto blocked = teleport;
                blocked.targetPosition.y = 0;
                RequireError(world.TeleportController(blocked, input.query), CharacterErrors::PlacementInvalid);
            }

            REQUIRE(world.AdvanceFixedTick(input).HasValue());
            const auto prior = world.PublishedTick();
            const auto pose = world.ControllerTransform(controller).Value();
            const auto result = Access::ReplayFromSpawn(world, physics, *history, 1);
            if (committed) {
                REQUIRE(pose.position == teleport.targetPosition);
                if (result.HasValue() && !result.Value().empty())
                    UNSCOPED_INFO("unexpected replay x=" << result.Value().back().position.x << ", source x=" << pose.position.x);
                RequireError(result, CharacterErrors::OperationUnsupported);
            } else {
                REQUIRE(result.HasValue());
                REQUIRE(result.Value().size() == 2);
                CHECK(result.Value().back().position == pose.position);
            }
            CHECK(world.PublishedTick() == prior);
            CHECK(world.ControllerTransform(controller).Value().position == pose.position);
            CHECK(history->Size() == 1);
            if (committed) {
                // A later placement overwrites the controller's last teleport tick, but the first frame remains incomplete.
                REQUIRE(world.TeleportController({controller, 2, {9, 0.77F, 0}}, scene.Query(2)).HasValue());
                RequireError(Access::ReplayFromSpawn(world, physics, *history, 1), CharacterErrors::OperationUnsupported);
                CancellationSource cancelled;
                cancelled.RequestCancellation();
                RequireError(Access::ReplayFromSpawn(world, physics, *history, 1, cancelled.Token()),
                             Physics::PhysicsErrors::QueryCancelled);
            }
        }

        TEST_CASE("Spawn replay honors explicit enablement, retained bytes and frame limits before reserving storage",
                  "[physics][native][character][spawn-replay]") {
            using Access = Detail::CharacterSceneFixedAccess;
            const auto &recipe = *Find(ReferenceScene::Flat);
            SECTION("History is disabled by default") {
                NativeScene disabled(recipe, false);
                RequireError(Access::PrepareSpawnReplay(*disabled.character, 1, 1), CharacterErrors::OperationUnsupported);
            }
            SECTION("Retained bytes include roster storage") {
                NativeScene small(recipe, false, 0, {2, 2, 1});
                RequireError(Access::PrepareSpawnReplay(*small.character, 1, 0), CharacterErrors::CapacityExceeded);
            }
            SECTION("Frame capacity is independent of the requested replay horizon") {
                NativeScene limited(recipe, false, 0, {2, 65536, 1});
                RequireError(Access::PrepareSpawnReplay(*limited.character, 3, 0), CharacterErrors::CapacityExceeded);
                auto history = Access::PrepareSpawnReplay(*limited.character, 2, 0).Value();
                RequireError(Access::ReplayFromSpawn(*limited.character, *limited.physics, *history, 1),
                             CharacterErrors::CommandOrderInvalid);
                CHECK(limited.character->PublishedTick().completedTick == 0);
            }
        }

        TEST_CASE("Character reference query cancellation retains the complete prior multi-tick publication",
                  "[physics][native][character-reference][cancellation]") {
            NativeScene scene{*Find(ReferenceScene::Flat), false};
            scene.Run(false);
            const auto before = scene.character->ControllerLocomotionSnapshot(scene.controllers[0]).Value();
            const auto publication = scene.character->PublishedTick();
            auto command = Movement(scene.controllers[0], 5, 5);
            command.desiredVelocityMetersPerSecond = Math::Vec3{1, 0, 0};
            REQUIRE(scene.character->QueueMovementCommand(command).HasValue());
            CancelledQuery cancelled{scene.Query(5)};
            auto input = FixedTick(5);
            input.fixedDelta = Duration::FromNanoseconds(100'000'000);
            input.query = cancelled.Context();
            RequireError(scene.character->AdvanceFixedTick(input), Physics::PhysicsErrors::QueryCancelled);
            CHECK(cancelled.calls == 1);
            CHECK(scene.character->PublishedTick() == publication);
            const auto after = scene.character->ControllerLocomotionSnapshot(scene.controllers[0]).Value();
            CHECK(after.stateRevision == before.stateRevision);
            CHECK(after.transform.position == before.transform.position);
            CHECK(after.movement.achievedVelocityMetersPerSecond == before.movement.achievedVelocityMetersPerSecond);
            CHECK(after.movement.sequence == before.movement.sequence);
            const auto descriptor = scene.character->ControllerDescriptor(scene.controllers[0]).Value();
            scene.character->Shutdown();
            scene.physics->Shutdown();
            CHECK(ValidateCharacterLocomotionSnapshot(before, descriptor).HasValue());
        }

        /** @brief Start from a completed paired publication and capture a real off-center impact on a 1 kg box. */
        void StagePush(NativeScene &scene, std::uint64_t attempt = 1, bool reverse = false, float lateralSpeed = 0) {
            if (attempt == 1) {
                auto first = FixedTick(1);
                first.query = scene.Query(1);
                REQUIRE(scene.character->AdvanceFixedTick(first).HasValue());
                for (std::size_t i = 0; i < scene.recipe.controllers; ++i) {
                    const auto index = reverse ? scene.recipe.controllers - 1 - i : i;
                    auto command = Movement(scene.controllers[index], 2, 1);
                    command.desiredVelocityMetersPerSecond = Math::Vec3{40, 0, lateralSpeed};
                    REQUIRE(scene.character->QueueMovementCommand(command).HasValue());
                }
            }
            const auto result = Detail::CharacterSceneFixedAccess::Stage(*scene.character, {2, attempt},
                                                                         {.delta = FixedTick(2).fixedDelta, .query = scene.Query(2)});
            if (result.HasError())
                UNSCOPED_INFO(result.ErrorValue().message);
            REQUIRE(result.HasValue());
            const auto movement = Detail::CharacterSceneFixedAccess::ReadMovement(*scene.character, {2, attempt}, scene.controllers[0]);
            REQUIRE(movement.HasValue());
            REQUIRE(movement.Value());
            REQUIRE(movement.Value()->contactCount > 0);
            const auto contacts = std::span{movement.Value()->contacts}.first(movement.Value()->contactCount);
            const auto impact = std::ranges::find(contacts, scene.body, &CharacterSurfaceContact::body);
            REQUIRE(impact != contacts.end());
            REQUIRE(impact->impactVelocityMetersPerSecond);
        }

        const Recipe &PushRecipe(ReferenceScene kind) {
            const auto found = std::ranges::find(Recipes, kind, &Recipe::scene);
            REQUIRE(found != Recipes.end());
            return *found;
        }

        constexpr Detail::CharacterPushProfile PushPolicy{1, 0.5F, 2, 1, 0, 3, 2, 1, 1, Physics::PhysicsWakePolicy::WakeIfSleeping};

        TEST_CASE("One-way contact uses bounded reduced mass without granting pose authority", "[physics][native][character-push]") {
            using Access = Detail::CharacterSceneFixedAccess;
            NativeScene scene(PushRecipe(ReferenceScene::DynamicSleeping), false);
            auto policy = PushPolicy;
            float expected = 1;
            SECTION("aggregate cap") {}
            SECTION("per body") {
                policy.perTick = 8;
                expected = 2;
            }
            SECTION("per contact") {
                policy.perTick = policy.perBody = 8;
                expected = 3;
            }
            SECTION("equal masses exchange half of the closing momentum") {
                policy.perTick = policy.perBody = policy.perContact = 100;
                expected = 20;
            }
            SECTION("outside the mass window") {
                policy.minimumMass = 1.1F;
                expected = 0;
            }
            SECTION("preserve sleeping") {
                policy.wake = Physics::PhysicsWakePolicy::PreserveSleeping;
                expected = 0;
            }
            StagePush(scene);
            const auto position = Access::ReadMovement(*scene.character, {2, 1}, scene.controllers[0]).Value()->finalPosition;
            const auto advanced = Access::CommitOneWayPush(*scene.character, {2, 1}, *scene.physics, policy);
            if (advanced.HasError())
                UNSCOPED_INFO(advanced.ErrorValue().message);
            REQUIRE(advanced.HasValue());
            const auto state = scene.physics->ReadSceneBodyReconciliation(*scene.body).Value().state;
            CHECK(state.linearVelocity.x == Catch::Approx(expected).epsilon(0.002));
            CHECK((state.activity == Physics::PhysicsBodyActivity::Awake) == (expected > 0));
            CHECK((Math::Length(state.angularVelocity) > 0) == (expected > 0));
            CHECK(scene.physics->PublishedTick().appliedCommands == (expected > 0 ? 1 : 0));
            CHECK(scene.physics->PublishedTick().completedTick == 2);
            CHECK(scene.character->PublishedTick().completedTick == 2);
            CHECK(scene.character->ControllerTransform(scene.controllers[0]).Value().position == position);
            RequireError(Access::CommitOneWayPush(*scene.character, {2, 1}, *scene.physics, policy), CharacterErrors::InvalidState);
        }

        TEST_CASE("A diagonal push respects the impulse limit after solver precision conversion",
                  "[physics][native][character-push][impulse-rounding]") {
            using Access = Detail::CharacterSceneFixedAccess;
            NativeScene scene(PushRecipe(ReferenceScene::DynamicSleeping), false);
            auto policy = PushPolicy;
            policy.tangentTransfer = 1;
            const auto speed = GENERATE(-39.0F, -30.0F, -1.0F, 1.0F, 30.0F, 39.0F);
            CAPTURE(speed);
            StagePush(scene, 1, false, speed);
            REQUIRE(Access::CommitOneWayPush(*scene.character, {2, 1}, *scene.physics, policy).HasValue());
            const auto velocity = scene.physics->ReadSceneBodyReconciliation(*scene.body).Value().state.linearVelocity;
            // A stationary 1 kg body without damping or gravity exposes the delivered impulse directly.
            const auto delivered = std::hypot(double(velocity.x), double(velocity.y), double(velocity.z));
            CHECK(delivered <= policy.perTick);
            CHECK(delivered > 0.999999);
            CHECK(velocity.z * speed > 0);
        }

        TEST_CASE("Multiple controllers share a body budget and overflow rejects the complete batch", "[physics][native][character-push]") {
            using Access = Detail::CharacterSceneFixedAccess;
            const auto reverse = GENERATE(false, true);
            const auto overflow = GENERATE(false, true);
            auto recipe = PushRecipe(ReferenceScene::DynamicSleeping);
            recipe.controllers = 2;
            NativeScene scene(recipe, reverse, overflow ? 1 : 2);
            StagePush(scene, 1, reverse);
            auto policy = PushPolicy;
            policy.perContact = 1;
            policy.perBody = 1.5F;
            policy.perTick = 10;
            const auto result = Access::CommitOneWayPush(*scene.character, {2, 1}, *scene.physics, policy);
            const auto state = scene.physics->ReadSceneBodyReconciliation(*scene.body).Value().state;
            if (overflow) {
                RequireError(result, CharacterErrors::CapacityExceeded);
                CHECK(scene.physics->PublishedTick().completedTick == 1);
                CHECK(scene.character->PublishedTick().completedTick == 1);
                CHECK(state.activity == Physics::PhysicsBodyActivity::Sleeping);
                CHECK(state.linearVelocity == Math::Vec3{});
                Access::Abort(*scene.character, {2, 1});
                return;
            }
            REQUIRE(result.HasValue());
            CHECK(scene.physics->PublishedTick().appliedCommands == 2);
            CHECK(state.linearVelocity.x == Catch::Approx(1.5F).epsilon(0.002));
        }

        TEST_CASE("Stale and cancelled one-way attempts cannot wake the body or consume a queued movement",
                  "[physics][native][character-push]") {
            using Access = Detail::CharacterSceneFixedAccess;
            NativeScene scene(PushRecipe(ReferenceScene::DynamicSleeping), true);
            StagePush(scene);
            auto &world = *scene.character;
            auto &physics = *scene.physics;
            const auto before = physics.PublishedTick();
            CancellationSource cancelled;
            cancelled.RequestCancellation();
            RequireError(Access::CommitOneWayPush(world, {2, 1}, physics, PushPolicy, cancelled.Token()),
                         Physics::PhysicsErrors::QueryCancelled);
            auto invalid = PushPolicy;
            invalid.perTick = std::numeric_limits<float>::quiet_NaN();
            RequireError(Access::CommitOneWayPush(world, {2, 1}, physics, invalid), CharacterErrors::DescriptorInvalid);
            Access::Abort(world, {2, 1});
            StagePush(scene, 2);
            RequireError(Access::CommitOneWayPush(world, {2, 1}, physics, PushPolicy), CharacterErrors::InvalidState);
            CHECK(physics.PublishedTick().publicationRevision == before.publicationRevision);
            CHECK(world.PublishedTick().completedTick == 1);
            auto retirement = physics.PrepareSceneGroup({}, {}).Value();
            const std::array retired{*scene.body};
            REQUIRE(retirement->PrepareRetirement(retired, {}, {}).HasValue());
            REQUIRE(retirement->ValidatePublication().HasValue());
            retirement->Publish();
            scene.AddResidentBody();
            REQUIRE(*scene.body != retired.front());
            RequireError(Access::CommitOneWayPush(world, {2, 2}, physics, PushPolicy), Physics::PhysicsErrors::QuerySnapshotStale);
            CHECK(physics.PublishedTick().completedTick == 1);
            CHECK(world.PublishedTick().completedTick == 1);
            Access::Abort(world, {2, 2});
        }

        TEST_CASE("Versioned Character reference scenes match authored outcomes and admission-order replay",
                  "[physics][native][character-reference]") {
            const auto index = GENERATE(Catch::Generators::range(std::size_t{0}, Recipes.size()));
            const auto &recipe = Recipes[index];
            INFO("corpus v" << Version << " scene=" << recipe.id);
            const auto first = Run(recipe, false);
            const auto replay = Run(recipe, true);
            REQUIRE(first.count == recipe.controllers * recipe.ticks);
            REQUIRE(replay.count == first.count);
            for (std::size_t index = 0; index < first.count; ++index) {
                const auto &a = first.values[index];
                const auto &b = replay.values[index];
                INFO("tick=" << a.tick << " controller=" << a.controller);
                CHECK(a.tick == b.tick);
                CHECK(a.controller == b.controller);
                CHECK(a.position.x == Catch::Approx(b.position.x).margin(recipe.replayToleranceMeters));
                CHECK(a.position.y == Catch::Approx(b.position.y).margin(recipe.replayToleranceMeters));
                CHECK(a.position.z == Catch::Approx(b.position.z).margin(recipe.replayToleranceMeters));
                CHECK(a.velocity.x == Catch::Approx(b.velocity.x).margin(recipe.replayToleranceMeters));
                CHECK(a.velocity.y == Catch::Approx(b.velocity.y).margin(recipe.replayToleranceMeters));
                CHECK(a.velocity.z == Catch::Approx(b.velocity.z).margin(recipe.replayToleranceMeters));
                CHECK(a.grounded == b.grounded);
                CHECK(a.attachedToOwnedBody == b.attachedToOwnedBody);
                CHECK(a.termination == b.termination);
            }
        }
#else
        TEST_CASE("Native Character reference execution reports the unavailable composition", "[physics][character-reference]") {
            SKIP("Canonical native Physics is not compiled; manifest and explicit Null rejection run, native movement is unqualified.");
        }
#endif
    }  // namespace
}  // namespace Horo::Character
