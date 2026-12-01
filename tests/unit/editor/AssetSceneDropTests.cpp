#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "editor/core/document/SceneDocument.h"
#include "editor/document/EditorViewportSceneExtractor.h"
#include "editor/document/RuntimeSceneConversion.h"
#include "editor/screens/workspace/assets/AssetViewportPlacement.h"

#include <catch2/catch_test_macros.hpp>
#include <memory>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;

    struct ExtractedScene {
        Runtime::PrimitiveMeshCache cache;
        SceneDocument document;
        EditorHistory history;
        SceneDocumentCommandExecutor commands{document, history};
        std::unique_ptr<Runtime::RuntimeScene> runtime;
        EditorViewportSceneSnapshot snapshot;

        explicit ExtractedScene(const bool withSurface, const EditorViewportCamera camera = {}) {
            if (withSurface) {
                REQUIRE(
                    (commands.Execute(CreateSceneObjectCommand{.name = "Surface", .primitiveMesh = PrimitiveMeshDescriptor{}}).HasValue()));
            }
            auto definition = ConvertSceneDocumentToRuntime(document.Snapshot(), Runtime::SceneDefinitionId{1});
            REQUIRE((definition.HasValue()));
            auto created = Runtime::RuntimeScene::Create(definition.Value(), Runtime::SceneRuntimeId{1});
            REQUIRE((created.HasValue()));
            runtime = std::move(created).Value();
            auto extracted = ExtractEditorViewportScene(runtime->View(), document.Revision(), camera, cache);
            REQUIRE((extracted.HasValue()));
            snapshot = std::move(extracted).Value();
        }
    };

    TEST_CASE("Viewport asset placement prefers surface then ground plane then camera front", "[unit][editor][asset-drop]") {
        SECTION("surface hit") {
            ExtractedScene scene{true};
            const auto view = scene.snapshot.View();
            CHECK(view.motion.sceneDomain == scene.runtime->View().RuntimeId().value);
            REQUIRE(view.motion.objects.size() == 1);
            CHECK(view.motion.objects[0].IsValid());
            auto placed = ResolveAssetViewportPlacement(AssetViewportPlacementRequest{
                .scene = scene.snapshot,
                .normalizedX = 0.5F,
                .normalizedY = 0.5F,
                .localBounds = {{-0.5F, -0.5F, -0.5F}, {0.5F, 0.5F, 0.5F}},
            });
            REQUIRE((placed.HasValue()));
            CHECK(placed.Value().kind == AssetViewportPlacementKind::Surface);
            CHECK(Math::NearlyEqual(placed.Value().worldPosition.y, 0.5F));
        }

        SECTION("ground plane") {
            const EditorViewportCamera camera{.position = {0.0F, 4.0F, 4.0F}, .target = {0.0F, 0.0F, 0.0F}};
            ExtractedScene scene{false, camera};
            auto placed = ResolveAssetViewportPlacement(AssetViewportPlacementRequest{
                .scene = scene.snapshot,
                .normalizedX = 0.5F,
                .normalizedY = 0.5F,
                .localBounds = {{-1.0F, -1.0F, -1.0F}, {1.0F, 1.0F, 1.0F}},
            });
            REQUIRE((placed.HasValue()));
            CHECK(placed.Value().kind == AssetViewportPlacementKind::GroundPlane);
            CHECK(Math::NearlyEqual(placed.Value().worldPosition.y, 1.0F));
        }

        SECTION("camera-front fallback and snapping") {
            ExtractedScene scene{false};
            auto placed = ResolveAssetViewportPlacement(AssetViewportPlacementRequest{
                .scene = scene.snapshot,
                .normalizedX = 0.5F,
                .normalizedY = 0.5F,
                .localBounds = {{-0.5F, -0.5F, -0.5F}, {0.5F, 0.5F, 0.5F}},
                .snapToGrid = true,
                .gridStep = 1.0F,
            });
            REQUIRE((placed.HasValue()));
            CHECK(placed.Value().kind == AssetViewportPlacementKind::CameraFront);
            CHECK(Math::NearlyEqual(placed.Value().worldPosition.x, 0.0F));
            CHECK(Math::NearlyEqual(placed.Value().worldPosition.y, 1.0F));
            CHECK(Math::NearlyEqual(placed.Value().worldPosition.z, -1.0F));
        }
    }

    TEST_CASE("Asset instantiation is one undoable command with sibling naming and parenting", "[unit][editor][asset-drop]") {
        SceneDocument document;
        EditorHistory history;
        SceneDocumentCommandExecutor commands{document, history};
        InstantiateSceneAssetUseCase instantiate{document, commands};
        const auto asset = Assets::AssetId::Parse("00112233-4455-6677-8899-aabbccddeeff");
        REQUIRE((asset.HasValue()));
        const auto parent = commands.Execute(CreateSceneObjectCommand{.name = "Parent"});
        REQUIRE((parent.HasValue()));

        const auto first = instantiate.Execute({asset.Value(), "Chair", parent.Value().object, {}});
        const auto second =
            instantiate.Execute({asset.Value(), "Chair", parent.Value().object, Math::Transform{.translation = {1.0F, 2.0F, 3.0F}}});
        REQUIRE((first.HasValue() && second.HasValue()));
        REQUIRE((document.Objects().size() == 3));
        CHECK(document.Objects()[1].name == "Chair");
        CHECK(document.Objects()[2].name == "Chair 2");
        CHECK(document.Objects()[2].parent == parent.Value().object);
        CHECK(document.Objects()[2].meshAsset == asset.Value());
        CHECK(document.IsDirty());

        REQUIRE((commands.Undo().HasValue()));
        REQUIRE((document.Objects().size() == 2));
        REQUIRE((commands.Redo().HasValue()));
        REQUIRE((document.Objects().size() == 3));
        CHECK(document.Objects().back().localTransform.translation == Math::Vec3{1.0F, 2.0F, 3.0F});
    }
}  // namespace
