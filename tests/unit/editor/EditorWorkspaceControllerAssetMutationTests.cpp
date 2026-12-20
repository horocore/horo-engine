#include "EditorWorkspaceControllerFilesystemTestSupport.h"
#include "EditorWorkspaceControllerPolicyTestSupport.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Assets/MeshEditorPayload.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "PrefabDocumentSessionTestSupport.h"
#include "PrefabWorkspaceTestSupport.h"
#include "editor/core/document/SceneDocumentPersistence.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/docking/WorkspacePathText.h"
#include "editor/screens/workspace/gameplay/GameplayBehaviorRequestValidation.h"
#include "editor/screens/workspace/prefab/assets/PrefabAssetMutation.h"
#include "editor/screens/workspace/screen/EditorWorkspaceDependencies.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <nlohmann/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <thread>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    namespace Math = Math;
    using TestWorkspaceController = HoroEditorWorkspaceControllerPolicyTests::FocusedWorkspaceController;
    using namespace HoroEditorWorkspaceControllerFilesystemTests;

    /** @brief Bind the same project mutation authority and registry for actual asset operations. */
    EditorWorkspaceDependencies AssetMutationDependencies(Assets::AssetRegistry &registry, ProjectMutationCoordinator &mutations,
                                                          DurableFileSystem &files) {
        return {.assets = {.mutableAssetRegistry = &registry}, .mutations = &mutations, .durableFiles = &files};
    }

    /** @brief Verify Trashed Asset Pair. */
    void VerifyTrashedAssetPair(const std::filesystem::path &projectRoot, const std::filesystem::path &renamed) {
        const std::filesystem::path trashRoot = projectRoot / ".horo/local/trash";
        REQUIRE((std::filesystem::is_directory(trashRoot)));
        const std::filesystem::path trashEntry = std::filesystem::directory_iterator(trashRoot)->path();
        REQUIRE((std::filesystem::is_regular_file(trashEntry / renamed.filename())));
        REQUIRE((std::filesystem::is_regular_file(trashEntry / (renamed.filename().string() + ".horo"))));
        std::ifstream manifestStream(trashEntry / "trash.json");
        const nlohmann::json manifest = nlohmann::json::parse(manifestStream);
        const std::filesystem::path recordedOriginal = manifest.at("originalAbsolutePath").get<std::string>();
        REQUIRE((recordedOriginal == std::filesystem::weakly_canonical(renamed)));
    }

    TEST_CASE("Retained prefab owners follow their current registry identity without a scene placement", "[editor][asset-mutation]") {
        PrefabDocumentSessionTestSupport::Fixture fixture;
        const auto displayed = fixture.project.registry.Snapshot();
        const auto &original = fixture.project.record.sourcePath.String();
        const auto moved = SceneDocumentTestSupport::ScenePrefabRecord(fixture.project.asset, "moved");
        REQUIRE(fixture.project.registry.Publish({moved}).status == Assets::AssetRegistryBuildStatus::Complete);
        const auto current = fixture.project.registry.Snapshot();
        const auto documents = std::span{&fixture.document, 1};
        CHECK(PrefabAssetMutation::HasSourceOwner(original, current, documents));
        CHECK(PrefabAssetMutation::HasSourceOwner(moved.sourcePath.String(), current, documents));
        CHECK(PrefabAssetMutation::HasSourceOwner(moved.sourcePath.String() + ".horo", current, documents));
        CHECK_FALSE(PrefabAssetMutation::HasSourceOwner(original + ".copy", current, documents));
        const std::array scene{SceneSource::ScenePrefabInstance{.instanceId = fixture.project.instance,
                                                                .sourcePrefab = PrefabHierarchyTestSupport::PrefabAsset()}};
        CHECK_FALSE(PrefabAssetMutation::HasLiveReference(original, current, displayed, scene, {}));
        CHECK(PrefabAssetMutation::HasLiveReference(moved.sourcePath.String(), current, displayed, scene, {}));
    }

    TEST_CASE("A changed registry type does not erase a live scene prefab reference", "[editor][prefab][asset-mutation]") {
        PrefabDocumentSessionTestSupport::Fixture fixture;
        const auto displayed = fixture.project.registry.Snapshot();
        const auto id = fixture.project.asset;
        const Assets::AssetRecord changed{id, Assets::AssetTypeId::Parse("core.mesh").Value(),
                                          ProjectPath::Parse("assets/geometry/retyped.mesh").Value(),
                                          ProjectPath::Parse("assets/geometry/retyped.mesh.horo").Value()};
        REQUIRE(fixture.project.registry.Publish({changed}).status == Assets::AssetRegistryBuildStatus::Complete);
        const auto current = fixture.project.registry.Snapshot();
        const std::array scene{SceneSource::ScenePrefabInstance{.instanceId = fixture.project.instance,
                                                                .sourcePrefab = PrefabHierarchyTestSupport::PrefabAsset()}};
        CHECK(PrefabAssetMutation::HasLiveReference("assets/geometry", current, displayed, scene, {}));
        CHECK(PrefabAssetMutation::HasLiveReference(changed.metadataPath.String(), current, displayed, scene, {}));
        CHECK_FALSE(PrefabAssetMutation::HasLiveReference("assets/geometry2", current, displayed, scene, {}));
        CHECK_FALSE(PrefabAssetMutation::HasLiveReference(changed.sourcePath.String(), current, displayed, {}, {}));
    }

    TEST_CASE("Content Browser preserves a retained prefab source and its undo history", "[editor][prefab][asset-mutation]") {
        PrefabWorkspaceTestSupport::Workspace workspace{"retained prefab ü", false, nullptr, true};
        auto &owner = *workspace.controller;
        auto &project = workspace.project;
        const auto revision = project.registry.Snapshot().Revision();
        const auto destination = project.directory.path / "assets/Other";
        REQUIRE(std::filesystem::create_directory(destination));
        workspace.OpenPrefab();
        workspace.Rename("Unsaved draft");
        const auto before = owner.ViewModel().prefabDocuments.front();
        REQUIRE(before.dirty);
        const auto &source = project.source;
        owner.ProcessCommand(
            {.command = EditorWorkspaceViewCommand::NavigateContentBrowser, .stringPayload = WorkspacePathText(source.parent_path())});
        SECTION("rename") {
            owner.ProcessCommand({.command = EditorWorkspaceViewCommand::RenameContentBrowserEntry,
                                  .stringPayload = WorkspacePathText(source),
                                  .secondaryStringPayload = "changed.prefab"});
            CHECK(owner.ViewModel().contentBrowserOperationError == "workspace.content_browser.operation.rename_failed");
            CHECK_FALSE(std::filesystem::exists(source.parent_path() / "changed.prefab"));
        }
        SECTION("move") {
            owner.ProcessCommand(
                {.command = EditorWorkspaceViewCommand::TransferContentBrowserAsset,
                 .contentBrowserTransfer = ContentBrowserAssetTransferRequest{WorkspacePathText(source), WorkspacePathText(destination),
                                                                              ContentBrowserTransferMode::Move}});
            CHECK(owner.ViewModel().contentBrowserOperationError == "workspace.content_browser.operation.move_failed");
            CHECK_FALSE(std::filesystem::exists(destination / source.filename()));
        }
        SECTION("rename the source folder") {
            owner.ProcessCommand({.command = EditorWorkspaceViewCommand::NavigateContentBrowser,
                                  .stringPayload = WorkspacePathText(source.parent_path().parent_path())});
            owner.ProcessCommand({.command = EditorWorkspaceViewCommand::RenameContentBrowserEntry,
                                  .stringPayload = WorkspacePathText(source.parent_path()),
                                  .secondaryStringPayload = "changed"});
            CHECK(owner.ViewModel().contentBrowserOperationError == "workspace.content_browser.operation.rename_failed");
        }
        REQUIRE(std::filesystem::is_regular_file(source));
        REQUIRE(std::filesystem::is_regular_file(std::filesystem::path{source}.concat(".horo")));
        CHECK(project.registry.Snapshot().Revision() == revision);
        REQUIRE(owner.ViewModel().prefabDocuments.size() == 1);
        const auto &after = owner.ViewModel().prefabDocuments.front();
        CHECK(after.identity == before.identity);
        CHECK(after.fence.revision == before.fence.revision);
        CHECK(after.dirty);
        CHECK(after.canUndo);
    }

    TEST_CASE("Content Browser cannot trash active Scene prefab sources through a folder or file", "[editor][prefab][asset-mutation]") {
        PrefabWorkspaceTestSupport::Workspace workspace{"scene dependency", false, nullptr, true};
        auto &owner = *workspace.controller;
        auto &project = workspace.project;
        REQUIRE(owner.ViewModel().prefabDocuments.empty());
        enum class Selection {
            Source,
            Folder,
            MovedSinceProjection
        };
        const auto mode = GENERATE(Selection::Source, Selection::Folder, Selection::MovedSinceProjection);
        auto source = project.source;
        if (mode == Selection::MovedSinceProjection) {
            const auto moved = SceneDocumentTestSupport::ScenePrefabRecord(project.asset, "moved");
            source = project.directory.path / moved.sourcePath.String();
            std::filesystem::rename(project.source, source);
            std::filesystem::rename(std::filesystem::path{project.source}.concat(".horo"), std::filesystem::path{source}.concat(".horo"));
            REQUIRE(project.registry.Publish({moved}).status == Assets::AssetRegistryBuildStatus::Complete);
        }
        const auto revision = project.registry.Snapshot().Revision();
        const auto selected = mode == Selection::Folder ? source.parent_path() : source;
        owner.ProcessCommand(
            {.command = EditorWorkspaceViewCommand::NavigateContentBrowser, .stringPayload = WorkspacePathText(selected.parent_path())});
        owner.ProcessCommand(
            {.command = EditorWorkspaceViewCommand::DeleteContentBrowserEntry, .stringPayload = WorkspacePathText(selected)});
        CHECK(owner.ViewModel().contentBrowserOperationError == "workspace.content_browser.operation.delete_failed");
        CHECK(project.registry.Snapshot().Revision() == revision);
        CHECK(std::filesystem::is_regular_file(source));
        CHECK(std::filesystem::is_regular_file(std::filesystem::path{source}.concat(".horo")));
        CHECK_FALSE(std::filesystem::exists(project.directory.path / ".horo/local/trash"));
    }

    TEST_CASE("Content Browser Rename And Delete Preserve Registry Consistency", "[unit][editor]") {
        const std::filesystem::path projectRoot =
            std::filesystem::temp_directory_path() /
            ("horo-workspace-asset-mutation-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const std::filesystem::path meshesDirectory = projectRoot / "assets/Meshes";
        std::filesystem::create_directories(meshesDirectory);
        std::filesystem::create_directories(projectRoot / ".horo/local");
        const std::filesystem::path source = meshesDirectory / "crate.horoasset";
        WriteIdentityAsset(source, "00112233-4455-6677-8899-aabbccddeeff");

        Assets::AssetRegistry registry;
        const auto initial = Assets::RebuildAssetRegistry(registry, projectRoot, Assets::AssetRegistryOpenMode::Edit);
        REQUIRE((initial.HasValue()));
        REQUIRE((initial.Value().status == Assets::AssetRegistryBuildStatus::Complete));
        NativeDurableFileSystem files;
        ProjectMutationCoordinator mutations{files};
        Runtime::RuntimeSceneService runtimeScene;
        CancellationSource cancellation;
        REQUIRE((runtimeScene.Startup(cancellation.Token()).HasValue()));
        EditorWorkspaceController controller{projectRoot, runtimeScene, registry.Snapshot(),
                                             AssetMutationDependencies(registry, mutations, files)};

        EditorWorkspaceViewCommandData navigate;
        navigate.command = EditorWorkspaceViewCommand::NavigateContentBrowser;
        navigate.stringPayload = meshesDirectory.string();
        controller.ProcessCommand(navigate);

        EditorWorkspaceViewCommandData rename;
        rename.command = EditorWorkspaceViewCommand::RenameContentBrowserEntry;
        rename.stringPayload = source.string();
        rename.secondaryStringPayload = "hero_crate.horoasset";
        controller.ProcessCommand(rename);
        const std::filesystem::path renamed = meshesDirectory / "hero_crate.horoasset";
        REQUIRE((!std::filesystem::exists(source)));
        REQUIRE((std::filesystem::is_regular_file(renamed)));
        REQUIRE((std::filesystem::is_regular_file(renamed.string() + ".horo")));
        REQUIRE((controller.ViewModel().contentBrowserOperationError.empty()));
        REQUIRE((registry.Snapshot().Records().size() == 1));
        REQUIRE((registry.Snapshot().Records()[0].sourcePath.String() == "assets/Meshes/hero_crate.horoasset"));

        EditorWorkspaceViewCommandData remove;
        remove.command = EditorWorkspaceViewCommand::DeleteContentBrowserEntry;
        remove.stringPayload = renamed.string();
        controller.ProcessCommand(remove);
        REQUIRE((!std::filesystem::exists(renamed)));
        REQUIRE((!std::filesystem::exists(renamed.string() + ".horo")));
        REQUIRE((controller.ViewModel().contentBrowserOperationError.empty()));
        REQUIRE((registry.Snapshot().Records().empty()));
        VerifyTrashedAssetPair(projectRoot, renamed);

        std::error_code cleanupError;
        std::filesystem::remove_all(projectRoot, cleanupError);
    }

    TEST_CASE("Content Browser Delete Succeeds When Registry Rebuild Is Degraded", "[unit][editor]") {
        const std::filesystem::path projectRoot =
            std::filesystem::temp_directory_path() /
            ("horo-workspace-asset-registry-rollback-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const std::filesystem::path assetDirectory = projectRoot / "assets/Source";
        std::filesystem::create_directories(assetDirectory);
        std::filesystem::create_directories(projectRoot / ".horo/local");
        const std::filesystem::path source = assetDirectory / "stable.horoasset";
        WriteIdentityAsset(source, "40112233-4455-6677-8899-aabbccddeeff");

        Assets::AssetRegistry registry;
        const auto initial = Assets::RebuildAssetRegistry(registry, projectRoot, Assets::AssetRegistryOpenMode::Edit);
        REQUIRE((initial.HasValue()));
        REQUIRE((initial.Value().status == Assets::AssetRegistryBuildStatus::Complete));
        NativeDurableFileSystem files;
        ProjectMutationCoordinator mutations{files};
        Runtime::RuntimeSceneService runtimeScene;
        CancellationSource cancellation;
        REQUIRE((runtimeScene.Startup(cancellation.Token()).HasValue()));
        EditorWorkspaceController controller{projectRoot, runtimeScene, registry.Snapshot(),
                                             AssetMutationDependencies(registry, mutations, files)};

        EditorWorkspaceViewCommandData navigate;
        navigate.command = EditorWorkspaceViewCommand::NavigateContentBrowser;
        navigate.stringPayload = assetDirectory.string();
        controller.ProcessCommand(navigate);

        const std::filesystem::path corrupt = assetDirectory / "corrupt.horoasset";
        WriteCorruptAsset(corrupt);

        EditorWorkspaceViewCommandData rename;
        rename.command = EditorWorkspaceViewCommand::RenameContentBrowserEntry;
        rename.stringPayload = source.string();
        rename.secondaryStringPayload = "renamed.horoasset";
        controller.ProcessCommand(rename);
        REQUIRE((std::filesystem::is_regular_file(source)));
        REQUIRE((std::filesystem::is_regular_file(source.string() + ".horo")));
        REQUIRE_FALSE(std::filesystem::exists(assetDirectory / "renamed.horoasset"));
        REQUIRE((controller.ViewModel().contentBrowserOperationError == "workspace.content_browser.operation.registry_failed"));

        EditorWorkspaceViewCommandData remove;
        remove.command = EditorWorkspaceViewCommand::DeleteContentBrowserEntry;
        remove.stringPayload = source.string();
        controller.ProcessCommand(remove);
        REQUIRE_FALSE(std::filesystem::exists(source));
        REQUIRE_FALSE(std::filesystem::exists(source.string() + ".horo"));
        REQUIRE((controller.ViewModel().contentBrowserOperationError.empty()));
        REQUIRE((registry.Snapshot().FindByPath("assets/Source/stable.horoasset") == nullptr));
        REQUIRE((std::filesystem::is_regular_file(corrupt)));
        REQUIRE((std::filesystem::is_regular_file(corrupt.string() + ".horo")));

        std::error_code cleanupError;
        std::filesystem::remove_all(projectRoot, cleanupError);
    }

    TEST_CASE("Content Browser Delete Removes Non Registry Files During Degraded Rebuild", "[unit][editor]") {
        const std::filesystem::path projectRoot =
            std::filesystem::temp_directory_path() /
            ("horo-workspace-script-delete-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const std::filesystem::path assetDirectory = projectRoot / "assets/Scripts";
        std::filesystem::create_directories(assetDirectory);
        std::filesystem::create_directories(projectRoot / ".horo/local");

        const std::filesystem::path trackedAsset = assetDirectory / "tracked.horoasset";
        WriteIdentityAsset(trackedAsset, "50112233-4455-6677-8899-aabbccddeeff");
        const std::filesystem::path corruptAsset = assetDirectory / "corrupt.horoasset";
        WriteCorruptAsset(corruptAsset);
        const std::filesystem::path script = assetDirectory / "NewBehavior4.horo_script";
        {
            std::ofstream payload(script, std::ios::binary);
            payload << "script";
        }
        {
            std::ofstream metadata(script.string() + ".meta");
            metadata << "{}";
        }

        Assets::AssetRegistry registry;
        const auto initial = Assets::RebuildAssetRegistry(registry, projectRoot, Assets::AssetRegistryOpenMode::Edit);
        REQUIRE((initial.HasValue()));
        REQUIRE((initial.Value().status == Assets::AssetRegistryBuildStatus::Degraded));
        NativeDurableFileSystem files;
        ProjectMutationCoordinator mutations{files};
        Runtime::RuntimeSceneService runtimeScene;
        CancellationSource cancellation;
        REQUIRE((runtimeScene.Startup(cancellation.Token()).HasValue()));
        EditorWorkspaceController controller{projectRoot, runtimeScene, registry.Snapshot(),
                                             AssetMutationDependencies(registry, mutations, files)};

        EditorWorkspaceViewCommandData navigate;
        navigate.command = EditorWorkspaceViewCommand::NavigateContentBrowser;
        navigate.stringPayload = assetDirectory.string();
        controller.ProcessCommand(navigate);

        EditorWorkspaceViewCommandData remove;
        remove.command = EditorWorkspaceViewCommand::DeleteContentBrowserEntry;
        remove.stringPayload = script.string();
        controller.ProcessCommand(remove);
        REQUIRE_FALSE(std::filesystem::exists(script));
        REQUIRE_FALSE(std::filesystem::exists(script.string() + ".meta"));
        REQUIRE((controller.ViewModel().contentBrowserOperationError.empty()));
        REQUIRE((registry.Snapshot().FindByPath("assets/Scripts/tracked.horoasset") != nullptr));

        std::error_code cleanupError;
        std::filesystem::remove_all(projectRoot, cleanupError);
    }

}  // namespace
