#include "CharacterWorldTestHelpers.h"
#include "PhysicsSceneStateTestSupport.h"
#include "PhysicsSceneWorldTestAccess.h"
#include "internal/CharacterSceneFixedAccess.h"

namespace Horo::Physics::StateTest {
    namespace {
        /** @brief Existing canonical test access mutates real privately owned peers; no fake handle, clock or backend. */
        struct DirectPendingOwner final {
            std::unique_ptr<PhysicsRuntime> runtime;
            PhysicsSceneActivationAuthority authority;
            AssetSceneFixture assets;
            std::unique_ptr<PhysicsSceneActivationParticipant> participant;
            std::unique_ptr<Runtime::SceneStructuralParticipant> structural;
            std::unique_ptr<Runtime::SceneActivationCandidate> candidate;
            PhysicsSceneActivationCandidate *actual{};
            Runtime::RuntimeSceneView view;

            DirectPendingOwner() {
                runtime = Take(PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical));
                Check(runtime->BindStateSnapshotBuild(ActualStaticBinding(), StateRuntimeBudget()));
                const auto definition = ContinuationSceneDefinition(assets.material, assets.materialType, false);
                view = assets.Prepare(definition);
                participant = std::make_unique<PhysicsSceneActivationParticipant>(*runtime, authority, ContinuationSceneSettings());
                structural = participant->MakeStructuralParticipant();
                candidate = Take(participant->Prepare(definition, view));
                actual = dynamic_cast<PhysicsSceneActivationCandidate *>(candidate.get());
                REQUIRE(actual);
            }

            ~DirectPendingOwner() {
                candidate->Shutdown();
                candidate.reset();
                structural.reset();
                participant.reset();
            }

            void InstallUsedCharacter(bool retireController) {
                const auto descriptor = Character().Descriptor();
                auto peer = Take(Character::CharacterWorld::Prepare({descriptor.sceneGeneration, descriptor.physicsWorld,
                                                                     descriptor.collisionFilterGeneration, descriptor.originGeneration,
                                                                     descriptor.physicsSnapshotRevision},
                                                                    ContinuationSceneSettings().character));
                const auto controller = Take(peer->CreateController(Character::TestDetail::ControllerDescriptor(peer->Descriptor())));
                if (retireController)
                    Check(peer->DestroyController(controller));
                Check(peer->Activate());
                PhysicsSceneContainmentTestAccess::ReplaceCharacter(*actual, std::move(peer));
            }

            Detail::PhysicsSceneStateTarget Target() {
                return Take(Detail::PhysicsSceneHostAccess::StateTarget(*actual, false));
            }

            PhysicsWorld &World() {
                return PhysicsSceneContainmentTestAccess::World(*actual);
            }

            Character::CharacterWorld &Character() {
                return PhysicsSceneContainmentTestAccess::CharacterWorld(*actual);
            }
        };

        TEST_CASE("Pending continuation rejects an empty peer with stale activation evidence before decoding",
                  "[physics][native][state][scene][character][paired-state]") {
            DirectPendingOwner fixture;
            SceneOwnerFixture source{*fixture.runtime, 41};
            source.Publish();
            source.Advance();
            const auto checkpoint = Take(source.PrepareCapture()->Capture());
            const auto target = fixture.Target();
            const auto decode = [&] {
                return target.DecodeInput(checkpoint->Bytes(), 8U * 1024U * 1024U, 256U * 1024U * 1024U);
            };
            REQUIRE(decode().HasValue());
            auto descriptor = fixture.Character().Descriptor();
            SECTION("Collision filter generation") {
                ++descriptor.collisionFilterGeneration;
            }
            SECTION("Origin generation") {
                ++descriptor.originGeneration;
            }
            SECTION("Query revision beyond the initial unpublished scene") {
                REQUIRE(fixture.World().PublishedTick().publicationRevision == 0);
                REQUIRE(descriptor.physicsSnapshotRevision == 1);
                ++descriptor.physicsSnapshotRevision;
            }
            auto peer = Take(Character::CharacterWorld::Prepare({descriptor.sceneGeneration, descriptor.physicsWorld,
                                                                 descriptor.collisionFilterGeneration, descriptor.originGeneration,
                                                                 descriptor.physicsSnapshotRevision},
                                                                ContinuationSceneSettings().character));
            Check(peer->Activate());
            PhysicsSceneContainmentTestAccess::ReplaceCharacter(*fixture.actual, std::move(peer));
            Check(fixture.candidate->ValidatePublication());
            const auto before = fixture.World().PublishedTick();
            Test::RequireError(decode(), PhysicsErrors::QuerySnapshotStale);
            CHECK(SamePublication(fixture.World().PublishedTick(), before));
            CHECK(fixture.Character().PublishedTick().completedTick == 0);
        }

        TEST_CASE("A Character-only rebase invalidates a prepared scene capture at the same tick",
                  "[physics][native][state][scene][character][paired-state]") {
            auto runtime = Take(PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical));
            Check(runtime->BindStateSnapshotBuild(ActualStaticBinding(), StateRuntimeBudget()));
            SceneOwnerFixture source{*runtime, 41};
            source.Publish();
            source.Advance();
            auto capture = source.PrepareCapture();
            const auto target = Take(source.host.PublishedStateTarget());
            REQUIRE(Take(target.CaptureReady()));
            auto pair = Take(source.host.Borrow());
            const auto physicsTick = pair.physics.PublishedTick();
            const auto characterTick = pair.character.PublishedTick();
            const auto owner = pair.character.Descriptor();
            Check(Character::Detail::CharacterSceneFixedAccess::Rebase(pair.character, owner, characterTick, {1, 0, 0},
                                                                       owner.originGeneration + 1, owner.physicsSnapshotRevision + 1));
            REQUIRE(pair.character.PublishedTick().completedTick == physicsTick.completedTick);
            const auto ready = target.CaptureReady();
            const auto captured = capture->Capture();
            CHECK(ready.HasError());
            Test::RequireError(captured, PhysicsErrors::QuerySnapshotStale);
            Test::RequireError(ready, PhysicsErrors::QuerySnapshotStale);
            CHECK(SamePublication(pair.physics.PublishedTick(), physicsTick));
        }

        TEST_CASE("An empty Character peer cannot expose a future Physics query revision at the same completed tick",
                  "[physics][native][state][scene][character][paired-state]") {
            auto runtime = Take(PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical));
            Check(runtime->BindStateSnapshotBuild(ActualStaticBinding(), StateRuntimeBudget()));
            SceneOwnerFixture source{*runtime, 41};
            source.Publish();
            source.Advance(3);
            const auto target = Take(source.host.PublishedStateTarget());
            auto pair = Take(source.host.Borrow());
            const auto physicsTick = pair.physics.PublishedTick();
            const auto characterTick = pair.character.PublishedTick();
            REQUIRE(characterTick.completedTick == physicsTick.completedTick);
            REQUIRE(pair.character.Descriptor().physicsSnapshotRevision < physicsTick.publicationRevision);
            REQUIRE(Take(target.CaptureReady()));
            auto capture = source.PrepareCapture();
            Check(pair.character.RefreshPhysicsSnapshot(pair.physics.Identity(), physicsTick.publicationRevision));
            REQUIRE(capture->Capture().HasValue());

            // Simulate a host submitting a revision one publication ahead of its paired Physics owner.
            Check(pair.character.RefreshPhysicsSnapshot(pair.physics.Identity(), physicsTick.publicationRevision + 1));
            Test::RequireError(target.CaptureReady(), PhysicsErrors::QuerySnapshotStale);
            Test::RequireError(capture->Capture(), PhysicsErrors::QuerySnapshotStale);
            CHECK(pair.character.PublishedTick() == characterTick);
            CHECK(SamePublication(pair.physics.PublishedTick(), physicsTick));
        }

        TEST_CASE("Actual used Character pending owner is denied even after its last controller retires",
                  "[physics][native][state][scene][character]") {
            for (const bool retired : {false, true}) {
                DirectPendingOwner fixture;
                fixture.InstallUsedCharacter(retired);
                const auto target = fixture.Target();
                CHECK(fixture.Character().ActiveControllerCount() == (retired ? 0 : 1));
                Test::RequireError(target.DecodeInput({}, 1024, 1024),
                                   retired ? Character::CharacterErrors::InvalidState : PhysicsErrors::OperationUnsupported);
                CHECK(fixture.World().PublishedTick().completedTick == 0);
                Check(fixture.candidate->ValidatePublication());
            }
        }

        TEST_CASE("Actual already-ticked pending Physics owner cannot adopt a different continuation",
                  "[physics][native][state][scene][character]") {
            DirectPendingOwner fixture;
            const auto target = fixture.Target();
            Check(fixture.World().AdvanceFixedTick({.simulationTick = 1,
                                                    .sceneGeneration = fixture.view.RuntimeId().value,
                                                    .fixedDelta = Duration::FromNanoseconds(16'666'667)}));
            const auto before = fixture.World().PublishedTick();
            Test::RequireError(target.DecodeInput({}, 1024, 1024), PhysicsErrors::QuerySnapshotStale);
            CHECK(SamePublication(fixture.World().PublishedTick(), before));
            CHECK(fixture.Character().PublishedTick().completedTick == 0);
        }

        TEST_CASE("Actual pending Physics target is revoked by publication before any malformed decode can run",
                  "[physics][native][state][scene]") {
            DirectPendingOwner fixture;
            const auto target = fixture.Target();
            Check(fixture.candidate->ValidatePublication());
            fixture.candidate->Publish();
            Test::RequireError(target.DecodeInput({}, 1024, 1024), PhysicsErrors::CapabilityStale);
            CHECK(fixture.World().PublishedTick().completedTick == 0);
        }
    }  // namespace
}  // namespace Horo::Physics::StateTest
