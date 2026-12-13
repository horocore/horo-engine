#include "Horo/Physics/PhysicsCollisionSchema.h"
#include "Horo/Physics/PhysicsStaticTileAdmission.h"
#include "PhysicsTestUtils.h"
#include "internal/PhysicsStaticTileExecution.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace Horo::Physics {
    namespace {
        using enum PhysicsStaticTileOperation;
        using enum PhysicsStaticTileOutcome;

        const PhysicsShapeCookTargetDigest Target{};

        PhysicsStaticTileKey Key(std::uint64_t tile) {
            return {Assets::AssetId::FromBytes({42}), PhysicsShapeSubresourceId::FromValue(tile)};
        }

        PhysicsStaticTileUpdate Update(PhysicsStaticTileOperation operation, PhysicsStaticTileKey key, std::uint64_t expected,
                                       std::uint64_t version) {
            return {operation, key, expected,
                    PhysicsStaticTileContent{version,
                                             {key.asset, key.tile, PhysicsCookedShapeKind::HeightField, Sha256Digest{}, Sha256Digest{},
                                              Target},
                                             {{0, 0, 0}, {10, 10, 10}}}};
        }

        template <typename T> void CheckError(const Result<T> &result, const ErrorCodeDescriptor &error) {
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == error.code.Value());
        }

        PhysicsStaticTileAdmission Open(std::uint64_t identity = 1) {
            auto created = PhysicsStaticTileAdmission::Create(PhysicsWorldId::Create(identity).Value(), Target, 2, 1);
            REQUIRE(created.HasValue());
            return std::move(created).Value();
        }

        TEST_CASE("Static collision tile receipts separate acceptance from safe-point acknowledgement", "[physics][static-tile]") {
            auto admission = Open();
            const auto producer = admission.OpenProducer().Value();
            const auto initial = admission.Admit(producer, Update(Submit, Key(1), 0, 1));
            REQUIRE(initial.HasValue());
            CHECK(initial.Value().stage == PhysicsStaticTileStage::Accepted);
            const auto pending = admission.ReadPending(initial.Value());
            REQUIRE(pending.HasValue());
            REQUIRE(pending.Value().content);
            CHECK(pending.Value().content->shape.kind == PhysicsCookedShapeKind::HeightField);
            const auto published = admission.Complete(initial.Value(), Applied);
            REQUIRE(published.HasValue());
            CHECK(published.Value().stage == PhysicsStaticTileStage::Activated);
            CheckError(admission.Admit(producer, Update(Submit, Key(1), 1, 2)), PhysicsErrors::StaticTileDuplicate);
            CheckError(admission.Complete(initial.Value(), Applied), PhysicsErrors::HandleStale);

            const auto replacement = admission.Admit(producer, Update(Replace, Key(1), 1, 2));
            REQUIRE(replacement.HasValue());
            CHECK(admission.Complete(replacement.Value(), Failed).Value().stage == PhysicsStaticTileStage::Failed);
            const auto retry = admission.Admit(producer, Update(Replace, Key(1), 1, 2));
            REQUIRE(retry.HasValue());
            CHECK(retry.Value().request != replacement.Value().request);
            CheckError(admission.Complete(replacement.Value(), Applied), PhysicsErrors::HandleStale);
            CHECK(admission.Complete(retry.Value(), Applied).Value().version == 2);

            CheckError(admission.CloseProducer(producer), PhysicsErrors::InvalidState);
            CheckError(admission.Admit(producer, {Retire, Key(1), 1}), PhysicsErrors::HandleStale);
            const auto retire = admission.Admit(producer, {Retire, Key(1), 2});
            REQUIRE(retire.HasValue());
            CHECK(retire.Value().stage == PhysicsStaticTileStage::Accepted);
            CheckError(admission.CloseProducer(producer), PhysicsErrors::InvalidState);
            CHECK(admission.Complete(retire.Value(), Applied).Value().stage == PhysicsStaticTileStage::Retired);
            CheckError(admission.Admit(producer, Update(Submit, Key(1), 0, 1)), PhysicsErrors::HandleStale);
            const auto reloaded = admission.Admit(producer, Update(Submit, Key(1), 2, 3));
            REQUIRE(reloaded.HasValue());
            REQUIRE(admission.CloseProducer(producer).HasValue());
            CheckError(admission.Complete(reloaded.Value(), Applied), PhysicsErrors::HandleStale);
        }

        TEST_CASE("Moving static tile storage across threads retains the creation lane and pending receipt",
                  "[physics][static-tile][affinity]") {
            auto admission = Open();
            const auto producer = admission.OpenProducer().Value();
            const auto pending = admission.Admit(producer, Update(Submit, Key(1), 0, 1)).Value();
            std::optional<PhysicsStaticTileAdmission> moved;
            std::array<bool, 5> denied{};
            std::thread worker([&] {
                auto &foreign = moved.emplace(std::move(admission));
                const auto rejected = [](const auto &result) {
                    return result.HasError() && result.ErrorValue().code.Value() == PhysicsErrors::ThreadAffinityViolation.code.Value();
                };
                denied = {rejected(foreign.OpenProducer()), rejected(foreign.ReadPending(pending)),
                          rejected(foreign.Complete(pending, Cancelled)), rejected(foreign.Admit(producer, Update(Submit, Key(2), 0, 1))),
                          rejected(foreign.CloseProducer(producer))};
            });
            worker.join();
            for (std::size_t operation = 0; operation < denied.size(); ++operation) {
                CAPTURE(operation);
                REQUIRE(denied[operation]);
            }
            CheckError(admission.OpenProducer(), PhysicsErrors::WorldInvalid);
            REQUIRE(moved->ReadPending(pending).HasValue());
            const auto second = moved->OpenProducer();
            REQUIRE(second.HasValue());
            CHECK(moved->Complete(pending, Cancelled).Value().stage == PhysicsStaticTileStage::Cancelled);
            const auto next = moved->Admit(second.Value(), Update(Submit, Key(2), 0, 1));
            REQUIRE(next.HasValue());
            CHECK(next.Value().request == pending.request + 1);
            CheckError(moved->Complete(pending, Applied), PhysicsErrors::HandleStale);
            REQUIRE(moved->CloseProducer(producer).HasValue());
            REQUIRE(moved->CloseProducer(second.Value()).HasValue());
        }

        TEST_CASE("Static collision tile admission preserves ownership on refusal and cancellation", "[physics][static-tile]") {
            auto admission = Open();
            const auto producer = admission.OpenProducer().Value();
            const auto other = admission.OpenProducer().Value();
            CheckError(admission.OpenProducer(), PhysicsErrors::CapacityExceeded);
            const auto request = Update(Submit, Key(1), 0, 1);
            auto invalid = request;
            invalid.content->bounds.maximum.x = std::numeric_limits<float>::infinity();
            CheckError(admission.Admit(producer, invalid), PhysicsErrors::DescriptorInvalid);
            auto foreign = Open(2);
            CheckError(foreign.Admit(producer, request), PhysicsErrors::HandleWorldMismatch);
            const auto accepted = admission.Admit(producer, request);
            REQUIRE(accepted.HasValue());
            CheckError(admission.Admit(producer, request), PhysicsErrors::StaticTileDuplicate);
            CheckError(admission.Admit(other, request), PhysicsErrors::StaticTileOwnerConflict);
            CheckError(admission.Admit(other, Update(Submit, Key(2), 0, 1)), PhysicsErrors::CapacityExceeded);
            CHECK(admission.Complete(accepted.Value(), Cancelled).Value().stage == PhysicsStaticTileStage::Cancelled);
            REQUIRE(admission.CloseProducer(producer).HasValue());
            const auto recycled = admission.OpenProducer().Value();
            CHECK(recycled.slot.index == producer.slot.index);
            CHECK(recycled.slot.generation != producer.slot.generation);
            CheckError(admission.Admit(producer, request), PhysicsErrors::HandleStale);
            const auto fresh = admission.Admit(recycled, request);
            REQUIRE(fresh.HasValue());
            CheckError(admission.ReadPending(accepted.Value()), PhysicsErrors::HandleStale);
            auto transferred = std::move(admission);
            CheckError(admission.ReadPending(fresh.Value()), PhysicsErrors::HandleStale);
            const auto applied = transferred.Complete(fresh.Value(), Applied);
            REQUIRE(applied.HasValue());
            CHECK(applied.Value().stage == PhysicsStaticTileStage::Activated);
        }
#if HORO_TEST_PHYSICS_NATIVE
        using TileCommand = Detail::PhysicsStaticTileExecution;

        struct TileWorld final {
            const PhysicsStaticTileKey key = Key(5);
            PhysicsStaticTileAdmission registry = Open(905);
            PhysicsStaticTileProducer producer = registry.OpenProducer().Value();
            PhysicsCookedShapeCache cache = PhysicsCookedShapeCache::Create(Target, {}).Value();
            PhysicsTriangleMeshCookResult cooked;
            static constexpr auto Slot = PhysicsMaterialSlotId::FromValue(1);
            CollisionProfileId profile = CollisionProfileId::Parse("22345678-1234-4234-8234-123456789abc").Value();
            PhysicsQueryChannelId channel = PhysicsQueryChannelId::Parse("32345678-1234-4234-8234-123456789abc").Value();
            std::unique_ptr<PhysicsRuntime> runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
            std::unique_ptr<PhysicsWorld> world;

            TileWorld() {
                const std::array<Math::Vec3, 4> vertices{{{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}}};
                const std::array<PhysicsTriangleMeshSourceTriangle, 2> triangles{
                    {{.vertexIndices = {0, 2, 1}, .subshape = PhysicsShapeSubresourceId::FromValue(11), .materialSlot = Slot},
                     {.vertexIndices = {0, 3, 2}, .subshape = PhysicsShapeSubresourceId::FromValue(12), .materialSlot = Slot}}};
                const std::array materials{Slot};
                auto encoded = CookPhysicsTriangleMesh({.asset = key.asset,
                                                        .subresource = key.tile,
                                                        .vertices = vertices,
                                                        .triangles = triangles,
                                                        .materialSlots = materials,
                                                        .target = Target,
                                                        .sourceContext = "tile-905"});
                REQUIRE(encoded.HasValue());
                cooked = std::move(encoded).Value();
                const auto layer = CollisionLayerId::Parse("42345678-1234-4234-8234-123456789abc").Value();
                ProjectCollisionSchema schema{.defaultProfile = profile,
                                              .layers = {{layer}},
                                              .pairs = {{layer, layer, SimulationPairResponse::Block}},
                                              .queryChannels = {{channel}},
                                              .profiles = {{profile, layer, true, true, true, {{channel, CollisionQueryResponse::Block}}}}};
                world = runtime
                            ->PrepareWorld(Test::SmallWorldSettings(), {std::make_shared<const NormalizedCollisionSchema>(
                                                                            NormalizedCollisionSchema::Create(schema).Value()),
                                                                        1})
                            .Value();
                REQUIRE(world->Activate(producer.world).HasValue());
                Step(1);
            }

            void Step(std::uint64_t tick) {
                REQUIRE(world
                            ->AdvanceFixedTick(
                                {.simulationTick = tick, .sceneGeneration = 1, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                            .HasValue());
            }

            Detail::StaticTilePayload Payload(float height) {
                auto lease = cache.Acquire(cooked.descriptor, cooked.payload).Value();
                PhysicsSceneCollisionBinding collision{.profile = profile};
                for (const auto &triangle : lease.TriangleMesh()->triangles)
                    collision.colliders.push_back({{}, triangle.subshape, {{key.asset, 1, Slot}}});
                return {std::move(lease), {.translation = {0, height, 0}}, std::move(collision)};
            }

            PhysicsStaticTileReceipt Request(PhysicsStaticTileOperation operation, std::uint64_t prior) {
                PhysicsStaticTileUpdate update{operation, key, prior};
                if (operation != Retire) {
                    const auto payload = Payload(0);
                    update.content = PhysicsStaticTileContent{prior + 1, cooked.descriptor, payload.lease.TriangleMesh()->bounds};
                }
                auto accepted = registry.Admit(producer, update);
                REQUIRE(accepted.HasValue());
                return accepted.Value();
            }

            std::optional<PhysicsQueryHit> Ray(float x = 0.75F, float z = 0.5F) {
                std::array<PhysicsQueryHit, 2> hits;
                auto result = world->Query({.world = world->Identity(),
                                            .sceneGeneration = 1,
                                            .geometry = PhysicsRayQuery{{x, 4, z}, {0, -1, 0}, 10},
                                            .filter = {.channel = channel},
                                            .collection = PhysicsQueryCollection::All,
                                            .maximumHitCount = 2},
                                           hits);
                REQUIRE(result.HasValue());
                REQUIRE(result.Value().hitCount <= 1);
                REQUIRE_FALSE(result.Value().truncated);
                if (!result.Value().hitCount)
                    return {};
                return hits[0];
            }
        };

        /** @brief The middle cell is a hole. The left cell has a raised far corner and the right is level. */
        PhysicsHeightFieldCookResult CookGrid(const TileWorld &scene) {
            const std::array<float, 8> samples{0, 0, 2, 2, 0, 2, 2, 2};
            const std::array<std::uint8_t, 3> holes{0, 1, 0};
            const std::array slots{TileWorld::Slot, PhysicsMaterialSlotId::FromValue(2)};
            const std::array<PhysicsMaterialSlotId, 3> materials{slots[0], {}, slots[1]};
            auto grid = CookPhysicsHeightField({.asset = scene.key.asset,
                                                .subresource = scene.key.tile,
                                                .width = 4,
                                                .height = 2,
                                                .origin = {1, 0.5F, -1},
                                                .spacingX = 2,
                                                .spacingZ = 3,
                                                .sampleScaleY = 0.5F,
                                                .samples = samples,
                                                .cellHoles = holes,
                                                .cellMaterials = materials,
                                                .materialSlots = slots,
                                                .target = Target});
            REQUIRE(grid.HasValue());
            return std::move(grid).Value();
        }

        /** @brief Supply one exact authored slot per solid cell, skipping hole entries. */
        Detail::StaticTilePayload GridPayload(TileWorld &scene, const PhysicsHeightFieldCookResult &grid) {
            auto lease = scene.cache.Acquire(grid.descriptor, grid.payload).Value();
            PhysicsSceneCollisionBinding collision{.profile = scene.profile};
            const auto &field = *lease.HeightField();
            for (std::size_t cell = 0; cell < field.cellHoles.size(); ++cell) {
                if (!field.cellHoles[cell])
                    collision.colliders.push_back({.subshape = scene.key.tile,
                                                   .materials = {{scene.key.asset, 1, field.cellMaterials[cell]}},
                                                   .collider = 100 + cell});
            }
            return {std::move(lease), {.translation = {0, 0.5F, 0}}, std::move(collision)};
        }

        /** @brief Capture a real cooked descriptor in a pending submit or replacement. */
        PhysicsStaticTileReceipt RequestGrid(TileWorld &scene, const PhysicsHeightFieldCookResult &grid, std::uint64_t prior = 0) {
            const PhysicsStaticTileContent content{prior + 1, grid.descriptor, grid.bounds};
            auto accepted = scene.registry.Admit(scene.producer, {prior ? Replace : Submit, scene.key, prior, content});
            REQUIRE(accepted.HasValue());
            return accepted.Value();
        }

        TEST_CASE("A heightfield swaps atomically with a mesh and retains solid cell identity through eviction",
                  "[physics][native][tile-execution][heightfield-tile]") {
            TileWorld scene;
            const auto mesh = scene.Request(Submit, 0);
            auto first = TileCommand::Stage(*scene.world, scene.registry, mesh, scene.Payload(0)).Value();
            REQUIRE(first->Publish(scene.registry).Value().stage == PhysicsStaticTileStage::Activated);
            scene.Step(2);
            const auto previous = scene.Ray();
            REQUIRE(previous);
            const auto grid = CookGrid(scene);
            const auto replacement = RequestGrid(scene, grid, 1);
            auto staged = TileCommand::Stage(*scene.world, scene.registry, replacement, GridPayload(scene, grid));
            REQUIRE(staged.HasValue());
            REQUIRE(scene.cache.Evict(grid.descriptor).Value());
            CHECK(scene.Ray()->body == previous->body);
            CHECK_FALSE(scene.Ray(2.5F));
            REQUIRE(staged.Value()->Publish(scene.registry).Value().stage == PhysicsStaticTileStage::Activated);
            scene.Step(3);
            CHECK_FALSE(scene.Ray());
            CheckError(scene.world->ReadSceneBodyReconciliation(previous->body), PhysicsErrors::HandleStale);
            for (const auto point : std::array{Math::Vec2{2.5F, -0.25F}, Math::Vec2{1.5F, 1.25F}}) {
                const auto slope = scene.Ray(point.x, point.y);
                REQUIRE(slope);
                CHECK(slope->distanceMeters == Catch::Approx(2.75F).margin(0.001F));
                CHECK(slope->collider == 100);
                CHECK(slope->subshape == scene.key.tile);
                REQUIRE(slope->material);
                CHECK(slope->material->slot == TileWorld::Slot);
            }
            CHECK_FALSE(scene.Ray(4.F));
            const auto level = scene.Ray(6.5F);
            REQUIRE(level);
            CHECK(level->distanceMeters == Catch::Approx(2.F).margin(0.001F));
            CHECK(level->collider == 102);
            REQUIRE(level->material);
            CHECK(level->material->slot == PhysicsMaterialSlotId::FromValue(2));
            const auto retire = scene.Request(Retire, 2);
            auto last = TileCommand::Stage(*scene.world, scene.registry, retire).Value();
            REQUIRE(last->Publish(scene.registry).Value().stage == PhysicsStaticTileStage::Retired);
            scene.Step(4);
            CHECK_FALSE(scene.Ray(6.5F));
            CheckError(scene.world->ReadSceneBodyReconciliation(level->body), PhysicsErrors::HandleStale);
        }

        TEST_CASE("A copied heightfield contact survives retirement while its previous event publication expires",
                  "[physics][native][tile-execution][heightfield-tile]") {
            TileWorld scene;
            const auto grid = CookGrid(scene);
            const auto submit = RequestGrid(scene, grid);
            auto pending = TileCommand::Stage(*scene.world, scene.registry, submit, GridPayload(scene, grid));
            REQUIRE(pending.HasValue());
            REQUIRE(pending.Value()->Publish(scene.registry).Value().stage == PhysicsStaticTileStage::Activated);
            REQUIRE(scene.cache.Shutdown().HasValue());
            auto sphere = scene.world->CreateSceneShape(PhysicsSphereShape{0.25F});
            REQUIRE(sphere.HasValue());
            PhysicsSceneBodyDescriptor body;
            body.body.shape = sphere.Value();
            body.body.pose.translation = {6.5F, 2.2F, 0.5F};
            body.body.motion = PhysicsMotionType::Dynamic;
            body.body.mass = PhysicsMass{1};
            body.collision = PhysicsSceneCollisionBinding{.profile = scene.profile};
            const auto dynamic = scene.world->CreateSceneBody(body);
            REQUIRE(dynamic.HasValue());
            auto access = scene.world->IssueQueryEventCapability().Value();
            scene.Step(2);
            const auto tick = scene.world->PublishedTick();
            const PhysicsEventReadCommand read{access.Identity(), tick.eventTick, tick.publicationRevision, 8};
            std::array<PhysicsEventRecord, 8> events;
            const auto result = access.ReadEvents(read, events);
            REQUIRE(result.HasValue());
            REQUIRE(result.Value().recordCount > 0);
            const auto contact = events.front();
            REQUIRE(contact.kind == PhysicsEventKind::ContactBegin);
            const bool first = contact.pair.second.body == dynamic.Value();
            const auto &tile = first ? contact.pair.first : contact.pair.second;
            const auto &material = first ? contact.firstMaterial : contact.secondMaterial;
            const auto retire = scene.Request(Retire, 1);
            auto last = TileCommand::Stage(*scene.world, scene.registry, retire).Value();
            REQUIRE(last->Publish(scene.registry).Value().stage == PhysicsStaticTileStage::Retired);
            CheckError(access.ReadEvents(read, events), PhysicsErrors::QuerySnapshotStale);
            CHECK(tile.subshape == scene.key.tile);
            CHECK(tile.collider == 102);
            REQUIRE(material);
            CHECK(material->slot == PhysicsMaterialSlotId::FromValue(2));
            CheckError(scene.world->ReadSceneBodyReconciliation(tile.body), PhysicsErrors::HandleStale);
            scene.Step(3);
        }

        TEST_CASE("Invalid and cancelled heightfield publications leave no live tile",
                  "[physics][native][tile-execution][heightfield-tile]") {
            TileWorld scene;
            const auto grid = CookGrid(scene);
            const auto receipt = RequestGrid(scene, grid);
            const auto revision = scene.world->PublishedTick().publicationRevision;
            const auto reject = [&](Detail::StaticTilePayload payload, const ErrorCodeDescriptor &error) {
                CheckError(TileCommand::Stage(*scene.world, scene.registry, receipt, std::move(payload)), error);
                CHECK(scene.registry.ReadPending(receipt).HasValue());
            };
            auto bad = GridPayload(scene, grid);
            std::ranges::reverse(bad.collision.colliders);
            reject(std::move(bad), PhysicsErrors::MaterialDescriptorInvalid);
            auto duplicate = GridPayload(scene, grid);
            duplicate.collision.colliders.back().collider = duplicate.collision.colliders.front().collider;
            reject(std::move(duplicate), PhysicsErrors::DescriptorInvalid);
            auto foreign = GridPayload(scene, grid);
            foreign.collision.colliders.front().subshape = PhysicsShapeSubresourceId::FromValue(99);
            reject(std::move(foreign), PhysicsErrors::MaterialDescriptorInvalid);
            auto missing = GridPayload(scene, grid);
            missing.collision.colliders.pop_back();
            reject(std::move(missing), PhysicsErrors::DescriptorInvalid);
            auto outside = GridPayload(scene, grid);
            outside.pose.translation.x = Test::SmallWorldSettings().Values().bounds.localHalfExtentMeters;
            reject(std::move(outside), PhysicsErrors::DescriptorInvalid);
            reject(scene.Payload(0), PhysicsErrors::ShapeArtifactInvalid);
            CancellationSource source;
            auto pending = TileCommand::Stage(*scene.world, scene.registry, receipt, GridPayload(scene, grid), source.Token());
            REQUIRE(pending.HasValue());
            source.RequestCancellation();
            REQUIRE(pending.Value()->Publish(scene.registry).Value().stage == PhysicsStaticTileStage::Cancelled);
            CHECK(scene.world->PublishedTick().publicationRevision == revision);
            CHECK_FALSE(scene.Ray(6.5F));
            REQUIRE(scene.registry.CloseProducer(scene.producer).HasValue());
        }

        TEST_CASE("Streamed heightfield budgets count cells before skipping holes", "[physics][native][tile-execution][heightfield-tile]") {
            TileWorld scene;
            const std::array slots{TileWorld::Slot};
            for (const auto cells : {129U, 128U}) {
                const auto width = cells > 128 ? 130U : 17U;
                const auto height = cells > 128 ? 2U : 9U;
                const std::vector<float> samples(width * height);
                std::vector<std::uint8_t> holes(cells);
                std::vector<PhysicsMaterialSlotId> materials(cells, TileWorld::Slot);
                if (cells > 128) {
                    holes.back() = 1;
                    materials.back() = {};
                }
                const auto grid = CookPhysicsHeightField({.asset = scene.key.asset,
                                                          .subresource = scene.key.tile,
                                                          .width = width,
                                                          .height = height,
                                                          .spacingX = 1,
                                                          .spacingZ = 1,
                                                          .samples = samples,
                                                          .cellHoles = holes,
                                                          .cellMaterials = materials,
                                                          .materialSlots = slots,
                                                          .target = Target})
                                      .Value();
                const auto receipt = RequestGrid(scene, grid);
                auto staged = TileCommand::Stage(*scene.world, scene.registry, receipt, GridPayload(scene, grid));
                if (cells > 128) {
                    CheckError(staged, PhysicsErrors::CapacityExceeded);
                    REQUIRE(scene.registry.Complete(receipt, Cancelled).HasValue());
                    continue;
                }
                REQUIRE(staged.HasValue());
                REQUIRE(staged.Value()->Publish(scene.registry).Value().stage == PhysicsStaticTileStage::Activated);
                scene.Step(2);
                const auto last = scene.Ray(15.75F, 7.5F);
                REQUIRE(last);
                CHECK(last->collider == 227);
            }
        }

        TEST_CASE("Streamed mesh swaps one exact broadphase version and retains copied query evidence",
                  "[physics][native][tile-execution]") {
            TileWorld scene;
            auto submit = scene.Request(Submit, 0);
            auto first = TileCommand::Stage(*scene.world, scene.registry, submit, scene.Payload(0));
            REQUIRE(first.HasValue());
            CHECK_FALSE(scene.Ray());
            REQUIRE(first.Value()->Publish(scene.registry).Value().stage == PhysicsStaticTileStage::Activated);
            CheckError(first.Value()->Publish(scene.registry), PhysicsErrors::InvalidState);
            scene.Step(2);
            const auto original = scene.Ray();
            REQUIRE(original);
            CHECK(original->distanceMeters == Catch::Approx(4));
            CHECK(original->subshape == PhysicsShapeSubresourceId::FromValue(11));
            CHECK(scene.Ray(0.25F)->subshape == PhysicsShapeSubresourceId::FromValue(12));
            REQUIRE(original->material);
            CHECK(original->material->slot == TileWorld::Slot);
            auto replace = scene.Request(Replace, 1);
            const auto previous = scene.world->PublishedTick();
            auto replacement = TileCommand::Stage(*scene.world, scene.registry, replace, scene.Payload(1));
            REQUIRE(replacement.HasValue());
            CHECK(scene.Ray()->body == original->body);
            CHECK(scene.world->PublishedTick().publicationRevision == previous.publicationRevision);
            CheckError(scene.world->AdvanceFixedTick(
                           {.simulationTick = 3, .sceneGeneration = 1, .fixedDelta = Duration::FromNanoseconds(16'666'667)}),
                       PhysicsErrors::InvalidState);
            REQUIRE(replacement.Value()->Publish(scene.registry).Value().stage == PhysicsStaticTileStage::Activated);
            CHECK(scene.world->PublishedTick().publicationRevision > previous.publicationRevision);
            scene.Step(3);
            const auto current = scene.Ray();
            REQUIRE(current);
            CHECK(current->body != original->body);
            CHECK(current->distanceMeters == Catch::Approx(3));
            CheckError(scene.world->ReadSceneBodyReconciliation(original->body), PhysicsErrors::HandleStale);
            CheckError(TileCommand::Stage(*scene.world, scene.registry, replace, scene.Payload(1)), PhysicsErrors::HandleStale);
            auto retire = scene.Request(Retire, 2);
            auto last = TileCommand::Stage(*scene.world, scene.registry, retire);
            REQUIRE(last.HasValue());
            CHECK(scene.Ray()->body == current->body);
            REQUIRE(last.Value()->Publish(scene.registry).Value().stage == PhysicsStaticTileStage::Retired);
            scene.Step(4);
            CHECK_FALSE(scene.Ray());
            CHECK(original->material->asset == scene.key.asset);
            CHECK(scene.registry.CloseProducer(scene.producer).HasValue());
        }

        TEST_CASE("Cancelled replacement and world shutdown discard staged mesh storage without a partial publication",
                  "[physics][native][tile-execution]") {
            TileWorld scene;
            auto receipt = scene.Request(Submit, 0);
            auto bad = scene.Payload(0);
            std::ranges::reverse(bad.collision.colliders);
            CheckError(TileCommand::Stage(*scene.world, scene.registry, receipt, std::move(bad)), PhysicsErrors::MaterialDescriptorInvalid);
            auto first = TileCommand::Stage(*scene.world, scene.registry, receipt, scene.Payload(0));
            REQUIRE(first.HasValue());
            REQUIRE(first.Value()->Publish(scene.registry).HasValue());
            scene.Step(2);
            const auto original = scene.Ray();
            REQUIRE(original);
            const auto revision = scene.world->PublishedTick().publicationRevision;
            auto replacement = scene.Request(Replace, 1);
            CancellationSource source;
            auto staged = TileCommand::Stage(*scene.world, scene.registry, replacement, scene.Payload(1), source.Token());
            REQUIRE(staged.HasValue());
            source.RequestCancellation();
            REQUIRE(staged.Value()->Publish(scene.registry).Value().stage == PhysicsStaticTileStage::Cancelled);
            CHECK(scene.world->PublishedTick().publicationRevision == revision);
            CHECK(scene.Ray()->body == original->body);
            auto retry = scene.Request(Replace, 1);
            auto pending = TileCommand::Stage(*scene.world, scene.registry, retry, scene.Payload(2));
            REQUIRE(pending.HasValue());
            scene.world.reset();
            REQUIRE(pending.Value()->Publish(scene.registry).Value().stage == PhysicsStaticTileStage::Failed);
            CheckError(scene.registry.ReadPending(retry), PhysicsErrors::HandleStale);
            CHECK(original->subshape == PhysicsShapeSubresourceId::FromValue(11));
        }

        TEST_CASE("Closing a producer before its first publication releases the deferred native command",
                  "[physics][native][tile-execution]") {
            TileWorld scene;
            const auto receipt = scene.Request(Submit, 0);
            auto first = TileCommand::Stage(*scene.world, scene.registry, receipt, scene.Payload(0));
            REQUIRE(first.HasValue());
            const auto revision = scene.world->PublishedTick().publicationRevision;
            CheckError(TileCommand::Stage(*scene.world, scene.registry, receipt, scene.Payload(0)), PhysicsErrors::InvalidState);
            REQUIRE(scene.registry.CloseProducer(scene.producer).HasValue());
            CheckError(first.Value()->Publish(scene.registry), PhysicsErrors::HandleStale);
            CHECK(scene.world->PublishedTick().publicationRevision == revision);
            CHECK_FALSE(scene.Ray());
            scene.producer = scene.registry.OpenProducer().Value();
            REQUIRE(scene.producer != receipt.producer);
            auto next = scene.Request(Submit, 0);
            {
                auto cancelled = TileCommand::Stage(*scene.world, scene.registry, next, scene.Payload(0));
                REQUIRE(cancelled.HasValue());
            }
            REQUIRE(scene.registry.ReadPending(next).HasValue());
            auto retry = TileCommand::Stage(*scene.world, scene.registry, next, scene.Payload(0));
            REQUIRE(retry.HasValue());
            REQUIRE(retry.Value()->Publish(scene.registry).Value().stage == PhysicsStaticTileStage::Activated);
            scene.Step(2);
            const auto current = scene.Ray();
            REQUIRE(current);
            auto manual = scene.world->PrepareSceneGroup({}, {}).Value();
            const std::array retiring{current->body};
            CheckError(manual->PrepareRetirement(retiring, {}, {}), PhysicsErrors::InvalidState);
            manual.reset();
            CHECK(scene.Ray()->body == current->body);
        }
#endif
    }  // namespace
}  // namespace Horo::Physics
