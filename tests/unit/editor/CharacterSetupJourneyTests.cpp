#include "../runtime/physics/PhysicsSceneActivationTestSupport.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Scene/CookedSceneDefinition.h"
#include "SceneDocumentPersistenceTestSupport.h"
#include "editor/document/RuntimeSceneConversion.h"

#include <fstream>
#include <iterator>

namespace Horo::Physics {
    namespace {
        /** @brief Exercise a real typed edit and the exact durable snapshot recovered after undo and redo. */
        Runtime::CharacterControllerComponent AuthorController(Editor::SceneDocument &document, Assets::AssetId material) {
            using namespace Editor;
            EditorHistory history;
            SceneDocumentCommandExecutor commands{document, history};
            const auto created = commands.Execute(CreateSceneObjectCommand{.name = "Walker"});
            REQUIRE(created.HasValue());
            const auto object = created.Value().object;
            REQUIRE(commands.Execute(AddSceneObjectComponentCommand{object, ComponentType::CharacterController}).HasValue());
            const auto original = document.Objects().front().components.characterController;
            REQUIRE(original);
            REQUIRE_FALSE(original->enabled);
            auto configured = *original;
            configured.enabled = true;
            configured.geometry.crouchedCapsule = Runtime::PhysicsCapsuleCollider{0.5F, 0.25F};
            configured.movement.maximumContacts = 8;
            configured.movement.inheritPlatformHeading = true;
            configured.collision.profile = Profile();
            configured.collision.queryChannel = Settings().simulation.schema->QueryChannels().front().id;
            configured.collision.defaultMaterial = Runtime::PhysicsColliderMaterialBinding{PhysicsMaterialSlotId::FromValue(1), material};
            REQUIRE(commands.Execute(SetSceneObjectCharacterCommand{object, configured}).HasValue());
            REQUIRE(commands.Undo().HasValue());
            CHECK(document.Objects().front().components.characterController == original);
            auto incomplete = configured;
            incomplete.collision.queryChannel.reset();
            const auto undone = document.State();
            REQUIRE(commands.Execute(SetSceneObjectCharacterCommand{object, incomplete}).HasError());
            CHECK(document.State() == undone);
            REQUIRE(commands.Redo().HasValue());
            CHECK(document.Objects().front().components.characterController == configured);
            return configured;
        }

        /** @brief Use the project file service and document load boundary before converting to cooked runtime data. */
        void SaveAndReopen(const Editor::PersistenceTestSupport::TemporaryProject &project, const Editor::SceneDocumentSnapshot &snapshot,
                           Editor::SceneDocument &reopened) {
            NativeDurableFileSystem files;
            Editor::ProjectMutationCoordinator mutations(files);
            const auto fingerprint = Editor::InspectProjectSceneFingerprint(project.Root(), project.ScenePath());
            REQUIRE(fingerprint.HasValue());
            const auto saved =
                Editor::SaveProjectScene(project.Root(), project.ScenePath(), snapshot, fingerprint.Value(), false, mutations, files);
            REQUIRE(saved.HasValue());
            REQUIRE(saved.Value().status == Editor::ProjectSceneSaveStatus::Saved);
            const auto loaded = Editor::LoadProjectDefaultScene(project.Root());
            REQUIRE(loaded.HasValue());
            REQUIRE(loaded.Value());
            const auto &scene = *loaded.Value();
            REQUIRE(reopened.LoadSaved(scene.objects, scene.prefabInstances, scene.childScenes).HasValue());
        }

        /** @brief Play and stop on the same definition without retaining any handle from the previous runtime. */
        void ExercisePlay(const Runtime::RuntimeSceneDefinition &definition, AssetSceneFixture &assets) {
            const auto scene = assets.Prepare(definition);
            PhysicsSceneActivationAuthority authority;
#if HORO_TEST_PHYSICS_NATIVE
            auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
            PhysicsSceneActivationParticipant participant{*runtime, authority, Settings()};
            Character::CharacterControllerHandle previous;
            for (int attempt = 0; attempt < 2; ++attempt) {
                auto prepared = participant.Prepare(definition, scene);
                if (prepared.HasError())
                    UNSCOPED_INFO(prepared.ErrorValue().message);
                REQUIRE(prepared.HasValue());
                auto *candidate = dynamic_cast<PhysicsSceneActivationCandidate *>(prepared.Value().get());
                REQUIRE(candidate);
                REQUIRE(candidate->ValidatePublication().HasValue());
                candidate->Publish();
                const auto bindings = candidate->CharacterBindings();
                REQUIRE(bindings.size() == 1);
                const auto &actor = definition.Entities().front();
                CHECK(bindings.front().object == actor.object);
                CHECK(bindings.front().component == actor.components.characterController->id);
                CHECK(bindings.front().handle.IsValid());
                CHECK(bindings.front().handle.world != previous.world);
                previous = bindings.front().handle;
                candidate->Shutdown();
                CHECK(candidate->CharacterBindings().empty());
            }
#else
            auto runtime = RequireRuntime();
            PhysicsSceneActivationParticipant participant{*runtime, authority, Settings()};
            Test::RequireError(participant.Prepare(definition, scene), PhysicsErrors::CapabilityUnavailable);
#endif
        }

        TEST_CASE("Character setup survives failed edits, disk reload, cook and repeated Play activation",
                  "[physics][character][authoring][journey]") {
            Editor::PersistenceTestSupport::TemporaryProject project;
            project.PrepareEmptyScene();
            AssetSceneFixture assets;
            Editor::SceneDocument document;
            const auto expected = AuthorController(document, assets.material);
            Editor::SceneDocument reopened;
            SaveAndReopen(project, document.Snapshot(), reopened);
            REQUIRE(reopened.Objects().size() == 1);
            REQUIRE(reopened.Objects().front().components.characterController == expected);
            const auto state = reopened.State();
            SECTION("Malformed saved movement cannot replace the last usable document") {
                std::ifstream input(project.ScenePath(), std::ios::binary);
                std::string source(std::istreambuf_iterator<char>{input}, {});
                input.close();
                const auto key = source.find("\"maximumContacts\"");
                REQUIRE(key != std::string::npos);
                const auto value = source.find_first_of("0123456789", key);
                REQUIRE(value != std::string::npos);
                REQUIRE(source[value] == '8');
                source[value] = '0';
                project.WriteScene(source);
                REQUIRE(Editor::LoadProjectDefaultScene(project.Root()).HasError());
            }
            SECTION("Cook and repeated activation preserve the durable configuration") {
                const auto converted = Editor::ConvertSceneDocumentToRuntime(reopened.Snapshot(), Runtime::SceneDefinitionId{19});
                REQUIRE(converted.HasValue());
                const auto bytes = SceneCook::EncodeCookedSceneDefinition(converted.Value());
                REQUIRE(bytes.HasValue());
                auto decoded = SceneCook::DecodeCookedSceneDefinition(bytes.Value(), {19}, converted.Value().Revision());
                REQUIRE(decoded.HasValue());
                REQUIRE(decoded.Value().Entities().front().components.characterController == expected);
                ExercisePlay(decoded.Value(), assets);
            }
            CHECK(reopened.State() == state);
            CHECK(reopened.Objects().front().components.characterController == expected);
        }
    }  // namespace
}  // namespace Horo::Physics
