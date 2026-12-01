#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"
#include "editor/core/document/SceneDocumentSnapshot.h"
#include "editor/document/RuntimeSceneConversion.h"

#include <catch2/catch_test_macros.hpp>

namespace Horo::Editor {
    class SceneDocument;
    class EditorHistory;
}  // namespace Horo::Editor

namespace {
    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    static_assert(!CompleteType<Horo::Editor::SceneDocument>);
    static_assert(!CompleteType<Horo::Editor::EditorHistory>);
}  // namespace

TEST_CASE("A detached Scene snapshot projects its committed state through typed runtime conversion", "[unit][editor][scene][headless]") {
    using namespace Horo;

    const Runtime::SceneDefinitionId sceneId{31};
    const Editor::SceneDocumentSnapshot authored{
        .revision = Editor::DocumentRevision{17},
        .state = Editor::DocumentStateId{8},
        .objects =
            {
                Editor::SceneObjectSnapshot{
                    .id = {2},
                    .name = "Parent",
                    .components = {.camera = Runtime::CameraComponent{.nearPlane = 0.25F}},
                },
                Editor::SceneObjectSnapshot{
                    .id = {5},
                    .parent = SceneSource::SceneObjectId{2},
                    .name = "Child",
                    .localTransform = {.translation = {1.0F, 2.0F, 3.0F}},
                    .components = {.camera = Runtime::CameraComponent{.enabled = false}},
                },
            },
    };

    const auto converted = Editor::ConvertSceneDocumentToRuntime(authored, sceneId);
    REQUIRE(converted.HasValue());
    const auto &definition = converted.Value();
    CHECK(definition.Id() == sceneId);
    CHECK(definition.Revision() == Runtime::SceneDefinitionRevision{authored.state.value});
    const auto entities = definition.Entities();
    REQUIRE(entities.size() == 2);
    CHECK(entities[0].object == Runtime::SceneObjectId{2});
    CHECK_FALSE(entities[0].parent);
    CHECK(entities[0].components.camera == authored.objects[0].components.camera);
    CHECK(entities[1].object == Runtime::SceneObjectId{5});
    CHECK(entities[1].parent == entities[0].object);
    CHECK(entities[1].localTransform.translation == authored.objects[1].localTransform.translation);
    CHECK_FALSE(entities[1].components.camera);
    REQUIRE(authored.objects[1].components.camera);
    CHECK_FALSE(authored.objects[1].components.camera->enabled);

    SECTION("a new document revision of the same state keeps the runtime revision") {
        auto replayed = authored;
        replayed.revision = Editor::DocumentRevision{18};
        const auto repeated = Editor::ConvertSceneDocumentToRuntime(replayed, sceneId);
        REQUIRE(repeated.HasValue());
        CHECK(repeated.Value().Revision() == definition.Revision());
    }

    SECTION("a missing authored parent preserves the typed diagnostic and the prior definition") {
        auto invalid = authored;
        invalid.objects[1].parent = SceneSource::SceneObjectId{99};
        const auto rejected = Editor::ConvertSceneDocumentToRuntime(invalid, sceneId);
        REQUIRE(rejected.HasError());
        CHECK(rejected.ErrorValue().code.Value() == "scene.hierarchy.parent_not_found");
        CHECK(definition.Entities()[1].parent == Runtime::SceneObjectId{2});
    }
}
