#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"
#include "editor/document/EditorViewportSceneSnapshot.h"
#include "editor/screens/workspace/assets/PrefabDropGeometry.h"

#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <utility>
#include <vector>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;

    TEST_CASE("Prefab drop geometry composes nested transforms and clears every ghost resource", "[unit][editor][asset-drop]") {
        Runtime::SceneDefinitionBuilder builder{Runtime::SceneDefinitionId{8}, Runtime::SceneDefinitionRevision{1}};
        builder.Add({.object = Runtime::SceneObjectId{1},
                     .localTransform = {.translation = {2.0F, 0.0F, 0.0F}},
                     .primitiveMesh = Runtime::PrimitiveMeshDescriptor{}});
        builder.Add({.object = Runtime::SceneObjectId{2},
                     .parent = Runtime::SceneObjectId{1},
                     .localTransform = {.translation = {3.0F, 2.0F, 0.0F}, .scale = {2.0F, 2.0F, 2.0F}},
                     .primitiveMesh = Runtime::PrimitiveMeshDescriptor{}});
        auto definition = std::move(builder).Build();
        REQUIRE(definition.HasValue());
        EditorViewportSceneSnapshot retained;
        {
            Runtime::PrimitiveMeshCache meshes;
            auto geometry = PreparePrefabDropGeometry(definition.Value(), meshes);
            REQUIRE(geometry.HasValue());
            REQUIRE(geometry.Value().instances.size() == 2);
            CHECK(geometry.Value().bounds.minimum.x == 1.5F);
            CHECK(geometry.Value().bounds.maximum.x == 6.0F);
            CHECK(geometry.Value().bounds.maximum.y == 3.0F);
            EditorViewportSceneSnapshot scene;
            const Math::Transform placement{.translation = {10.0F, 0.0F, 4.0F}};
            REQUIRE(ApplyPrefabDropPreview(scene, geometry.Value(), placement).HasValue());
            REQUIRE(scene.instances.size() == 2);
            CHECK(scene.instances.back().localToWorld.At(0, 3) == 15.0F);
            CHECK(scene.instancePickable == std::vector<std::uint8_t>{0U, 0U});
            retained = scene;
            REQUIRE(ClearAssetViewportPlacementPreview(scene));
            CHECK(scene.meshLeases.empty());
            CHECK(scene.instances.empty());
            CHECK(scene.meshResources.empty());
            CHECK_FALSE(ClearAssetViewportPlacementPreview(scene));
        }
        // The cache, prepared geometry and original preview have retired; the copied snapshot pins every resource it borrows.
        REQUIRE_FALSE(retained.meshLeases.empty());
        CHECK(retained.meshLeases.front().Data().IsValid());
        CHECK(retained.View().IsValid());
    }

    TEST_CASE("Prefab ghosts apply rotated nonuniform parent and placement transforms in world order", "[unit][editor][asset-drop]") {
        const auto quarterTurn = Math::Quaternion::FromAxisAngle({0.0F, 0.0F, 1.0F}, 1.5707963267948966F);
        Runtime::SceneDefinitionBuilder builder{Runtime::SceneDefinitionId{9}, Runtime::SceneDefinitionRevision{1}};
        builder.Add({.object = Runtime::SceneObjectId{1},
                     .localTransform = {.translation = {2.0F, 0.0F, 0.0F}, .rotation = quarterTurn, .scale = {2.0F, 3.0F, 1.0F}},
                     .primitiveMesh = Runtime::PrimitiveMeshDescriptor{}});
        builder.Add({.object = Runtime::SceneObjectId{2},
                     .parent = Runtime::SceneObjectId{1},
                     .localTransform = {.translation = {3.0F, 2.0F, 0.0F}, .scale = {2.0F, 1.0F, 1.0F}},
                     .primitiveMesh = Runtime::PrimitiveMeshDescriptor{}});
        auto definition = std::move(builder).Build();
        REQUIRE(definition.HasValue());
        Runtime::PrimitiveMeshCache meshes;
        auto geometry = PreparePrefabDropGeometry(definition.Value(), meshes);
        REQUIRE(geometry.HasValue());
        REQUIRE(geometry.Value().instances.size() == 2);
        const auto localPoint = Math::TransformAffinePoint(geometry.Value().instances.back().localToWorld, {1.0F, 1.0F, 0.0F});
        CHECK(std::fabs(localPoint.x + 7.0F) < 0.0001F);
        CHECK(std::fabs(localPoint.y - 10.0F) < 0.0001F);
        CHECK(std::fabs(geometry.Value().bounds.minimum.x + 5.5F) < 0.0001F);
        CHECK(std::fabs(geometry.Value().bounds.maximum.y - 8.0F) < 0.0001F);
        EditorViewportSceneSnapshot scene;
        const Math::Transform placement{.translation = {10.0F, 1.0F, 4.0F}, .rotation = quarterTurn, .scale = {1.0F, 2.0F, 1.0F}};
        REQUIRE(ApplyPrefabDropPreview(scene, geometry.Value(), placement).HasValue());
        REQUIRE(scene.instances.size() == 2);
        const auto worldPoint = Math::TransformAffinePoint(scene.instances.back().localToWorld, {1.0F, 1.0F, 0.0F});
        // Independent expected coordinates detect reversing either parent/local or placement/world composition.
        CHECK(std::fabs(worldPoint.x + 10.0F) < 0.0001F);
        CHECK(std::fabs(worldPoint.y + 6.0F) < 0.0001F);
        CHECK(std::fabs(worldPoint.z - 4.0F) < 0.0001F);
    }
}  // namespace
