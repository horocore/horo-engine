#include "AllocationProbe.h"
#include "CharacterDebugGeometry.h"
#include "CharacterDebugTable.h"
#include "Horo/Physics/CharacterWorld.h"
#include "editor/renderer/grid/ViewportOverlayTriangles.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <optional>

namespace Horo::Editor {
    namespace {
        namespace C = Character;
        using Layer = CharacterDebugLayer;
        using Status = CharacterDebugGeometryStatus;
        using Math::Vec3;

        enum class Scene {
            Spawn,
            Platform,
            Stair
        };

        Result<C::CharacterOverlapProbeResult> Clear(void *, const C::CharacterOverlapProbeRequest &) noexcept {
            return Result<C::CharacterOverlapProbeResult>::Success({});
        }

        /** @brief Controlled live platform, with the X axis rotated to negative Z. */
        Result<std::optional<C::CharacterPlatformBodyEvidence>> Body(void *, Physics::BodyHandle body, Physics::ShapeHandle shape,
                                                                     std::uint64_t) noexcept {
            C::CharacterPlatformBodyEvidence sample{body,
                                                    shape,
                                                    Physics::PhysicsMotionType::Kinematic,
                                                    {{3, 0, 4}, {0, 0.70710677F, 0, 0.70710677F}}};
            return Result<std::optional<C::CharacterPlatformBodyEvidence>>::Success(sample);
        }

        /** @brief Return a sloped platform or a level floor with a 0.3 m riser and a clear landing. */
        Result<C::CharacterSweepProbeResult> Sweep(void *context, const C::CharacterSweepProbeRequest &request) noexcept {
            const bool platform = *static_cast<const Scene *>(context) == Scene::Platform;
            C::CharacterSweepProbeResult result;
            auto &hit = result.hits.front();
            hit.shape = {request.physicsWorld, {5, 3}};
            if (request.direction.y < -0.5F) {
                const float floor = !platform && request.position.x > 0.2F ? 0.3F : 0.0F;
                hit.point = {request.position.x, floor, 0};
                hit.distanceMeters = std::max(0.0F, request.position.y - 1.0F - floor);
                if (platform) {
                    hit.body = Physics::BodyHandle{request.physicsWorld, {4, 2}};
                    hit.normal = {0.6F, 0.8F, 0};
                }
            } else if (!platform && request.direction.x > 0.5F && request.position.y < 1.319F) {
                hit.normal = {-1, 0, 0};
                hit.point = {0.2F, 0.3F, 0};
                hit.distanceMeters = std::max(0.0F, (0.2F - request.position.x) / request.direction.x);
            } else
                return Result<C::CharacterSweepProbeResult>::Success({});
            result.hitCount = hit.distanceMeters <= request.maximumDistanceMeters ? 1 : 0;
            return Result<C::CharacterSweepProbeResult>::Success(result);
        }

        /** @brief Use public Character lifecycle APIs, then discard the world before generating any lines. */
        C::CharacterDebugSnapshot Capture(Scene scene, bool omit = false, bool idle = false, PhysicsPaneSection *section = nullptr) {
            const auto physics = Physics::PhysicsWorldId::Create(81).Value();
            C::CharacterWorldSettingsDescriptor settings;
            settings.capacities.maximumControllers = 1;
            auto world = C::CharacterWorld::Prepare({61, physics, 91, 101}, C::CharacterWorldSettings::Capture(settings).Value()).Value();
            const auto owner = world->Descriptor();
            C::CharacterControllerDescriptor descriptor;
            descriptor.sceneGeneration = owner.sceneGeneration;
            descriptor.characterWorld = owner.identity;
            descriptor.physicsWorld = physics;
            descriptor.collisionProfile = Physics::CollisionProfileId::Parse("22345678-1234-4234-8234-123456789abc").Value();
            descriptor.queryChannel = Physics::PhysicsQueryChannelId::Parse("32345678-1234-4234-8234-123456789abc").Value();
            descriptor.defaultMaterial = {Assets::AssetId::Parse("12345678-1234-4234-8234-123456789abc").Value(), 3,
                                          Physics::PhysicsMaterialSlotId::FromValue(5)};
            descriptor.collisionRootPosition = {0, 1.02F, 0};
            if (scene == Scene::Spawn) {
                descriptor.up = {1, 0, 0};
                descriptor.collisionRootPosition = {2, 3, 4};
            }
            if (scene != Scene::Stair)
                descriptor.gravity = {};
            const auto controller = world->CreateController(descriptor).Value();
            REQUIRE(world->Activate().HasValue());
            C::CharacterPhysicsQueryContext query{owner.sceneGeneration,
                                                  owner.identity,
                                                  physics,
                                                  &scene,
                                                  Clear,
                                                  owner.collisionFilterGeneration,
                                                  owner.originGeneration,
                                                  0,
                                                  owner.physicsSnapshotRevision,
                                                  Sweep,
                                                  Body,
                                                  C::CharacterQueryFrameCapability::PredictedBodyPose};
            REQUIRE(world->SpawnController(controller, query).HasValue());
            if (scene != Scene::Spawn || idle) {
                if (!idle) {
                    const auto velocity = scene == Scene::Stair ? Vec3{30, 0, 0} : Vec3{};
                    REQUIRE(world
                                ->QueueMovementCommand(
                                    {.controller = controller, .tick = 1, .sequence = 1, .desiredVelocityMetersPerSecond = velocity})
                                .HasValue());
                }
                query.tick = 1;
                REQUIRE(world
                            ->AdvanceFixedTick({.tick = 1,
                                                .sceneGeneration = owner.sceneGeneration,
                                                .fixedDelta = Duration::FromNanoseconds(16'666'667),
                                                .query = query})
                            .HasValue());
            }
            C::CharacterDebugCaptureRequest request{controller, physics, owner.collisionFilterGeneration, owner.originGeneration};
            if (omit) {
                request.maximumProbes = 0;
                request.maximumContacts = 0;
            }
            const auto capture = world->CaptureDebugSnapshot(request);
            REQUIRE(capture.snapshot.has_value());
            if (section) {
                const Physics::PhysicsSceneCharacterBinding binding{{17}, {31}, controller, {{owner.sceneGeneration}, {0, 7}}};
                const PhysicsPaneStamp stamp{physics.Value(), 1, 1};
                const CharacterPaneSource source{*world, {&binding, 1}};
                *section = CaptureCharacterPane(source, stamp);
                CHECK_FALSE(CaptureCharacterPane(source, {physics.Value(), 2, 1}).available);
                CHECK_FALSE(CaptureCharacterPane(source, {physics.Value() + 1, 1, 1}).available);
                std::array<Physics::PhysicsSceneCharacterBinding, 65> stale{};
                stale[0] = binding;
                stale[1] = binding;
                ++stale[1].handle.slot.generation;
                stale[2] = binding;
                ++stale[2].owner.runtime.value;
                stale.back() = binding;
                const auto partial = CaptureCharacterPane({*world, stale}, stamp);
                REQUIRE(partial.available);
                CHECK(partial.rows.size() == 1);
                CHECK(partial.dropped == 63);
                CHECK(partial.truncated == 1);
                world->Shutdown();
                CHECK_FALSE(CaptureCharacterPane(source, stamp).available);
            } else
                world->Shutdown();
            return *capture.snapshot;
        }
    }  // namespace

    TEST_CASE("Play Character inspection keeps exact support and rejects stale or excessive bindings",
              "[editor][character][debugger][play]") {
        PhysicsPaneSection section;
        const auto snapshot = Capture(Scene::Platform, false, false, &section);
        REQUIRE(section.available);
        REQUIRE(section.rows.size() == 1);
        const auto &row = section.rows.front();
        CHECK(row.primary == "17 / 31");
        CHECK(row.detailKey == "character.grounded");
        REQUIRE(row.character);
        const auto key = row.character->key;
        CHECK(section.FindCharacter(key) == 0);
        auto replaced = key;
        ++replaced.entityGeneration;
        CHECK_FALSE(section.FindCharacter(replaced));
        replaced = key;
        ++replaced.generation;
        CHECK_FALSE(section.FindCharacter(replaced));
        auto duplicate = section;
        duplicate.rows.push_back(row);
        CHECK_FALSE(duplicate.FindCharacter(key));
        CHECK(row.character->sourceTick == 1);
        CHECK(row.character->age == 0);
        CHECK(row.character->platform == "4.2");
        REQUIRE(snapshot.Locomotion());
        CHECK(row.character->contacts == snapshot.Locomotion()->movement.contactCount);
        CHECK(row.character->slopeDegrees == snapshot.Locomotion()->movement.groundSlopeDegrees);
        CHECK(row.character->probes == snapshot.Probes().size());
        CHECK(row.character->probeCapacity == snapshot.ProbeRetentionCapacity());
    }

    TEST_CASE("Play Character inspection shows an idle spawn without claiming ground or contacts", "[editor][character][debugger][play]") {
        PhysicsPaneSection section;
        const auto snapshot = Capture(Scene::Spawn, false, true, &section);
        REQUIRE(section.available);
        REQUIRE(section.rows.size() == 1);
        const auto &row = section.rows.front();
        CHECK(row.detailKey == "character.no_movement");
        REQUIRE(row.character);
        CHECK(row.character->sourceTick == snapshot.Identity().sourceTick);
        CHECK(row.character->age == 1);
        CHECK_FALSE(row.character->contacts);
        CHECK_FALSE(row.character->platform);
        CHECK_FALSE(row.character->slopeDegrees);
    }

    TEST_CASE("Detached Character capsule expands into visible viewport ribbons at multiple pixel scales",
              "[physics][editor][character][geometry][overlay]") {
        const auto snapshot = Capture(Scene::Spawn);
        std::array<Vec3, 160> positions{};
        const auto lines = BuildCharacterDebugGeometry({&snapshot, snapshot.Identity()}, positions);
        REQUIRE(lines.status == Status::Ready);
        const Render::RenderCameraView camera{{2, 3, 9}, {2, 3, 4}};
        std::array<Render::MeshVertex, 480> mesh;
        for (float pixels : {1.F, 2.F, 3.F}) {
            std::size_t count{};
            REQUIRE(BuildViewportOverlayTriangles({{lines.positions, {1, 1, 1}}, camera, {800, 600}, pixels}, mesh, count));
            CHECK(count > 0);
            CHECK(count % 6 == 0);
            CHECK(std::ranges::all_of(std::span{mesh}.first(count), [](const auto &vertex) {
                return Math::IsFinite(vertex.position);
            }));
        }
    }

    TEST_CASE("Detached Character capsule uses published up and preserves complete line pairs", "[editor][character][geometry]") {
        const auto snapshot = Capture(Scene::Spawn);
        const CharacterDebugGeometryRequest request{&snapshot, snapshot.Identity()};
        std::array<Vec3, 160> positions{};
        const auto full = BuildCharacterDebugGeometry(request, positions);
        REQUIRE(full.status == Status::Ready);
        REQUIRE(full.positions.size() == 136);
        CHECK_FALSE(full.outputTruncated);
        CHECK_FALSE(full.evidenceLimited);
        CHECK(std::ranges::min(full.positions, {}, &Vec3::x).x == Catch::Approx(1));
        CHECK(std::ranges::max(full.positions, {}, &Vec3::x).x == Catch::Approx(3));
        CHECK(std::ranges::max(full.positions, {}, &Vec3::y).y == Catch::Approx(3.5F));
        for (auto point : full.positions)
            CHECK(Math::IsFinite(point));

        std::array<Vec3, 3> shortBuffer{};
        const auto limited = BuildCharacterDebugGeometry(request, shortBuffer);
        CHECK(limited.outputTruncated);
        CHECK(limited.requiredVertexCount == full.positions.size());
        REQUIRE(limited.positions.size() == 2);
        CHECK(std::ranges::equal(limited.positions, full.positions.first(2)));
        CHECK(shortBuffer.back() == Vec3{});
        CHECK(BuildCharacterDebugGeometry(request, {}).requiredVertexCount == full.positions.size());
        std::array<Vec3, 160> overlap{};
        const auto recovery = BuildCharacterDebugGeometry({&snapshot, snapshot.Identity(), Layer::Probes}, overlap);
        CHECK(std::ranges::equal(recovery.positions, full.positions));
        for (const auto layer : {Layer::Contacts, Layer::GroundProbes, Layer::Normals, Layer::Slope, Layer::Step, Layer::Platform})
            CHECK(BuildCharacterDebugGeometry({&snapshot, snapshot.Identity(), layer}, positions).status == Status::Unavailable);
    }

    TEST_CASE("Character overlay rejects absent, foreign and aged evidence before writing", "[editor][character][geometry]") {
        const auto snapshot = Capture(Scene::Spawn, false, true);
        std::array<Vec3, 2> positions{};
        CHECK(BuildCharacterDebugGeometry({}, positions).status == Status::Unavailable);
        CharacterDebugGeometryRequest request{&snapshot, snapshot.Identity()};
        REQUIRE(request.expected.ageTicks == 1);
        CHECK(BuildCharacterDebugGeometry(request, positions).status == Status::Stale);
        request.maximumAgeTicks = 1;
        const auto reject = [&](auto mutate) {
            auto stale = request;
            mutate(stale.expected);
            const auto result = BuildCharacterDebugGeometry(stale, positions);
            CHECK(result.status == Status::Stale);
            CHECK(result.positions.empty());
        };
        reject([](auto &id) {
            ++id.controller.sceneGeneration;
        });
        reject([](auto &id) {
            ++id.controller.slot.generation;
        });
        reject([](auto &id) {
            id.controller.world = {};
        });
        reject([](auto &id) {
            id.physicsWorld = {};
        });
        reject([](auto &id) {
            ++id.originGeneration;
        });
        reject([](auto &id) {
            ++id.collisionFilterGeneration;
        });
        reject([](auto &id) {
            ++id.physicsSnapshotRevision;
        });
        reject([](auto &id) {
            ++id.controllerStateRevision;
        });
        reject([](auto &id) {
            ++id.worldPublicationRevision;
        });
        reject([](auto &id) {
            ++id.transformPublicationRevision;
        });
        CHECK(positions.front() == Vec3{});
        CHECK(BuildCharacterDebugGeometry(request, positions).status == Status::Ready);
        request.layer = static_cast<Layer>(255);
        CHECK(BuildCharacterDebugGeometry(request, positions).status == Status::Invalid);
    }

    TEST_CASE("Platform, slope and contact lines use only retained Character facts", "[editor][character][geometry]") {
        const auto snapshot = Capture(Scene::Platform);
        std::array<Vec3, 160> storage{};
        const auto draw = [&](Layer layer) {
            return BuildCharacterDebugGeometry({&snapshot, snapshot.Identity(), layer}, storage);
        };
        const auto platform = draw(Layer::Platform);
        REQUIRE(platform.positions.size() == 6);
        CHECK(platform.positions.front() == Vec3{3, 0, 4});
        CHECK(Math::NearlyEqual(platform.positions[1], {3, 0, 3.5F}));
        const auto slope = draw(Layer::Slope);
        REQUIRE(slope.slopeDegrees.has_value());
        CHECK(slope.sliding == false);
        CHECK(*slope.slopeDegrees == Catch::Approx(36.8699F).margin(0.001F));
        REQUIRE(slope.positions.size() == 4);
        CHECK(Math::NearlyEqual(slope.positions[1], {0.3F, 0.4F, 0}));
        const auto normals = draw(Layer::Normals);
        REQUIRE(normals.positions.size() == 2);
        CHECK(Math::NearlyEqual(normals.positions[1], {0.3F, 0.4F, 0}));
        CHECK(draw(Layer::Contacts).positions.size() == 6);
        CHECK(draw(Layer::GroundProbes).status == Status::Ready);
        CHECK(draw(Layer::Step).stepApplied == false);
        const auto omitted = Capture(Scene::Platform, true);
        for (const auto layer : {Layer::GroundProbes, Layer::Contacts, Layer::Normals}) {
            const auto missing = BuildCharacterDebugGeometry({&omitted, omitted.Identity(), layer}, storage);
            CHECK(missing.status == Status::Unavailable);
            CHECK(missing.evidenceLimited);
            CHECK_FALSE(missing.outputTruncated);
        }
        CHECK(BuildCharacterDebugGeometry({&omitted, omitted.Identity(), Layer::Slope}, storage).status == Status::Ready);
    }

    TEST_CASE("Character step lines follow actual casts independently from ground probes", "[editor][character][geometry]") {
        const auto snapshot = Capture(Scene::Stair);
        std::array<Vec3, 512> storage{};
        const auto step = BuildCharacterDebugGeometry({&snapshot, snapshot.Identity(), Layer::Step}, storage);
        REQUIRE(step.stepApplied == true);
        REQUIRE_FALSE(step.outputTruncated);
        REQUIRE(step.positions.size() >= 2);
        const auto first = std::ranges::find(snapshot.Probes(), C::CharacterDebugProbePurpose::Step, &C::CharacterDebugProbe::purpose);
        REQUIRE(first != snapshot.Probes().end());
        CHECK(step.positions[0] == first->position);
        CHECK(step.positions[1] == first->position + first->direction * first->distanceMeters);
        const auto ground = BuildCharacterDebugGeometry({&snapshot, snapshot.Identity(), Layer::GroundProbes}, storage);
        // This landing was resolved by the step casts. No separate ground cast was issued.
        CHECK(ground.status == Status::Unavailable);
        CHECK(ground.positions.empty());
    }

    TEST_CASE("Detached Character layer builds require no owner-thread allocations", "[editor][character][geometry]") {
        const auto snapshot = Capture(Scene::Platform);
        std::array<Vec3, 160> storage{};
        std::size_t count{};
        const auto allocations = [&] {
            const Tests::AllocationProbe::ScopedMeasurement measurement;
            for (const auto layer : {Layer::Capsule, Layer::GroundProbes, Layer::Probes, Layer::Contacts, Layer::Normals, Layer::Slope,
                                     Layer::Step, Layer::Platform}) {
                count += BuildCharacterDebugGeometry({&snapshot, snapshot.Identity(), layer}, storage).positions.size();
            }
            return measurement.Snapshot();
        }();
        CHECK(count > 136);
        CHECK(allocations.requests == 0);
    }
}  // namespace Horo::Editor
