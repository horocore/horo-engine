#include "editor/document/EditorViewportSceneSnapshot.h"
#include "editor/screens/workspace/assets/AssetViewportPlacement.h"

#include <catch2/catch_test_macros.hpp>
#include <utility>
#include <vector>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;

    TEST_CASE("Viewport Scene State Advances Its Mesh Resource Generation Only For Resource Changes", "[unit][editor]") {
        EditorViewportSceneState state;
        REQUIRE((state.MeshResourceGeneration() == 0));

        state.Replace({});
        REQUIRE((state.MeshResourceGeneration() == 0));

        EditorViewportSceneSnapshot cameraOnlySnapshot;
        cameraOnlySnapshot.camera.position = {1.0F, 2.0F, 3.0F};
        state.Replace(std::move(cameraOnlySnapshot));
        REQUIRE((state.MeshResourceGeneration() == 0));

        EditorViewportSceneSnapshot meshSnapshot;
        meshSnapshot.meshResources.push_back({.handle = Horo::Render::RenderMeshSourceHandle{Horo::Render::MeshResourceId{1}, 1},
                                              .vertices = {},
                                              .indices = {},
                                              .localBounds = {}});
        state.Replace(meshSnapshot);
        REQUIRE((state.MeshResourceGeneration() == 1));

        meshSnapshot.camera.position = {4.0F, 5.0F, 6.0F};
        state.Replace(meshSnapshot);
        REQUIRE((state.MeshResourceGeneration() == 1));

        meshSnapshot.meshResources.front().handle.generation = 2;
        state.Replace(std::move(meshSnapshot));
        REQUIRE((state.MeshResourceGeneration() == 2));

        state.Clear();
        REQUIRE((state.MeshResourceGeneration() == 3));

        state.Clear();
        REQUIRE((state.MeshResourceGeneration() == 3));
    }

    TEST_CASE("Asset placement preview is transient tinted and non-pickable", "[unit][editor][asset-drop]") {
        Render::MeshData mesh;
        mesh.vertices = {
            {{-0.5F, 0.0F, 0.0F}, {0.0F, 0.0F, 1.0F}, {}},
            {{0.5F, 0.0F, 0.0F}, {0.0F, 0.0F, 1.0F}, {}},
            {{0.0F, 1.0F, 0.0F}, {0.0F, 0.0F, 1.0F}, {}},
        };
        mesh.indices = {0, 1, 2};
        mesh.localBounds = {{-0.5F, 0.0F, 0.0F}, {0.5F, 1.0F, 0.0F}};
        const EditorAssetMeshView meshView{.handle = {{91}, 1}, .mesh = &mesh};
        EditorViewportSceneSnapshot scene;

        REQUIRE(
            (ApplyAssetViewportPlacementPreview(scene, meshView, AssetViewportPlacement{.worldPosition = {2.0F, 3.0F, 4.0F}}).HasValue()));
        REQUIRE((scene.meshResources.size() == 1));
        REQUIRE((scene.instances.size() == 1));
        CHECK(scene.instances.front().presentation.tintStrength > 0.0F);
        CHECK(scene.instancePickable == std::vector<std::uint8_t>{0U});
        CHECK(scene.View().motion.objects.empty());
        CHECK(Math::TransformPoint(scene.instances.front().localToWorld, {}) == Math::Vec3{2.0F, 3.0F, 4.0F});

        const auto retained = scene;
        REQUIRE(ClearAssetViewportPlacementPreview(scene));
        CHECK(scene.meshLeases.empty());
        // Imported mesh storage is borrowed from meshView; primitive-cache leases are not its owner.
        CHECK(retained.meshLeases.empty());
        CHECK(retained.View().IsValid());
        CHECK(scene.instances.empty());
        CHECK(scene.instanceObjects.empty());
        CHECK(scene.instancePickable.empty());
        CHECK(scene.meshResources.empty());
        CHECK_FALSE(ClearAssetViewportPlacementPreview(scene));
    }
}  // namespace
