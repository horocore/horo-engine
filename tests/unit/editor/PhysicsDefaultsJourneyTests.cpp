#include "../runtime/physics/PhysicsSceneActivationTestSupport.h"
#include "CollisionSettingsTestSupport.h"

#include <memory>
#include <string>

namespace Horo::Physics {
    namespace {
        namespace Collision = Tests::CollisionSettings;
        constexpr auto SafePoint = Runtime::RuntimePhase::CommitDeferredLifecycleChanges;

        /** @brief Reserve the scene fixture's profile identity outside the layer namespace. */
        Application::ProjectCollisionSettingsInput InitialProject() {
            auto input = Collision::Input();
            const auto layer = Collision::IdOf<CollisionLayerId>(5);
            input.layers.front().id = layer;
            input.schema.layers.front().id = layer;
            input.schema.pairs.front() = {layer, layer, SimulationPairResponse::Block};
            for (auto &profile : input.schema.profiles)
                profile.layer = layer;
            return input;
        }

        /** @brief Add the profile required by the authored body and select it as the project default. */
        Application::ProjectCollisionSettingsInput WithBodyProfile(const Application::ProjectCollisionSettings &before) {
            auto input = before.Input();
            auto profile = input.schema.profiles.front();
            profile.id = Profile();
            input.schema.profiles.push_back(profile);
            input.profiles.push_back({profile.id, "Body", {}});
            input.schema.defaultProfile = profile.id;
            return input;
        }

        /** @brief One fresh play session starts with its own first collision generation. */
        PhysicsSceneActivationSettings PlaySettings(const Application::ProjectCollisionSettings &document) {
            auto settings = Settings();
            const auto capture = document.Capture(1);
            REQUIRE(capture.HasValue());
            settings.simulation = capture.Value();
            return settings;
        }

        /** @brief Check the project review fence while the first world is published. */
        void CheckRunningPlay(Editor::CollisionProjectSettingsSession &session, PhysicsPlayWorldSession &play,
                              const Application::ProjectCollisionSettings &before) {
            const auto world = play.WorldIdentity();
            REQUIRE(world.IsValid());
            REQUIRE(session
                        .ObserveActivation({.revision = 2,
                                            .state = Editor::CollisionActivationState::Active,
                                            .playRunning = true,
                                            .projectId = before.Input().projectId,
                                            .documentRevision = before.Input().revision,
                                            .generation = 1,
                                            .fingerprint = before.Schema()->SemanticFingerprint()})
                        .HasValue());
            const auto blocked = session.Preview(WithBodyProfile(before));
            if (blocked.HasError())
                UNSCOPED_INFO(blocked.ErrorValue().message);
            REQUIRE(blocked.HasValue());
            REQUIRE_FALSE(blocked.Value().CanCommit());
            CHECK(session.Commit(blocked.Value()).HasError());
            CHECK_FALSE(session.IsDirty());
            CHECK(play.WorldIdentity() == world);
            REQUIRE(play.Stop(SafePoint).HasValue());
            REQUIRE(session.ObserveActivation({.revision = 3, .state = Editor::CollisionActivationState::Inactive}).HasValue());
        }

        /** @brief Preserve redo through a failed default-profile edit, then reopen the actual saved project. */
        std::shared_ptr<const Application::ProjectCollisionSettings> SaveAndReopen(Collision::Project &project,
                                                                                   Editor::CollisionProjectSettingsSession &session,
                                                                                   const Application::ProjectCollisionSettings &before) {
            Collision::Commit(session, WithBodyProfile(before));
            REQUIRE(session.Replay(false).HasValue());
            CHECK(session.Snapshot().Value()->Schema()->DefaultProfile() == before.Schema()->DefaultProfile());
            auto invalid = before.Input();
            invalid.schema.defaultProfile = Profile();
            REQUIRE(session.Preview(invalid).HasError());
            REQUIRE(session.Replay(true).HasValue());
            const auto edited = session.Snapshot().Value();
            REQUIRE(edited->Schema()->DefaultProfile() == Profile());
            const auto saved = session.Save();
            REQUIRE(saved.HasValue());
            REQUIRE_FALSE(saved.Value().durabilityError);
            session.Close();
            auto reopened = project.Open();
            const auto durable = reopened->Snapshot().Value();
            CHECK(durable->Input().revision == before.Input().revision + 1);
            CHECK(durable->Schema()->DefaultProfile() == Profile());
            CHECK(durable->Schema()->SemanticFingerprint() == edited->Schema()->SemanticFingerprint());
            CHECK(durable->Schema()->SemanticFingerprint() != before.Schema()->SemanticFingerprint());
            reopened->Close();
            return durable;
        }

#if HORO_TEST_PHYSICS_NATIVE
        TEST_CASE("Empty solver scenes require a current project collision capture before publication",
                  "[physics][authoring][journey][collision][empty-project]") {
            Collision::Project project;
            auto session = project.Open();
            const auto document = session->Snapshot().Value();
            auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
            PhysicsSceneActivationAuthority authority;
            const auto definition = Definition();
            auto scene = RequireScene(definition);
            auto settings = PlaySettings(*document);
            PhysicsSceneActivationParticipant original{*runtime, authority, settings};
            auto pending = original.Prepare(definition, scene->View());
            REQUIRE(pending.HasValue());
            REQUIRE(pending.Value()->ValidatePublication().HasValue());
            REQUIRE(authority.AdvanceCollisionFilterGeneration().HasValue());
            Test::RequireError(pending.Value()->ValidatePublication(), PhysicsErrors::QuerySnapshotStale);
            pending.Value()->Shutdown();
            const auto current = authority.Capture();
            const auto capture = document->Capture(current.collisionFilterGeneration);
            REQUIRE(capture.HasValue());
            settings.simulation = capture.Value();
            Test::RequireError(original.Prepare(definition, scene->View()), PhysicsErrors::QuerySnapshotStale);
            PhysicsSceneActivationParticipant refreshed{*runtime, authority, settings};
            auto retry = refreshed.Prepare(definition, scene->View());
            REQUIRE(retry.HasValue());
            REQUIRE(retry.Value()->ValidatePublication().HasValue());
            retry.Value()->Publish();
            retry.Value()->Shutdown();
            CHECK(authority.Capture() == current);
            CHECK_FALSE(session->IsDirty());
        }
#endif

        TEST_CASE("Saved collision defaults reach a new Play session without replacing the old capture",
                  "[physics][authoring][journey][collision]") {
            Collision::Project project{InitialProject()};
            auto session = project.Open();
            const auto before = session->Snapshot().Value();
            REQUIRE(before->Schema()->ResolveProfile(Profile()).HasError());
#if HORO_TEST_PHYSICS_NATIVE
            auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
#else
            auto runtime = RequireRuntime();
#endif
            const auto empty = Definition();
            auto scene = RequireScene(empty);
            PhysicsPlayWorldSession original{*runtime, PlaySettings(*before)};
            REQUIRE(original.Prepare(empty, scene->View()).HasValue());
            REQUIRE(original.Commit(SafePoint, scene->View()).HasValue());
            CheckRunningPlay(*session, original, *before);
            const auto saved = SaveAndReopen(project, *session, *before);
            AssetSceneFixture assets;
            const auto body = PhysicsDefinition(assets.material, assets.materialType, 1, false);
            const auto view = assets.Prepare(body);
            const auto rejected = original.Prepare(body, view);
            CHECK_FALSE(original.HasPendingCandidate());
            CHECK_FALSE(original.IsActive());
            PhysicsPlayWorldSession refreshed{*runtime, PlaySettings(*saved)};
#if HORO_TEST_PHYSICS_NATIVE
            Test::RequireError(rejected, PhysicsErrors::DescriptorInvalid);
            CHECK(rejected.ErrorValue().message.find("object 1 component 10") != std::string::npos);
            REQUIRE(refreshed.Prepare(body, view).HasValue());
            REQUIRE(refreshed.Commit(SafePoint, view).HasValue());
            const auto handle = refreshed.ResolveBody({1}, {100});
            REQUIRE(handle.HasValue());
            CHECK(refreshed.ValidateBody(handle.Value()).HasValue());
            REQUIRE(refreshed.Stop(SafePoint).HasValue());
            CHECK(refreshed.ValidateBody(handle.Value()).HasError());
#else
            Test::RequireError(rejected, PhysicsErrors::CapabilityUnavailable);
            Test::RequireError(refreshed.Prepare(body, view), PhysicsErrors::CapabilityUnavailable);
            CHECK_FALSE(refreshed.HasPendingCandidate());
#endif
            CHECK(before->Schema()->ResolveProfile(Profile()).HasError());
            CHECK(project.store.Load().Value().settings->Schema()->SemanticFingerprint() == saved->Schema()->SemanticFingerprint());
        }
    }  // namespace
}  // namespace Horo::Physics
