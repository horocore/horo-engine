#include "editor/document/EditorViewportPicking.h"

#include <array>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("Viewport picking borrows draw identities and visibility flags", "[editor][viewport][picking]") {
    using namespace Horo;
    using namespace Horo::Editor;

    const Render::RenderMeshSourceHandle handle{Render::MeshResourceId{1}, 1};
    const std::array vertices{
        Render::MeshVertex{.position = {-0.5F, -0.5F, 0.0F}},
        Render::MeshVertex{.position = {0.5F, -0.5F, 0.0F}},
        Render::MeshVertex{.position = {0.0F, 0.5F, 0.0F}},
    };
    const std::array indices{0U, 1U, 2U};
    const Math::Aabb bounds{{-0.5F, -0.5F, -0.5F}, {0.5F, 0.5F, 0.5F}};
    const std::array resources{EditorViewportMeshResourceView{handle, vertices, indices, bounds}};
    const std::array instances{
        EditorViewportInstance{.mesh = handle, .localToWorld = Math::TranslationMatrix({0.0F, 0.0F, -2.0F}), .localBounds = bounds},
        EditorViewportInstance{.mesh = handle, .localBounds = bounds},
    };
    std::array objects{SceneSource::SceneObjectId{10}, SceneSource::SceneObjectId{20}};
    const std::array<std::uint8_t, 2> onlyFarInstance{1, 0};
    EditorViewportPickingView view{
        .scene = {.meshResources = resources, .instances = instances},
        .runtimeScene = Runtime::SceneRuntimeId{8},
        .objects = objects,
    };
    const EditorViewportPickQuery center{.normalizedX = 0.5F, .normalizedY = 0.5F};

    SECTION("Selects the nearest eligible instance") {
        const auto nearest = PickEditorViewportScene(view, center);
        REQUIRE(nearest.HasValue());
        CHECK(nearest.Value().runtimeScene == view.runtimeScene);
        CHECK(nearest.Value().object == objects[1]);

        view.pickable = onlyFarInstance;
        const auto eligible = PickEditorViewportScene(view, center);
        REQUIRE(eligible.HasValue());
        CHECK(eligible.Value().object == objects[0]);
    }

    SECTION("Rejects malformed parallel arrays") {
        view.objects = view.objects.first(1);
        const auto unmatched = PickEditorViewportScene(view, center);
        REQUIRE(unmatched.HasError());
        CHECK(unmatched.ErrorValue().code.Value() == "viewport_picking.invalid_scene");

        view.objects = objects;
        view.pickable = std::span{onlyFarInstance}.first(1);
        const auto malformed = PickEditorViewportScene(view, center);
        REQUIRE(malformed.HasError());
        CHECK(malformed.ErrorValue().code.Value() == "viewport_picking.invalid_scene");
    }

    SECTION("Rejects an invalid authored identity") {
        objects[0] = {};
        const auto invalid = PickEditorViewportScene(view, center);
        REQUIRE(invalid.HasError());
        CHECK(invalid.ErrorValue().code.Value() == "viewport_picking.invalid_identity");
    }
}
