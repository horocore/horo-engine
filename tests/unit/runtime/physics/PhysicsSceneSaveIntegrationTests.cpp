#include "PhysicsSceneSaveTestSupport.h"

namespace Horo::Physics::StateTest {
    namespace {
        TEST_CASE("Play rejects unpaired records and substituted controller settings before staging",
                  "[physics][native][save][scene][integration][paired-state]") {
            using enum PlaySavePhysicsReadPolicy;
            AssetSceneFixture assets{false, {47}};
            const auto baseline = ContinuationSceneDefinition(assets.material, assets.materialType, false, SceneControllers::Authored);
            auto identities = SceneRecords(baseline);
            std::ranges::sort(identities, {}, &Runtime::PersistentEntityRecord::identity);
            const auto encoded = Take(EncodePlaySaveScene({.definition = baseline, .identities = identities, .characterSceneRevision = 8}));
            const auto bytes = encoded.Bytes();
            CHECK(DecodePlaySaveSceneStructure(bytes, baseline, identities, CanonicalRecordRequired).HasError());
            CHECK(DecodePlaySaveSceneStructure(bytes.first(bytes.size() - 1), baseline, identities, PairedCharacterRequired).HasError());
            CHECK(Take(DecodePlaySaveSceneStructure(bytes, baseline, identities, PairedCharacterRequired)).characterSceneRevision == 8);

            Runtime::SceneDefinitionBuilder builder{baseline.Id(), baseline.Revision()};
            for (auto entity : baseline.Entities()) {
                if (auto &actor = entity.components.characterController)
                    actor->movement.maximumSlopeDegrees = 27.0F;
                builder.Add(std::move(entity));
            }
            for (const auto &asset : baseline.AssetDependencies())
                Check(builder.RequireAsset(asset));
            const auto changed = Take(std::move(builder).Build());
            CHECK(DecodePlaySaveSceneStructure(bytes, changed, identities, PairedCharacterRequired).HasError());
        }

        TEST_CASE("Play saves authored controllers and the solver through the same filesystem slot",
                  "[physics][native][save][scene][integration][paired-state]") {
            SceneSaveFixture fixture{false, {}, SceneControllers::Authored};
            const auto before = Take(fixture.native.Borrow());
            REQUIRE(before.characterBindings.size() == 2);
            const auto original = before.scene;
            const auto handle = before.characterBindings.back().handle;
            const auto initial = Take(before.character.ControllerTransform(handle)).position;
            const auto move = [&](std::uint64_t tick) {
                REQUIRE(
                    before.character
                        .QueueMovementCommand(
                            {.controller = handle, .tick = tick, .sequence = tick, .desiredVelocityMetersPerSecond = Math::Vec3{2, 0, 0}})
                        .HasValue());
                Check(fixture.native.AdvanceFixedTick(Duration::FromNanoseconds(16'666'667)));
            };
            move(6);
            const auto saved = Take(before.character.ControllerTransform(handle)).position;
            REQUIRE(saved != initial);
            const auto selection = fixture.SaveThenSelect();
            move(7);
            for (unsigned index = 0; index < 3; ++index)
                Check(fixture.native.AdvanceFixedTick(Duration::FromNanoseconds(16'666'667)));
            CHECK(Take(before.character.ControllerTransform(handle)).position != saved);
            Check(fixture.save->Request({.kind = Editor::PlaySaveCommandKind::Load, .selection = selection}));
            fixture.Ready();
            const auto resumed = Take(fixture.native.Borrow());
            REQUIRE(resumed.scene != original);
            REQUIRE(resumed.characterBindings.size() == 2);
            const auto fresh = resumed.characterBindings.back().handle;
            CHECK(fresh.sceneGeneration == resumed.scene.value);
            CHECK(resumed.character.ControllerTransform(handle).HasError());
            CHECK(Take(resumed.character.ControllerTransform(fresh)).position == saved);
            CHECK(resumed.physics.PublishedTick().completedTick == 6);
            CHECK(resumed.character.PublishedTick().completedTick == 6);
            Check(fixture.native.AdvanceFixedTick(Duration::FromNanoseconds(16'666'667)));
            CHECK(resumed.character.PublishedTick().completedTick == 7);
            (void)fixture.SaveThenSelect();
            fixture.CloseOwners();
            CHECK(fixture.closed);
        }

        TEST_CASE("Real Physics Save uses the production worker transport and 1481 Scene aggregate final gate",
                  "[physics][native][save][scene][integration]") {
            SceneSaveFixture fixture;
            const auto originalScene = fixture.assets.service.ActiveScene()->RuntimeId();
            const auto checkpoint = fixture.Wire();
            const auto selection = fixture.SaveThenSelect();
            for (unsigned index = 0; index < 4; ++index)
                Check(fixture.native.AdvanceFixedTick(Duration::FromNanoseconds(16'666'667)));
            REQUIRE(Take(fixture.native.Borrow()).physics.PublishedTick().completedTick == 9);
            Check(fixture.save->Request({.kind = Editor::PlaySaveCommandKind::Load, .selection = selection}));
            fixture.Ready();
            REQUIRE(fixture.assets.service.ActiveScene()->RuntimeId() != originalScene);
            CHECK(fixture.Wire() == checkpoint);
            auto pair = Take(fixture.native.Borrow());
            CHECK(pair.physics.PublishedTick().completedTick == 5);
            CHECK(pair.character.PublishedTick().completedTick == 5);
            Check(fixture.native.AdvanceFixedTick(Duration::FromNanoseconds(16'666'667)));
            CHECK(pair.physics.PublishedTick().completedTick == 6);
            CHECK(pair.character.PublishedTick().completedTick == 6);
            (void)fixture.SaveThenSelect();
            fixture.CloseOwners();
            CHECK(fixture.closed);
        }

        TEST_CASE("Real queued Physics Save re-prepares after owner structural revision and cancels without early publication",
                  "[physics][native][save][scene][preparation]") {
            SceneSaveFixture fixture;
            const auto original = fixture.assets.service.ActiveScene()->RuntimeId();
            Check(fixture.save->Request({.kind = Editor::PlaySaveCommandKind::SaveNew}));
            Check(fixture.save->BeginMutation());
            Runtime::SceneCommandBuffer commands;
            const auto scene = *fixture.assets.service.ActiveScene();
            const auto entity = *scene.Find({3});
            const auto current = Take(scene.Get(entity));
            auto transform = *current.localTransform;
            transform.translation.x += 0.25F;
            commands.SetLocalTransform(entity, transform);
            Check(fixture.assets.service.QueueStructuralCommands(std::move(commands)));
            Check(fixture.assets.service.OnPhase(Runtime::RuntimePhase::CommitDeferredLifecycleChanges,
                                                 {.frameNumber = ++fixture.frame, .cancellation = fixture.assets.cancellation.Token()}));
            Check(fixture.save->EndMutation());
            fixture.Ready();
            REQUIRE(fixture.assets.service.ActiveScene()->RuntimeId() == original);
            const auto page = Take(fixture.save->Snapshot()->manager->Page({.maximumRows = 16}));
            REQUIRE(page.rows.size() == 1);
            const auto selection =
                Take(fixture.save->Snapshot()->manager->Command(Runtime::SaveManagerCommandKind::Load, page.rows.front().slot));
            Check(fixture.save->Request({.kind = Editor::PlaySaveCommandKind::Load, .selection = selection}));
            Check(fixture.save->Request({.kind = Editor::PlaySaveCommandKind::Cancel}));
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
            while (fixture.save->Snapshot()->operationPending && std::chrono::steady_clock::now() < deadline) {
                (void)fixture.PumpResult();
                std::this_thread::yield();
            }
            CHECK_FALSE(fixture.save->Snapshot()->operationPending);
            CHECK(fixture.assets.service.ActiveScene()->RuntimeId() == original);
            fixture.CloseOwners();
        }
    }  // namespace
}  // namespace Horo::Physics::StateTest
