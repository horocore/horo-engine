#include "Horo/Runtime/Scene/CharacterSceneComponents.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/screens/workspace/panels/inspector/edits/InspectorEditSession.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <variant>

namespace Horo::Editor {
    namespace {
        SceneObject CharacterObject(std::uint64_t id = 1) {
            SceneObject result{.id = {id}, .name = "Character"};
            result.components.characterController = Runtime::CharacterControllerComponent{.id = {7}};
            return result;
        }
    }  // namespace

    TEST_CASE("Inspector Character edits preserve invalid binding text without emitting partial commands",
              "[editor][inspector][character]") {
        InspectorEditSession session;
        const auto object = CharacterObject();
        static_cast<void>(session.BeginObject(object, DocumentRevision{1}));
        REQUIRE(session.IsCharacterValid());
        session.Draft().characterController->movement.maximumStepHeightMeters = 0.6F;
        session.Draft().characterBindings.text[8] = "8bad";
        const auto rejected = session.ApplyCharacterEdit({.changed = true, .committed = true}, object, true);
        CHECK(std::holds_alternative<std::monostate>(rejected));
        CHECK_FALSE(session.IsCharacterValid());
        CHECK(session.Draft().characterBindings.text[8] == "8bad");
        CHECK(object.components.characterController->movement.maximumStepHeightMeters == 0.3F);
        session.Draft().characterBindings.text[8] = "8";
        const auto action = session.ApplyCharacterEdit({.changed = true, .committed = true}, object, true);
        const auto *changed = std::get_if<InspectorActions::UpdateCharacter>(&action);
        REQUIRE(changed != nullptr);
        CHECK(changed->object == object.id);
        const auto accepted = changed->value;
        REQUIRE(accepted);
        static_cast<void>(session.BeginObject(object, DocumentRevision{2}));
        CHECK(session.Draft().characterController == object.components.characterController);
        CHECK_FALSE(accepted->enabled);
        CHECK(accepted->movement.maximumContacts == 8);
        CHECK(accepted->movement.maximumStepHeightMeters == 0.6F);
        CHECK(accepted->id == object.components.characterController->id);
    }

    TEST_CASE("Inspector Character cancel and revision changes revoke incomplete enabled drafts", "[editor][inspector][character]") {
        InspectorEditSession session;
        auto object = CharacterObject();
        static_cast<void>(session.BeginObject(object, DocumentRevision{1}));
        session.Draft().characterController->enabled = true;
        CHECK(std::holds_alternative<std::monostate>(session.ApplyCharacterEdit({.changed = true, .committed = true}, object, true)));
        CHECK_FALSE(session.IsCharacterValid());
        CHECK(std::holds_alternative<std::monostate>(session.ApplyCharacterEdit({.cancelRequested = true}, object, true)));
        CHECK(session.Draft().characterController == object.components.characterController);
        REQUIRE(session.IsCharacterValid());
        session.Draft().characterBindings.text[0] = "unfinished-profile";
        static_cast<void>(session.ApplyCharacterEdit({.changed = true}, object, true));
        REQUIRE_FALSE(session.IsCharacterValid());
        object.components.characterController->movement.maximumContacts = 4;
        static_cast<void>(session.BeginObject(object, DocumentRevision{2}));
        CHECK(session.Draft().characterBindings.text[0].empty());
        CHECK(session.Draft().characterBindings.text[8] == "4");
        CHECK(session.IsCharacterValid());
    }

    TEST_CASE("Inspector Character commits cannot restore a retired component on the same object",
              "[editor][inspector][character][identity]") {
        InspectorEditSession session;
        auto object = CharacterObject();
        static_cast<void>(session.BeginObject(object, DocumentRevision{1}));
        session.Draft().characterController->movement.jumpSpeedMetersPerSecond = 9;
        session.Draft().characterBindings.text[8] = "8";

        SECTION("A replacement component rejects a late commit and refreshes its typed draft") {
            object.components.characterController->id = {11};
            object.components.characterController->movement.maximumContacts = 4;
            const auto stale = session.ApplyCharacterEdit({.changed = true, .committed = true}, object, true);
            CHECK(std::holds_alternative<std::monostate>(stale));
            REQUIRE(session.Draft().characterController == object.components.characterController);
            CHECK(session.Draft().characterBindings.text[8] == "4");
            CHECK(session.IsCharacterValid());

            session.Draft().characterBindings.text[8] = "6";
            const auto accepted = session.ApplyCharacterEdit({.changed = true, .committed = true}, object, true);
            const auto *changed = std::get_if<InspectorActions::UpdateCharacter>(&accepted);
            REQUIRE(changed != nullptr);
            REQUIRE(changed->value);
            CHECK(changed->value->id == object.components.characterController->id);
            CHECK(changed->value->movement.maximumContacts == 6);
            CHECK(object.components.characterController->movement.maximumContacts == 4);
        }
        SECTION("Cancellation after removal clears retired bindings even while commands are disabled") {
            object.components.characterController.reset();
            const auto cancelled = session.ApplyCharacterEdit({.cancelRequested = true}, object, false);
            CHECK(std::holds_alternative<std::monostate>(cancelled));
            CHECK_FALSE(session.Draft().characterController.has_value());
            CHECK(session.Draft().characterBindings.text[8].empty());
            CHECK_FALSE(session.IsCharacterValid());
        }
    }

    TEST_CASE("Character surface choices use exact project identities and preserve missing references until explicit repair",
              "[editor][inspector][character][surface]") {
        const auto first = Physics::SurfaceMaterialId::Parse("12345678-1234-4234-8234-123456789abc").Value();
        const auto second = Physics::SurfaceMaterialId::Parse("22345678-1234-4234-8234-123456789abc").Value();
        const auto catalog = Physics::SurfaceCatalogSnapshot::Create({"project", 1, {{first, "Stone"}, {second, "Stone"}}}).Value();
        const auto reduced = Physics::SurfaceCatalogSnapshot::Create({"project", 2, {{second, "Stone"}}}).Value();
        InspectorEditSession session;
        auto object = CharacterObject();
        object.components.characterController->collision.defaultSurface = first;
        static_cast<void>(session.BeginObject(object, DocumentRevision{1}));
        auto &surface = session.Draft().characterController->collision.defaultSurface;
        const InspectorCharacterEdit commit{.changed = true, .committed = true};

        SECTION("A deleted binding can be repaired even when display names coincide") {
            CHECK(std::holds_alternative<std::monostate>(session.ApplyCharacterEdit({}, object, true, &reduced)));
            CHECK(surface == first);
            surface = second;
            const auto action = session.ApplyCharacterEdit(commit, object, true, &reduced);
            const auto *edited = std::get_if<InspectorActions::UpdateCharacter>(&action);
            REQUIRE(edited != nullptr);
            CHECK(edited->value->collision.defaultSurface == second);
            CHECK(edited->value->id == object.components.characterController->id);
            surface.reset();
            CHECK(edited->value->collision.defaultSurface == second);
        }
        SECTION("Missing catalog permits explicit inheritance without inventing a replacement") {
            surface.reset();
            const auto action = session.ApplyCharacterEdit(commit, object, true, nullptr);
            const auto *edited = std::get_if<InspectorActions::UpdateCharacter>(&action);
            REQUIRE(edited != nullptr);
            CHECK_FALSE(edited->value->collision.defaultSurface.has_value());
        }
        SECTION("Catalog loss between selection and commit blocks stale edits and cancellation restores the source") {
            surface = second;
            CHECK(std::holds_alternative<std::monostate>(session.ApplyCharacterEdit({.changed = true}, object, true, &catalog)));
            REQUIRE(session.IsCharacterValid());
            CHECK(std::holds_alternative<std::monostate>(session.ApplyCharacterEdit(commit, object, true, nullptr)));
            CHECK_FALSE(session.IsCharacterValid());
            const auto deleted = Physics::SurfaceCatalogSnapshot::Create({"project", 3, {{first, "Stone"}}}).Value();
            CHECK(std::holds_alternative<std::monostate>(session.ApplyCharacterEdit(commit, object, true, &deleted)));
            CHECK_FALSE(session.IsCharacterValid());
            CHECK(std::holds_alternative<std::monostate>(session.ApplyCharacterEdit({.cancelRequested = true}, object, false, &deleted)));
            CHECK(session.Draft().characterController->collision.defaultSurface == first);
            CHECK(session.IsCharacterValid());
        }
        CHECK(object.components.characterController->collision.defaultSurface == first);
    }

    TEST_CASE("Character edits cannot cross document openings that reuse every local identity", "[editor][inspector][character][opening]") {
        InspectorEditSession session;
        std::array objects{CharacterObject()};
        const std::array selection{objects.front().id};
        const auto owner = Assets::AssetId::Parse("12345678-1234-4234-8234-123456789abc").Value();
        const auto begin = [&](const SceneTransactionSession &opening) {
            static_cast<void>(session.BeginSelection(objects, selection, selection.front(), DocumentRevision{1}, opening));
        };
        begin({owner, 7});
        session.Draft().characterBindings.text[8] = "8";
        session.Draft().characterController->movement.jumpSpeedMetersPerSecond = 9;
        begin({owner, 7});
        REQUIRE(session.Draft().characterBindings.text[8] == "8");
        REQUIRE(session.Draft().characterController->movement.jumpSpeedMetersPerSecond == 9);

        objects.front().components.characterController->movement.maximumContacts = 4;
        SECTION("Replacing a Scene advances the epoch") {
            begin({owner, 8});
        }
        SECTION("Another document can have the same epoch") {
            begin({Assets::AssetId::Parse("22345678-1234-4234-8234-123456789abc").Value(), 7});
        }
        CHECK(session.Draft().characterBindings.text[8] == "4");
        CHECK(session.Draft().characterController == objects.front().components.characterController);
        CHECK(std::holds_alternative<std::monostate>(session.ApplyCharacterEdit({.committed = true}, objects.front(), true)));
        session.Draft().characterBindings.text[8] = "6";
        const auto edit = session.ApplyCharacterEdit({.changed = true, .committed = true}, objects.front(), true);
        const auto *changed = std::get_if<InspectorActions::UpdateCharacter>(&edit);
        REQUIRE(changed != nullptr);
        CHECK(changed->value->movement.maximumContacts == 6);
        CHECK(changed->value->movement.jumpSpeedMetersPerSecond ==
              objects.front().components.characterController->movement.jumpSpeedMetersPerSecond);
    }

    TEST_CASE("Partially resolved or mismatched selections never become a single editable Character",
              "[editor][inspector][character][opening]") {
        InspectorEditSession session;
        const std::array objects{CharacterObject()};
        const auto &object = objects.front();
        const SceneSource::SceneObjectId absent{999};
        const std::array single{object.id};
        const std::array mixed{object.id, absent};
        static_cast<void>(session.BeginObject(object, DocumentRevision{1}));
        session.Draft().characterBindings.text[8] = "5";
        SECTION("A cached single selection has disappeared") {
            static_cast<void>(session.BeginSelection({}, single, object.id, DocumentRevision{1}));
        }
        SECTION("A second selected object has disappeared") {
            static_cast<void>(session.BeginSelection(objects, mixed, object.id, DocumentRevision{1}));
        }
        SECTION("The supplied primary is outside the selection") {
            static_cast<void>(session.BeginSelection(objects, single, absent, DocumentRevision{1}));
        }
        CHECK_FALSE(session.IsCharacterValid());
        CHECK_FALSE(session.Draft().characterController.has_value());
        const auto late = session.ApplyCharacterEdit({.committed = true}, object, true);
        CHECK(std::holds_alternative<std::monostate>(late));
        CHECK_FALSE(session.Draft().characterController.has_value());
        static_cast<void>(session.BeginSelection(objects, single, object.id, DocumentRevision{1}));
        REQUIRE(session.IsCharacterValid());
        CHECK(session.Draft().characterController == object.components.characterController);
        CHECK(session.Draft().characterBindings.text[8] == "16");
    }

    TEST_CASE("Inspector Character bindings require complete pairs and single editable selection", "[editor][inspector][character]") {
        InspectorEditSession session;
        const auto first = CharacterObject();
        const auto second = CharacterObject(2);
        static_cast<void>(session.BeginObject(first, DocumentRevision{1}));
        session.Draft().characterBindings.text[6] = "42";
        CHECK(std::holds_alternative<std::monostate>(session.ApplyCharacterEdit({.changed = true, .committed = true}, first, true)));
        CHECK_FALSE(session.Draft().characterController->collision.excludedBody.has_value());
        static_cast<void>(session.ApplyCharacterEdit({.cancelRequested = true}, first, true));
        session.Draft().characterController->movement.jumpSpeedMetersPerSecond = 9;
        CHECK(std::holds_alternative<std::monostate>(session.ApplyCharacterEdit({.changed = true, .committed = true}, first, false)));
        const std::array objects{first, second};
        const std::array selected{first.id, second.id};
        static_cast<void>(session.BeginSelection(objects, selected, first.id, DocumentRevision{2}));
        CHECK_FALSE(session.Draft().characterController.has_value());
        CHECK_FALSE(session.IsCharacterValid());
        CHECK(std::holds_alternative<std::monostate>(session.ApplyCharacterEdit({.committed = true}, first, true)));
    }
}  // namespace Horo::Editor
