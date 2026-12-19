#include "PhysicsSceneStateTestSupport.h"

namespace Horo::Physics::StateTest {
    namespace {
        void VerifyRollback(PhysicsRuntime &runtime, const Detail::CharacterSaveCut &cut) {
            SceneOwnerFixture receiver{runtime, 86, 1, true, SceneControllers::Authored};
            auto target = Take(receiver.host.PendingStateTarget(receiver.view.RuntimeId()));
            const auto &content = receiver.content;
            const auto bytes = cut.physics->Bytes();
            const auto prepare = [&](const Detail::CharacterSceneContinuation &record) {
                auto input = Take(target.DecodeJoinedInput(bytes, bytes.size(), SceneStoragePolicy().maximumRetainedBytes));
                return target.PrepareJoinedRestore(std::move(input), record, receiver.identities, SceneStoragePolicy(),
                                                   content->Fingerprint(), content, {});
            };
            auto mismatched = cut.expected;
            mismatched.physicsCheckpoint.bytes.front() ^= 1;
            Test::RequireError(prepare({cut.bytes, mismatched}), PhysicsErrors::ProfileUnsupported);
            mismatched = cut.expected;
            ++mismatched.committedTick;
            Test::RequireError(prepare({cut.bytes, mismatched}), PhysicsErrors::ProfileUnsupported);
            mismatched = cut.expected;
            mismatched.determinismFingerprint.bytes.front() ^= 1;
            Test::RequireError(prepare({cut.bytes, mismatched}), PhysicsErrors::ProfileUnsupported);
            Check(receiver.candidate->ValidatePublication());
            auto broken = cut.bytes;
            broken.back() ^= std::byte{1};
            REQUIRE(prepare({broken, cut.expected}).HasError());
            REQUIRE(receiver.candidate->ValidatePublication().HasError());
            CHECK_FALSE(receiver.host.HasPublishedScene());
        }

        void VerifyResume(PhysicsRuntime &runtime, const Detail::CharacterSaveCut &cut) {
            SceneOwnerFixture receiver{runtime, 87, 1, true, SceneControllers::Authored};
            auto target = Take(receiver.host.PendingStateTarget(receiver.view.RuntimeId()));
            const auto &content = receiver.content;
            const auto bytes = cut.physics->Bytes();
            Test::RequireError(target.DecodeInput(bytes, bytes.size(), SceneStoragePolicy().maximumRetainedBytes),
                               PhysicsErrors::OperationUnsupported);
            auto input = Take(target.DecodeJoinedInput(bytes, bytes.size(), SceneStoragePolicy().maximumRetainedBytes));
            Check(content->ValidateMaterials(input->Construction()));
            const auto restored = Take(target.PrepareJoinedRestore(std::move(input), {cut.bytes, cut.expected}, receiver.identities,
                                                                   SceneStoragePolicy(), content->Fingerprint(), content, {}));
            Check(restored->ValidateAndArm());
            receiver.Publish();
            const auto pair = Take(receiver.host.Borrow());
            REQUIRE(pair.characterBindings.size() == 2);
            CHECK(pair.physics.PublishedTick().completedTick == cut.expected.committedTick);
            CHECK(pair.character.PublishedTick().completedTick == cut.expected.committedTick);
            const auto decoded = Take(Character::CharacterStateCodecV1::Decode(cut.bytes, cut.expected, cut.roster));
            for (std::size_t i = 0; i < pair.characterBindings.size(); ++i) {
                const auto &binding = pair.characterBindings[i];
                CHECK(binding.object.value == cut.roster[i].object);
                CHECK(binding.handle.sceneGeneration == receiver.view.RuntimeId().value);
                CHECK(Take(pair.character.ControllerTransform(binding.handle)).position == decoded.controllers[i].position);
            }
            receiver.Advance();
            CHECK(pair.physics.PublishedTick().completedTick == cut.expected.committedTick + 1);
            CHECK(pair.character.PublishedTick().completedTick == cut.expected.committedTick + 1);
        }

        void AdvanceControllers(SceneOwnerFixture &source) {
            const auto pair = Take(source.host.Borrow());
            for (std::uint64_t tick = 1; tick <= 3; ++tick) {
                for (const auto &row : pair.characterBindings)
                    REQUIRE(pair.character
                                .QueueMovementCommand({.controller = row.handle,
                                                       .tick = tick,
                                                       .sequence = tick,
                                                       .desiredVelocityMetersPerSecond = Math::Vec3{1, 0, 0}})
                                .HasValue());
                source.Advance();
            }
        }

        TEST_CASE("A published Scene with controllers requires a paired cut and canonical authored order",
                  "[physics][native][state][scene][character][paired-state]") {
            auto runtime = Take(PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical));
            Check(runtime->BindStateSnapshotBuild(ActualStaticBinding(), StateRuntimeBudget()));
            SceneOwnerFixture source{*runtime, 41, 1, false, SceneControllers::Authored};
            source.Publish();
            const auto pair = Take(source.host.Borrow());
            AdvanceControllers(source);
            const auto target = Take(source.host.PublishedStateTarget());
            const auto &content = source.content;
            Test::RequireError(target.PrepareCapture(source.identities, SceneStoragePolicy(), content->Fingerprint(), content),
                               PhysicsErrors::OperationUnsupported);
            const auto capture =
                Take(target.PrepareJoinedCapture(source.identities, SceneStoragePolicy(), content->Fingerprint(), content));
            Test::RequireError(capture->Capture(), PhysicsErrors::OperationUnsupported);
            std::array<std::uint8_t, 16> id{};
            id.back() = 1;
            Runtime::RuntimeSaveCaptureProvenance provenance{Take(Runtime::CapturedStateId::FromBytes(id)),
                                                             {3},
                                                             41,
                                                             source.view.StructuralRevision(),
                                                             1};
            const Detail::CharacterSaveProfile profile{.sceneRevision = source.view.DefinitionRevision().value,
                                                       .worldIdentity = source.view.DefinitionId().value,
                                                       .originRevision = 1,
                                                       .collisionSchema = 1,
                                                       .profileRevision = 1};
            const auto cut = Take(capture->CaptureJoined(provenance, profile));
            REQUIRE(cut.roster.size() == 2);
            CHECK(cut.roster[0].object == 4);
            CHECK(cut.roster[1].object == 5);
            CHECK(cut.expected.committedTick == 3);
            CHECK(cut.expected.physicsCheckpoint == ComputeSha256(cut.physics->Bytes()));
            const auto decoded = Take(Character::CharacterStateCodecV1::Decode(cut.bytes, cut.expected, cut.roster));
            REQUIRE(decoded.controllers.front().ground);
            REQUIRE(decoded.controllers.front().ground->platform);
            CHECK(decoded.controllers.front().movementSequence == 3);
            CHECK_FALSE(decoded.controllers.back().ground);
            VerifyRollback(*runtime, cut);
            CHECK(pair.character.PublishedTick().completedTick == cut.expected.committedTick);
            CHECK(pair.physics.PublishedTick().completedTick == cut.expected.committedTick);
            VerifyResume(*runtime, cut);
            ++provenance.sceneIncarnation;
            REQUIRE(capture->CaptureJoined(provenance, profile).HasError());
        }

    }  // namespace
}  // namespace Horo::Physics::StateTest
