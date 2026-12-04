#include "editor/screens/workspace/assets/AssetSceneDrop.h"

#include <catch2/catch_test_macros.hpp>
#include <string>
#include <type_traits>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;

    static_assert(std::is_trivially_copyable_v<AssetSceneDragPayload>);

    TEST_CASE("Asset scene drag decoder retains its fence and rejects malformed bytes", "[unit][editor][asset-drop]") {
        constexpr auto assetId = "00112233-4455-6677-8899-aabbccddeeff";
        const auto id = Assets::AssetId::Parse(assetId).Value();
        auto payload = MakeAssetSceneDragPayload(assetId, "core.mesh", "/tmp/cube.mesh", true);
        payload.fence = {.session = id, .revision = DocumentRevision{12}, .replacementEpoch = 5};
        const auto decoded = DecodeAssetSceneDragPayload(&payload, sizeof(payload));
        REQUIRE(decoded);
        CHECK(decoded->fence == payload.fence);
        CHECK(decoded->assetId == payload.assetId);
        CHECK(decoded->absolutePath == payload.absolutePath);
        CHECK(EvaluateAssetSceneDrop(*decoded).canInstantiate);
        CHECK_FALSE(DecodeAssetSceneDragPayload(nullptr, sizeof(payload)));
        CHECK_FALSE(DecodeAssetSceneDragPayload(&payload, sizeof(payload) - 1));
        payload.assetType.back() = 'x';
        CHECK_FALSE(DecodeAssetSceneDragPayload(&payload, sizeof(payload)));
    }

    TEST_CASE("Asset scene drop policy accepts registered core meshes and prefabs", "[unit][editor][asset-drop]") {
        const std::string id = "00112233-4455-6677-8899-aabbccddeeff";
        const AssetSceneDragPayload mesh = MakeAssetSceneDragPayload(id, "core.mesh", "/tmp/cube.mesh", true);
        CHECK(EvaluateAssetSceneDrop(mesh).canInstantiate);
        CHECK(EvaluateAssetSceneDrop(MakeAssetSceneDragPayload(id, "core.prefab", "/tmp/cube.prefab", true)).canInstantiate);
        CHECK_FALSE(EvaluateAssetSceneDrop(MakeAssetSceneDragPayload(id, "core.prefab", std::string(1200, 'x'), true)).canInstantiate);

        const AssetSceneDragPayload texture = MakeAssetSceneDragPayload(id, "core.texture", "/tmp/cube.png", true);
        CHECK_FALSE(EvaluateAssetSceneDrop(texture).canInstantiate);
        CHECK(EvaluateAssetSceneDrop(texture).rejection == AssetSceneDropRejection::UnsupportedType);

        const AssetSceneDragPayload unregistered = MakeAssetSceneDragPayload({}, "core.mesh", "/tmp/cube.mesh", false);
        CHECK_FALSE(EvaluateAssetSceneDrop(unregistered).canInstantiate);
        CHECK(EvaluateAssetSceneDrop(unregistered).rejection == AssetSceneDropRejection::Unregistered);

        AssetSceneDragPayload malformed = mesh;
        malformed.assetType.fill('x');
        CHECK(EvaluateAssetSceneDrop(malformed).rejection == AssetSceneDropRejection::InvalidPayload);
    }

    TEST_CASE("Hierarchy asset drop resolves row center as child and edges as siblings", "[unit][editor][asset-drop]") {
        const SceneSource::SceneObjectId hovered{7};
        const SceneSource::SceneObjectId parent{3};

        const HierarchyAssetDropPlacement before = ResolveHierarchyAssetDropPlacement(0.1F, hovered, parent);
        CHECK(before.zone == HierarchyAssetDropZone::BeforeSibling);
        CHECK(before.target == AssetSceneDropTarget::HierarchySibling);
        CHECK(before.parent == parent);

        const HierarchyAssetDropPlacement child = ResolveHierarchyAssetDropPlacement(0.5F, hovered, parent);
        CHECK(child.zone == HierarchyAssetDropZone::Child);
        CHECK(child.target == AssetSceneDropTarget::HierarchyChild);
        CHECK(child.parent == hovered);

        const HierarchyAssetDropPlacement rootSibling = ResolveHierarchyAssetDropPlacement(0.9F, hovered, std::nullopt);
        CHECK(rootSibling.zone == HierarchyAssetDropZone::AfterSibling);
        CHECK(rootSibling.target == AssetSceneDropTarget::HierarchySibling);
        CHECK_FALSE(rootSibling.parent.has_value());
    }
}  // namespace
