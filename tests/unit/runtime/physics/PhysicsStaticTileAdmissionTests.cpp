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

            std::optional<PhysicsQueryHit> Ray(float x = 0.75F) {
                std::array<PhysicsQueryHit, 2> hits;
                auto result = world->Query({.world = world->Identity(),
                                            .sceneGeneration = 1,
                                            .geometry = PhysicsRayQuery{{x, 4, 0.5F}, {0, -1, 0}, 10},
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
