#include "EditorWorkspaceControllerFilesystemTestSupport.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "Horo/Assets/AssetRegistry.h"
#include "editor/core/project_model/SceneObjectPresentation.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserWorkspacePresentation.h"
#include "EditorWorkspaceControllerPolicyTestSupport.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Assets/MeshEditorPayload.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Foundation/Paths.h"
#include "OwnedTestDirectory.h"
#include "editor/core/document/SceneDocumentPersistence.h"
#include "editor/screens/workspace/EditorWorkspaceController.h"
#include "editor/screens/workspace/screen/EditorWorkspaceDependencies.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "editor/screens/workspace/assets/browser/ContentBrowserModel.h"
#include "editor/screens/workspace/gameplay/GameplayBehaviorRequestValidation.h"

#include <algorithm>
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
    using HoroEditorWorkspaceControllerPolicyTests::WriteTestMeshPayload;

    class PreviewTestImporter final : public Assets::IAssetImporter {
    public:
        [[nodiscard]] Result<Assets::PreparedAssetImport> Import(const Assets::AssetImportInput &,
                                                                 const CancellationToken &) const override {
            return Result<Assets::PreparedAssetImport>::Success({});
        }
    };

    class PreviewTestProvider final : public Assets::IAssetPreviewProvider {
    public:
        [[nodiscard]] Result<Assets::AssetPreviewImage> GeneratePreview(const Assets::AssetPreviewInput &input,
                                                                        const CancellationToken &) const override {
            ++calls;
            return Result<Assets::AssetPreviewImage>::Success({
                .width = input.width,
                .height = input.height,
                .pixels = std::vector<std::uint8_t>(static_cast<std::size_t>(input.width) * input.height * 4U, 0x80),
            });
        }

        mutable std::atomic<std::uint32_t> calls{};
    };

    void WritePreviewTestAsset(const std::filesystem::path &assetPath) {
        std::filesystem::create_directories(assetPath.parent_path());
        std::ofstream payload(assetPath, std::ios::binary);
        payload << "preview-payload";
        std::ofstream metadata(assetPath.string() + ".meta", std::ios::binary);
        metadata << R"({"sourceFile":"sample.preview","type":"core.mesh"})";
    }

    void RegisterPreviewTestProvider(Assets::AssetImporterCatalog &catalog, const std::shared_ptr<PreviewTestProvider> &previewProvider) {
        auto type = Assets::AssetTypeId::Parse("core.mesh");
        REQUIRE(type.HasValue());
        REQUIRE(catalog
                    .Register(Assets::AssetImporterContribution{
                        .contributionId = "test.preview",
                        .packageId = "test.package",
                        .moduleId = "test.module",
                        .moduleVersion = "1.0.0",
                        .version = "1.0.0",
                        .fileExtensions = {"preview"},
                        .assetTypes = {std::move(type).Value()},
                        .strategy = std::make_shared<PreviewTestImporter>(),
                        .previewProvider = previewProvider,
                        .previewFallback = Assets::AssetPreviewFallback::Mesh,
                    })
                    .HasValue());
    }

    void WaitForPreview(EditorWorkspaceController &controller) {
        const auto &entries = controller.ViewModel().ContentBrowser().directory.entries;
        for (std::size_t attempt = 0; attempt < 100'000 && (entries.empty() || !entries.front().previewImage.IsValid()); ++attempt) {
            controller.UpdateContentBrowser();
            std::this_thread::yield();
        }
    }

    struct PreviewWorkspaceFixture final {
        std::filesystem::path projectRoot =
            std::filesystem::temp_directory_path() /  // NOSONAR(cpp:S5443): Unique test-only path; no untrusted input.
            std::format("horo-workspace-preview-{}", std::chrono::steady_clock::now().time_since_epoch().count());
        std::shared_ptr<PreviewTestProvider> previewProvider = std::make_shared<PreviewTestProvider>();
        Assets::AssetImporterCatalog catalog;
        std::shared_ptr<const Assets::AssetImporterCatalogSnapshot> publishedCatalog;
        Runtime::RuntimeSceneService runtimeScene;
        CancellationSource cancellation;
        JobSystem jobs{JobSystemConfig{.workerCount = 1, .maxQueuedJobs = 8}};
        std::unique_ptr<EditorWorkspaceController> controller;

        PreviewWorkspaceFixture() {
            WritePreviewTestAsset(projectRoot / "assets" / "sample.horoasset");
            RegisterPreviewTestProvider(catalog, previewProvider);
            auto published = catalog.Publish();
            REQUIRE(published.HasValue());
            publishedCatalog = std::move(published).Value();
            REQUIRE(runtimeScene.Startup(cancellation.Token()).HasValue());
            controller = std::make_unique<EditorWorkspaceController>(projectRoot, runtimeScene, Assets::AssetRegistrySnapshot{},
                                                                     EditorWorkspaceDependencies{.assets = {.importerCatalog =
                                                                                                                publishedCatalog.get()},
                                                                                                 .jobs = &jobs});
        }

        ~PreviewWorkspaceFixture() {
            std::error_code cleanupError;
            std::filesystem::remove_all(projectRoot, cleanupError);
        }
    };

    /** @brief Verify Broken Asset Drop. */
    void VerifyBrokenAssetDrop(TestWorkspaceController &controller, const Result<Assets::AssetId> &brokenId,
                               const Result<Assets::AssetTypeId> &assetType, const std::vector<NotificationEvent> &notifications) {
        EditorWorkspaceViewCommandData brokenDrop;
        brokenDrop.command = EditorWorkspaceViewCommand::InstantiateAsset;
        brokenDrop.assetSceneDrop = AssetSceneDropRequest{
            .assetId = brokenId.Value().ToString(),
            .assetType = assetType.Value().Value(),
            .target = AssetSceneDropTarget::HierarchyRoot,
            .documentRevision = controller.ViewModel().documentRevision,
        };
        controller.ProcessCommand(brokenDrop);
        CHECK(controller.ViewModel().objects.size() == 1);
        REQUIRE((!notifications.empty()));
        CHECK(notifications.back().severity == NotificationSeverity::Error);
    }

    /** @brief Verify Asset Drop History. */
    void VerifyAssetDropHistory(TestWorkspaceController &controller, const Result<Assets::AssetId> &assetId,
                                const Result<Assets::AssetTypeId> &assetType, const std::vector<NotificationEvent> &notifications) {
        EditorWorkspaceViewCommandData drop;
        drop.command = EditorWorkspaceViewCommand::InstantiateAsset;
        drop.assetSceneDrop = AssetSceneDropRequest{
            .assetId = assetId.Value().ToString(),
            .assetType = assetType.Value().Value(),
            .target = AssetSceneDropTarget::Viewport,
            .normalizedX = 0.5F,
            .normalizedY = 0.5F,
            .aspect = 1.0F,
            .documentRevision = controller.ViewModel().documentRevision,
        };
        controller.ProcessCommand(drop);

        REQUIRE((controller.ViewModel().objects.size() == 2));
        CHECK(controller.ViewModel().objects.back().name == "chair");
        CHECK(controller.ViewModel().primarySelection == controller.ViewModel().objects.back().id);
        CHECK(controller.ViewModel().isDirty);
        REQUIRE((!notifications.empty()));
        CHECK(notifications.back().severity == NotificationSeverity::Success);

        controller.ProcessCommand(EditorWorkspaceViewCommandData{.command = EditorWorkspaceViewCommand::UndoScene});
        CHECK(controller.ViewModel().objects.size() == 1);
        controller.ProcessCommand(EditorWorkspaceViewCommandData{.command = EditorWorkspaceViewCommand::RedoScene});
        REQUIRE((controller.ViewModel().objects.size() == 2));
        CHECK(controller.ViewModel().objects.back().name == "chair");
    }

    TEST_CASE("Workspace model copies own independent Content Browser values", "[unit][editor][assets][content-browser]") {
        EditorWorkspaceViewModel original;
        auto &browser = original.ContentBrowser();
        browser.directory.absoluteCurrentPath = "Assets/Original";
        browser.recentAiAssets.push_back({.path = "Assets/Original/Query"});
        browser.clipboard = {ContentBrowserClipboardMode::Copy, "Assets/Original/Query"};
        browser.canNavigateBack = true;

        const EditorWorkspaceViewModel copy{original};
        browser.directory.absoluteCurrentPath = "Assets/Changed";
        browser.recentAiAssets.clear();
        browser.clipboard = {};
        browser.canNavigateBack = false;

        const auto &saved = copy.ContentBrowser();
        CHECK(saved.directory.absoluteCurrentPath == "Assets/Original");
        REQUIRE(saved.recentAiAssets.size() == 1);
        CHECK(saved.recentAiAssets.front().path == "Assets/Original/Query");
        CHECK(saved.clipboard.mode == ContentBrowserClipboardMode::Copy);
        CHECK(saved.clipboard.absoluteSourcePath == "Assets/Original/Query");
        CHECK(saved.canNavigateBack);
    }

    TEST_CASE("Content browser projects Unicode native paths as round-trippable UTF-8", "[unit][editor][assets]") {
        Tests::OwnedTestDirectory fixture{"content-browser-utf8"};
        const auto root = fixture.Path() / u8"工程";
        const auto folder = root / "assets" / u8"图 Ğ";
        REQUIRE(std::filesystem::create_directories(folder));
        const auto source = folder / u8"模型.txt";
        std::ofstream(source, std::ios::binary) << "source";
        auto metadata = source;
        metadata += ".horo";
        std::ofstream(metadata, std::ios::binary) << "{}";
        auto lock = source;
        lock += ".horo-source.lock";
        std::ofstream(lock, std::ios::binary) << "lock";

        const auto nativePath = [](const std::string &text) {
            return std::filesystem::path{std::u8string{text.begin(), text.end()}};
        };
        const auto assets = BuildContentBrowserDirectory(root, root / "assets", {});
        REQUIRE(assets.readable);
        REQUIRE(assets.entries.size() == 1);
        CHECK(assets.entries.front().displayName == "图 Ğ");
        CHECK(assets.entries.front().containedItemCount == 1);
        CHECK(std::filesystem::equivalent(nativePath(assets.entries.front().absolutePath), folder));

        const auto contents = BuildContentBrowserDirectory(root, folder, {});
        REQUIRE(contents.readable);
        REQUIRE(contents.entries.size() == 1);
        CHECK(contents.entries.front().displayName == "模型");
        CHECK(std::filesystem::equivalent(nativePath(contents.entries.front().absolutePath), source));
        CHECK(std::filesystem::equivalent(nativePath(contents.absoluteCurrentPath), folder));
        REQUIRE_FALSE(contents.breadcrumbs.empty());
        CHECK(contents.breadcrumbs.back().label == "图 Ğ");
        CHECK(std::filesystem::equivalent(nativePath(contents.breadcrumbs.back().absolutePath), folder));
    }

    TEST_CASE("Gameplay behavior creation requests validate Lua and native kinds", "[unit][editor][behavior]") {
        const std::string destination = std::filesystem::absolute("project/assets/scripts").string();
        for (const GameplayBehaviorKind kind : {GameplayBehaviorKind::Lua, GameplayBehaviorKind::Native}) {
            const CreateGameplayBehaviorRequest request{.destination = destination, .baseName = "PlayerBehavior", .kind = kind};
            REQUIRE((ValidateCreateGameplayBehaviorRequest(request).HasValue()));
        }
    }

    TEST_CASE("Content browser schedules preview providers and reuses cached images", "[unit][editor][assets][preview]") {
        PreviewWorkspaceFixture fixture;
        WaitForPreview(*fixture.controller);
        REQUIRE(fixture.controller->ViewModel().ContentBrowser().directory.entries.size() == 1);
        REQUIRE(fixture.controller->ViewModel().ContentBrowser().directory.entries.front().previewImage.IsValid());
        REQUIRE(fixture.previewProvider->calls.load() == 1);

        fixture.controller->ProcessCommand({.command = EditorWorkspaceViewCommand::RefreshContentBrowser});
        fixture.controller->UpdateContentBrowser();
        fixture.controller->UpdateContentBrowser();
        WaitForPreview(*fixture.controller);
        REQUIRE(fixture.controller->ViewModel().ContentBrowser().directory.entries.front().previewImage.IsValid());
        REQUIRE(fixture.previewProvider->calls.load() == 1);
    }

    TEST_CASE("Gameplay behavior creation requests reject invalid destinations and names", "[unit][editor][behavior]") {
        for (const std::string destination : {"", "project/assets/scripts", "./project/assets/scripts"}) {
            const CreateGameplayBehaviorRequest request{.destination = destination,
                                                        .baseName = "PlayerBehavior",
                                                        .kind = GameplayBehaviorKind::Lua};
            const Result<void> result = ValidateCreateGameplayBehaviorRequest(request);
            REQUIRE(result.HasError());
            REQUIRE(result.ErrorValue().code.Value() == "workspace.gameplay_behavior.invalid_request");
        }
        for (const std::string name : {"", "dir/name", "dir\\\\name", "behavior.lua", ".", "..", "CON", "COM1", "LPT1", "com1.txt",
                                       "lpt1.lua", "name ", "name.", "bad<name"}) {
            const CreateGameplayBehaviorRequest request{.destination = "/project/assets/scripts",
                                                        .baseName = name,
                                                        .kind = GameplayBehaviorKind::Lua};
            const Result<void> result = ValidateCreateGameplayBehaviorRequest(request);
            REQUIRE(result.HasError());
            REQUIRE(result.ErrorValue().code.Value() == "workspace.gameplay_behavior.invalid_request");
        }
        const CreateGameplayBehaviorRequest controlCharacterRequest{.destination = "/project/assets/scripts",
                                                                    .baseName = std::string{"bad\x01name"},
                                                                    .kind = GameplayBehaviorKind::Lua};
        const Result<void> controlCharacterResult = ValidateCreateGameplayBehaviorRequest(controlCharacterRequest);
        REQUIRE(controlCharacterResult.HasError());
        REQUIRE(controlCharacterResult.ErrorValue().code.Value() == "workspace.gameplay_behavior.invalid_request");
    }

    TEST_CASE("Gameplay behavior creation command writes requested lua source and refreshes browser", "[unit][editor][behavior]") {
        const std::filesystem::path projectRoot =
            std::filesystem::temp_directory_path() /
            ("horo-workspace-create-lua-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const std::filesystem::path scriptsDirectory = projectRoot / "assets/scripts";
        std::filesystem::create_directories(scriptsDirectory);

        NativeDurableFileSystem files;
        ProjectMutationCoordinator mutations{files};
        Runtime::RuntimeSceneService runtimeScene;
        CancellationSource cancellation;
        REQUIRE((runtimeScene.Startup(cancellation.Token()).HasValue()));
        EditorWorkspaceController controller{projectRoot, runtimeScene, {}, {.mutations = &mutations, .durableFiles = &files}};

        EditorWorkspaceViewCommandData navigate;
        navigate.command = EditorWorkspaceViewCommand::NavigateContentBrowser;
        navigate.stringPayload = scriptsDirectory.string();
        controller.ProcessCommand(navigate);

        EditorWorkspaceViewCommandData command;
        command.command = EditorWorkspaceViewCommand::CreateLuaBehavior;
        command.gameplayBehaviorRequest = CreateGameplayBehaviorRequest{
            .destination = scriptsDirectory.string(),
            .baseName = "PlayerBehavior",
            .kind = GameplayBehaviorKind::Lua,
        };
        controller.ProcessCommand(command);
        REQUIRE((controller.ViewModel().contentBrowserOperationError.empty()));
        REQUIRE((controller.ViewModel().ContentBrowser().directory.loadState == ContentBrowserLoadState::Loading ||
                 controller.ViewModel().ContentBrowser().directory.loadState == ContentBrowserLoadState::Ready));
        REQUIRE((std::filesystem::is_regular_file(scriptsDirectory / "PlayerBehavior.horo_script")));
        REQUIRE((std::filesystem::is_regular_file(scriptsDirectory / "PlayerBehavior.horo_script.meta")));

        controller.UpdateContentBrowser();
        controller.UpdateContentBrowser();

        const auto &directory = controller.ViewModel().ContentBrowser().directory;
        REQUIRE((directory.loadState == ContentBrowserLoadState::Ready));
        const auto created = std::ranges::find_if(directory.entries, [](const ContentBrowserEntry &entry) {
            return entry.displayName == "PlayerBehavior" && entry.kind == ContentBrowserEntryKind::Asset;
        });
        REQUIRE((created != directory.entries.end()));
        REQUIRE((created->absolutePath == std::filesystem::weakly_canonical(scriptsDirectory / "PlayerBehavior.horo_script").string()));

        std::error_code cleanupError;
        std::filesystem::remove_all(projectRoot, cleanupError);
    }

    TEST_CASE("Native behavior creation writes source and reveals its real directory with navigation history",
              "[unit][editor][behavior][native-creation]") {
        const auto projectRoot = std::filesystem::temp_directory_path() /
                                 ("horo-create-native-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const auto scripts = projectRoot / "Assets/Scripts";
        const auto nativeDirectory = projectRoot / "source/gameplay";
        std::filesystem::create_directories(scripts);
        NativeDurableFileSystem files;
        ProjectMutationCoordinator mutations{files};
        Runtime::RuntimeSceneService runtimeScene;
        CancellationSource cancellation;
        REQUIRE(runtimeScene.Startup(cancellation.Token()).HasValue());
        EditorWorkspaceController controller{projectRoot, runtimeScene, {}, {.mutations = &mutations, .durableFiles = &files}};
        controller.ProcessCommand({.command = EditorWorkspaceViewCommand::NavigateContentBrowser, .stringPayload = scripts.string()});
        EditorWorkspaceViewCommandData command;
        command.command = EditorWorkspaceViewCommand::CreateNativeBehavior;
        command.gameplayBehaviorRequest = CreateGameplayBehaviorRequest{.destination = nativeDirectory.string(),
                                                                        .baseName = "PlayerBehavior",
                                                                        .kind = GameplayBehaviorKind::Native};
        controller.ProcessCommand(command);
        REQUIRE(controller.ViewModel().contentBrowserOperationError.empty());
        REQUIRE(std::filesystem::is_regular_file(nativeDirectory / "PlayerBehavior.cpp"));
        REQUIRE(std::filesystem::is_regular_file(nativeDirectory / "GameModule.cpp"));
        CHECK_FALSE(std::filesystem::exists(scripts / "PlayerBehavior.cpp"));
        CHECK_FALSE(std::filesystem::exists(nativeDirectory / "PlayerBehavior.cpp.meta"));
        REQUIRE(controller.ViewModel().ContentBrowser().directory.absoluteCurrentPath ==
                std::filesystem::weakly_canonical(nativeDirectory).string());
        REQUIRE(std::ranges::any_of(controller.ViewModel().ContentBrowser().directory.entries, [&](const auto &entry) {
            return entry.absolutePath == std::filesystem::weakly_canonical(nativeDirectory / "PlayerBehavior.cpp").string();
        }));
        controller.ProcessCommand({.command = EditorWorkspaceViewCommand::NavigateContentBrowserBack});
        CHECK(controller.ViewModel().ContentBrowser().directory.absoluteCurrentPath == std::filesystem::weakly_canonical(scripts).string());
        controller.ProcessCommand({.command = EditorWorkspaceViewCommand::NavigateContentBrowserForward});
        CHECK(controller.ViewModel().ContentBrowser().directory.absoluteCurrentPath ==
              std::filesystem::weakly_canonical(nativeDirectory).string());
        controller.ProcessCommand(command);
        CHECK(controller.ViewModel().contentBrowserOperationError == "workspace.content_browser.operation.name_exists");
        controller.ProcessCommand({.command = EditorWorkspaceViewCommand::NavigateContentBrowser, .stringPayload = projectRoot.string()});
        CHECK(controller.ViewModel().contentBrowserOperationError == "workspace.content_browser.operation.invalid_target");
        std::error_code cleanupError;
        std::filesystem::remove_all(projectRoot, cleanupError);
    }

    TEST_CASE("Gameplay requests reject malformed UTF8 before native path construction", "[unit][editor][behavior][unicode]") {
        const bool malformedDestination = GENERATE(true, false);
        const std::string malformed{"\xc0\xaf"};
        const CreateGameplayBehaviorRequest request{.destination = malformedDestination ? "/project/" + malformed : "/project/scripts",
                                                    .baseName = malformedDestination ? "Behavior" : "Behavior" + malformed,
                                                    .kind = GameplayBehaviorKind::Lua};
        CHECK(ValidateCreateGameplayBehaviorRequest(request).HasError());
    }

    TEST_CASE("Gameplay creation preserves UTF8 destination directories", "[unit][editor][behavior][unicode]") {
        const auto kind = GENERATE(GameplayBehaviorKind::Lua, GameplayBehaviorKind::Native);
        Tests::OwnedTestDirectory owned{"behavior-create-\xe5\x9b\xbe"};
        const auto projectRoot = owned.Path();
        const auto directory = kind == GameplayBehaviorKind::Lua
                                   ? ProjectLayout::ScriptsRoot(projectRoot) / std::filesystem::path{u8"\u56fe scripts"}
                                   : projectRoot / "source/gameplay";
        std::filesystem::create_directories(directory);
        NativeDurableFileSystem files;
        ProjectMutationCoordinator mutations{files};
        Runtime::RuntimeSceneService runtimeScene;
        CancellationSource cancellation;
        REQUIRE(runtimeScene.Startup(cancellation.Token()).HasValue());
        EditorWorkspaceController controller{projectRoot, runtimeScene, {}, {.mutations = &mutations, .durableFiles = &files}};
        const auto encoded = directory.u8string();
        const CreateGameplayBehaviorRequest request{.destination = std::string{encoded.begin(), encoded.end()},
                                                    .baseName = "UnicodeDirectoryBehavior",
                                                    .kind = kind};
        controller.ProcessCommand({.command = kind == GameplayBehaviorKind::Lua ? EditorWorkspaceViewCommand::CreateLuaBehavior
                                                                                : EditorWorkspaceViewCommand::CreateNativeBehavior,
                                   .gameplayBehaviorRequest = request});
        INFO(controller.ViewModel().contentBrowserOperationError);
        REQUIRE(controller.ViewModel().contentBrowserOperationError.empty());
        const char *filename = kind == GameplayBehaviorKind::Lua ? "UnicodeDirectoryBehavior.horo_script" : "UnicodeDirectoryBehavior.cpp";
        CHECK(std::filesystem::is_regular_file(directory / filename));
    }

    TEST_CASE("The browser reveals the registered recording by identity without following an old receipt", "[unit][editor][recording]") {
        Tests::OwnedTestDirectory project{"recording-browser"};
        const auto root = std::filesystem::canonical(project.Path());
        const auto file = root / "assets/Recordings/take.wav";
        std::filesystem::create_directories(file.parent_path());
        std::ofstream{file} << "recorded asset fixture";
        const auto id = Assets::AssetId::FromBytes({0x51});
        Assets::AssetRegistry registry;
        Assets::AssetRecord record{.id = id,
                                   .type = Assets::AssetTypeId::Parse("core.audio").Value(),
                                   .sourcePath = ProjectPath::Parse("assets/Recordings/take.wav").Value(),
                                   .metadataPath = ProjectPath::Parse("assets/Recordings/take.wav.horo").Value()};
        REQUIRE(registry.Publish({record}).status == Assets::AssetRegistryBuildStatus::Complete);
        TestWorkspaceController workspace{root};
        workspace.RefreshAssets(registry.Snapshot());
        const auto revealed = workspace.Controller().RevealRecordedAsset(id);
        REQUIRE(revealed.has_value());
        CHECK(std::filesystem::path{*revealed} == file);
        CHECK(std::filesystem::path{workspace.ViewModel().ContentBrowser().directory.absoluteCurrentPath} == file.parent_path());

        record.id = Assets::AssetId::FromBytes({0x52});
        REQUIRE(registry.Publish({record}).status == Assets::AssetRegistryBuildStatus::Complete);
        workspace.RefreshAssets(registry.Snapshot());
        CHECK_FALSE(workspace.Controller().RevealRecordedAsset(id).has_value());
    }

    TEST_CASE("Published Asset Registry Revisions Refresh The Content Browser Projection", "[unit][editor]") {
        const std::filesystem::path projectRoot =
            std::filesystem::temp_directory_path() /
            ("horo-workspace-assets-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const std::filesystem::path meshesDirectory = projectRoot / "assets/Meshes";
        std::filesystem::create_directories(meshesDirectory);
        {
            std::ofstream payload(meshesDirectory / "arrow_bow3.horoasset", std::ios::binary);
            payload << "asset";
        }

        TestWorkspaceController controller{projectRoot.string()};
        Assets::AssetRegistry registry;
        auto assetId = Assets::AssetId::Parse("00112233-4455-6677-8899-aabbccddeeff");
        auto assetType = Assets::AssetTypeId::Parse("core.mesh");
        auto sourcePath = ProjectPath::Parse("assets/Meshes/arrow_bow3.horoasset");
        auto metadataPath = ProjectPath::Parse("assets/Meshes/arrow_bow3.horoasset.horo");
        REQUIRE((assetId.HasValue()));
        REQUIRE((assetType.HasValue()));
        REQUIRE((sourcePath.HasValue()));
        REQUIRE((metadataPath.HasValue()));
        const auto published = registry.Publish({Assets::AssetRecord{
            .id = std::move(assetId).Value(),
            .type = std::move(assetType).Value(),
            .sourcePath = std::move(sourcePath).Value(),
            .metadataPath = std::move(metadataPath).Value(),
        }});
        REQUIRE((published.status == Assets::AssetRegistryBuildStatus::Complete));

        controller.RefreshAssets(registry.Snapshot());

        REQUIRE((controller.ViewModel().assetRegistryRevision == published.publishedRevision));
        REQUIRE((controller.ViewModel().ContentBrowser().directory.entries.size() == 1));
        REQUIRE((controller.ViewModel().ContentBrowser().directory.entries[0].kind == ContentBrowserEntryKind::Directory));
        REQUIRE((controller.ViewModel().ContentBrowser().directory.entries[0].displayName == "Meshes"));
        REQUIRE((std::filesystem::path{controller.ViewModel().ContentBrowser().directory.entries[0].absolutePath}.is_absolute()));

        EditorWorkspaceViewCommandData navigate;
        navigate.command = EditorWorkspaceViewCommand::NavigateContentBrowser;
        navigate.stringPayload = meshesDirectory.string();
        controller.ProcessCommand(navigate);
        REQUIRE((controller.ViewModel().ContentBrowser().directory.absoluteCurrentPath ==
                 std::filesystem::weakly_canonical(meshesDirectory).string()));
        REQUIRE((controller.ViewModel().ContentBrowser().directory.entries.size() == 1));
        REQUIRE((controller.ViewModel().ContentBrowser().directory.entries[0].displayName == "arrow_bow3"));
        REQUIRE((std::filesystem::path{controller.ViewModel().ContentBrowser().directory.entries[0].absolutePath}.is_absolute()));

        std::error_code cleanupError;
        std::filesystem::remove_all(projectRoot, cleanupError);
    }

    TEST_CASE("Asset drop command creates selects and atomically undoes a registered mesh", "[unit][editor][asset-drop]") {
        const std::filesystem::path projectRoot =
            std::filesystem::temp_directory_path() /
            ("horo-workspace-asset-drop-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const std::filesystem::path meshesDirectory = projectRoot / "assets/Meshes";
        std::filesystem::create_directories(meshesDirectory);
        const std::filesystem::path meshPath = meshesDirectory / "chair.horoasset";
        WriteTestMeshPayload(meshPath);
        const std::filesystem::path brokenPath = meshesDirectory / "broken.horoasset";
        {
            std::ofstream broken(brokenPath, std::ios::binary);
            broken << "broken";
        }

        Assets::AssetRegistry registry;
        const auto assetId = Assets::AssetId::Parse("00112233-4455-6677-8899-aabbccddeeff");
        const auto assetType = Assets::AssetTypeId::Parse("core.mesh");
        const auto sourcePath = ProjectPath::Parse("assets/Meshes/chair.horoasset");
        const auto metadataPath = ProjectPath::Parse("assets/Meshes/chair.horoasset.horo");
        const auto brokenId = Assets::AssetId::Parse("11112233-4455-6677-8899-aabbccddeeff");
        const auto brokenSourcePath = ProjectPath::Parse("assets/Meshes/broken.horoasset");
        const auto brokenMetadataPath = ProjectPath::Parse("assets/Meshes/broken.horoasset.horo");
        REQUIRE((assetId.HasValue() && assetType.HasValue() && sourcePath.HasValue() && metadataPath.HasValue() && brokenId.HasValue() &&
                 brokenSourcePath.HasValue() && brokenMetadataPath.HasValue()));
        const Assets::AssetRegistryBuildReport published = registry.Publish(
            {Assets::AssetRecord{assetId.Value(), assetType.Value(), sourcePath.Value(), metadataPath.Value()},
             Assets::AssetRecord{brokenId.Value(), assetType.Value(), brokenSourcePath.Value(), brokenMetadataPath.Value()}});
        REQUIRE((published.status == Assets::AssetRegistryBuildStatus::Complete));

        TestWorkspaceController controller{projectRoot.string()};
        controller.RefreshAssets(registry.Snapshot());
        std::vector<NotificationEvent> notifications;
        const auto subscription = controller.DataBus().Subscribe<NotificationEvent>([&](const NotificationEvent &event) {
            notifications.push_back(event);
        });
        static_cast<void>(subscription);

        VerifyBrokenAssetDrop(controller, brokenId, assetType, notifications);

        VerifyAssetDropHistory(controller, assetId, assetType, notifications);

        std::error_code cleanupError;
        std::filesystem::remove_all(projectRoot, cleanupError);
    }

    TEST_CASE("Content Browser Refresh Exposes Loading And Reconciles Deleted Navigation Targets", "[unit][editor]") {
        const std::filesystem::path projectRoot =
            std::filesystem::temp_directory_path() /
            ("horo-workspace-refresh-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        const std::filesystem::path deletedDirectory = projectRoot / "assets/Deleted";
        std::filesystem::create_directories(deletedDirectory);

        TestWorkspaceController controller{projectRoot.string()};
        EditorWorkspaceViewCommandData navigate;
        navigate.command = EditorWorkspaceViewCommand::NavigateContentBrowser;
        navigate.stringPayload = deletedDirectory.string();
        controller.ProcessCommand(navigate);
        REQUIRE((controller.ViewModel().ContentBrowser().canNavigateBack));

        std::error_code removeError;
        std::filesystem::remove_all(deletedDirectory, removeError);
        REQUIRE_FALSE(removeError);

        EditorWorkspaceViewCommandData refresh;
        refresh.command = EditorWorkspaceViewCommand::RefreshContentBrowser;
        controller.ProcessCommand(refresh);
        REQUIRE((controller.ViewModel().ContentBrowser().directory.loadState == ContentBrowserLoadState::Loading));

        controller.UpdateContentBrowser();
        REQUIRE((controller.ViewModel().ContentBrowser().directory.loadState == ContentBrowserLoadState::Loading));
        controller.UpdateContentBrowser();
        REQUIRE((controller.ViewModel().ContentBrowser().directory.loadState == ContentBrowserLoadState::Ready));
        REQUIRE((controller.ViewModel().ContentBrowser().directory.absoluteCurrentPath ==
                 std::filesystem::weakly_canonical(projectRoot / "assets").string()));
        REQUIRE_FALSE(controller.ViewModel().ContentBrowser().canNavigateBack);
        REQUIRE_FALSE(controller.ViewModel().ContentBrowser().canNavigateForward);

        std::filesystem::remove_all(projectRoot, removeError);
    }

}  // namespace
