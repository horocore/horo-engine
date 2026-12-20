#include "../../helpers/editor_ui/HeadlessEditorGuiFixture.h"
#include "../support/AssetImportTestSupport.h"
#include "Horo/Application/ProjectAssetImportCommitter.h"
#include "Horo/Assets/AssetImporter.h"
#include "Horo/Editor/AssetImportModal.h"
#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorModalHost.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Foundation/OperationStore.h"
#include "Horo/Foundation/Platform.h"
#include "Horo/Runtime/Input.h"

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <memory>
#include <vector>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::Assets;

    using ScopedTempDirectory = ::Horo::Tests::ScopedAssetImportTempDirectory;

    /** @brief Test composition retains real storage and shared writer authority for the complete modal lifetime. */
    class NativeTestCommitter final : public IAssetImportCommitter {
    public:
        explicit NativeTestCommitter(AssetRegistry *registry) : mutations_(files_), committer_(mutations_, files_, registry) {}

        Result<void> Commit(const PreparedAssetImportBatch &batch, IAssetIdGenerator &ids, const CancellationToken &token) override {
            capturedRoot = batch.projectRoot;
            if (beforeCommit)
                beforeCommit();
            return committer_.Commit(batch, ids, token);
        }

        std::filesystem::path capturedRoot;
        std::function<void()> beforeCommit;

    private:
        NativeDurableFileSystem files_;
        ProjectMutationCoordinator mutations_;
        Application::ProjectAssetImportCommitter committer_;
    };

    /** @brief Test double that overrides Draw for headless testing. */
    class TestAssetImportModal : public AssetImportModal {
    public:
        TestAssetImportModal(const Theme::Fonts &fonts, JobSystem &jobs, std::shared_ptr<const AssetImporterCatalogSnapshot> catalog,
                             AssetImportModalServices services = {})
            : AssetImportModal(fonts, jobs, std::move(catalog), WithStorage(std::move(services))) {}

        ModalFrameResult Draw() override {
            if (!m_preparedCalled && m_prepareFn) {
                m_prepareFn();
                m_preparedCalled = true;
            }
            return ModalFrameResult::None();
        }

        std::function<void()> m_prepareFn;
        bool m_preparedCalled{false};

    private:
        static AssetImportModalServices WithStorage(AssetImportModalServices services) {
            if (!services.committer)
                services.committer = std::make_shared<NativeTestCommitter>(services.assetRegistry);
            return services;
        }
    };

    /** @brief Checks that picker calls retain the native-dialog input context. */
    class RecordingNativeDialogs final : public NativeDialogs {
    public:
        explicit RecordingNativeDialogs(Input::InputRouter &router) : router_(router) {}

        std::vector<std::filesystem::path> ChooseOpenFiles(std::string_view title) override {
            CHECK(title == "Choose files to import");
            CHECK(router_.HasHigherPriorityContext(Input::InputContextKind::ModalRoot));
            ++fileCalls;
            return {};
        }

        std::optional<std::filesystem::path> ChooseFolder(std::string_view title) override {
            CHECK(title == "Choose destination folder");
            CHECK(router_.HasHigherPriorityContext(Input::InputContextKind::ModalRoot));
            ++folderCalls;
            return std::nullopt;
        }

        int fileCalls{};
        int folderCalls{};

    private:
        Input::InputRouter &router_;
    };

    [[nodiscard]] AssetImporterContribution BasicContribution() {
        return ::Horo::Tests::BasicAssetImporterContribution();
    }

    [[nodiscard]] AssetImporterContribution PresetContribution() {
        auto contribution = BasicContribution();
        contribution.contributionId = "test.mesh";
        contribution.moduleId = "mesh";
        contribution.fileExtensions = {"obj", "fbx"};
        contribution.settings = {
            ImportSettingDescriptor{.id = "optimize",
                                    .labelKey = "Optimize",
                                    .descriptionKey = "",
                                    .kind = ImportSettingKind::Boolean,
                                    .defaultValue = false,
                                    .includeInPresets = true},
            ImportSettingDescriptor{.id = "sourceTag",
                                    .labelKey = "Source Tag",
                                    .descriptionKey = "",
                                    .kind = ImportSettingKind::Text,
                                    .defaultValue = std::string{},
                                    .includeInPresets = false},
        };
        return contribution;
    }

    [[nodiscard]] std::shared_ptr<const AssetImporterCatalogSnapshot> PublishCatalog(AssetImporterContribution contribution) {
        auto published = ::Horo::Tests::PublishAssetImporterCatalog(std::move(contribution));
        REQUIRE(published != nullptr);
        return published;
    }

    void ConfigureFastPreset(AssetImportItem &item) {
        item.displayName = "PresetIndependentName";
        item.destinationFolder = "assets/Characters";
        item.subfolderByType = 2;
        item.assetIdStrategy = 1;
        item.createMetaSidecar = false;
        item.overwriteWithoutPrompt = true;
        item.settings["settings.optimize"] = "true";
        item.settings["settings.sourceTag"] = "first-source";
    }

    void ChangePresetFields(AssetImportItem &item) {
        item.displayName = "ChangedName";
        item.destinationFolder = "assets/Changed";
        item.subfolderByType = 0;
        item.assetIdStrategy = 0;
        item.createMetaSidecar = true;
        item.overwriteWithoutPrompt = false;
        item.settings["settings.optimize"] = "false";
        item.settings["settings.sourceTag"] = "second-source";
    }

    void CheckFastPreset(const AssetImportItem &item) {
        CHECK(item.displayName == "ChangedName");
        CHECK(item.destinationFolder == "assets/Characters");
        CHECK(item.subfolderByType == 2);
        CHECK(item.assetIdStrategy == 1);
        CHECK_FALSE(item.createMetaSidecar);
        CHECK(item.overwriteWithoutPrompt);
        CHECK(item.settings.at("settings.optimize") == "true");
        CHECK(item.settings.at("settings.sourceTag") == "second-source");
    }

    void CompleteImport(OperationStore &operations, const std::string &title) {
        const auto operation = operations.Begin(OperationDescriptor{
            .kind = OperationKind::Import,
            .title = title,
            .phase = "import",
            .message = "Importing assets",
            .progress = 0.0F,
        });
        REQUIRE(operation.has_value());
        REQUIRE(operations.Update(*operation, OperationUpdate{.state = OperationState::Succeeded,
                                                              .phase = "complete",
                                                              .message = "Asset import completed",
                                                              .progress = 1.0F}));
    }

}  // namespace

TEST_CASE("AssetImportModal picker keeps native input context for both browse actions", "[native]") {
    Input::InputRouter inputRouter;
    RecordingNativeDialogs dialogs{inputRouter};
    const Theme::Fonts fonts{};
    JobSystem jobs;
    TestAssetImportModal modal{fonts, jobs, PublishCatalog(BasicContribution()),
                               AssetImportModalServices{.nativeDialogs = &dialogs, .inputRouter = &inputRouter}};
    modal.SetProjectRoot(std::filesystem::current_path());

    modal.BrowseSourceFiles();
    modal.BrowseDestination();

    CHECK(dialogs.fileCalls == 1);
    CHECK(dialogs.folderCalls == 1);
    CHECK_FALSE(inputRouter.HasHigherPriorityContext(Input::InputContextKind::ModalRoot));
}

TEST_CASE("AssetImportModal lifecycle completes the visible operation before the modal closes", "[native]") {
    const ScopedTempDirectory project{"horo-asset-import-modal-lifecycle"};
    const auto sourceFile = project.Path() / "cube.obj";
    {
        std::ofstream source{sourceFile};
        source << "o cube";
    }

    EditorDataBus events;
    Input::InputRouter inputRouter;
    EditorModalHost modalHost{events, inputRouter};
    const Theme::Fonts fonts{};
    JobSystem jobs;
    OperationStore operations{4, 4};

    auto modal = std::make_unique<TestAssetImportModal>(fonts, jobs, PublishCatalog(BasicContribution()),
                                                        AssetImportModalServices{.operationStore = &operations});
    auto *modalPtr = modal.get();

    bool prepared = false;
    modalPtr->m_prepareFn = [modalPtr, &prepared]() {
        CancellationToken cancellation;
        auto result = modalPtr->ImportSingleItem(0, cancellation);
        REQUIRE((result.HasValue()));
        prepared = true;
    };

    auto openResult = modalHost.OpenRoot(std::move(modal));
    REQUIRE((openResult.HasValue()));

    // Open the modal to run OnOpen
    modalHost.OnUpdate(0.016f);

    // Begin import
    CancellationToken cancellation;
    auto beginResult = modalPtr->BeginImport({sourceFile}, project.Path(), cancellation);
    REQUIRE((beginResult.HasValue()));

    auto &snap = modalPtr->Snapshot();
    REQUIRE((snap.items.size() == 1));
    auto runningOperations = operations.SnapshotIfChanged(0);
    REQUIRE(runningOperations.has_value());
    REQUIRE((runningOperations->operations.size() == 1));
    REQUIRE((runningOperations->operations.front().state == OperationState::Running));

    // Draw triggers prepare
    modalHost.Draw();

    REQUIRE((prepared));
    REQUIRE(modalPtr->IsImportComplete());
    const auto completedOperations = operations.SnapshotIfChanged(runningOperations->revision);
    REQUIRE(completedOperations.has_value());
    REQUIRE((completedOperations->operations.front().state == OperationState::Succeeded));
    REQUIRE((completedOperations->operations.front().progress == 1.0F));

    // A stale cancel-style close request cannot relabel already committed work.
    auto closeResult = modalHost.RequestClose(modalPtr->Id(), ModalCloseReason::Cancelled);
    REQUIRE((closeResult.HasValue()));
    modalHost.OnUpdate(0.016f);
    REQUIRE_FALSE(operations.SnapshotIfChanged(completedOperations->revision).has_value());
}

TEST_CASE("AssetImportModal closes an idle failed preparation queue", "[native][editor][asset-import]") {
    EditorDataBus events;
    Input::InputRouter inputRouter;
    EditorModalHost modalHost{events, inputRouter};
    const Theme::Fonts fonts{};
    JobSystem jobs;

    auto modal = std::make_unique<TestAssetImportModal>(fonts, jobs, PublishCatalog(BasicContribution()));
    auto *modalPtr = modal.get();
    REQUIRE(modalHost.OpenRoot(std::move(modal)).HasValue());
    modalHost.OnUpdate(0.016F);

    modalPtr->MutableSnapshot().phase = AssetImportPhase::Committing;
    REQUIRE(modalHost.RequestClose(modalPtr->Id(), ModalCloseReason::Cancelled).HasError());
    modalPtr->MutableSnapshot().phase = AssetImportPhase::Preparing;
    REQUIRE(modalHost.RequestClose(modalPtr->Id(), ModalCloseReason::Cancelled).HasValue());
    modalHost.OnUpdate(0.016F);
    REQUIRE_FALSE(modalHost.HasOpenModal());
}

TEST_CASE("AssetImportModal restores retained import history when reopened", "[native]") {
    EditorDataBus events;
    Input::InputRouter inputRouter;
    EditorModalHost modalHost{events, inputRouter};
    const Theme::Fonts fonts{};
    JobSystem jobs;
    OperationStore operations{4, 4};

    const auto operation = operations.Begin(OperationDescriptor{
        .kind = OperationKind::Import,
        .title = "sylvan_razorback",
        .phase = "import",
        .message = "Importing assets",
        .progress = 0.0F,
    });
    REQUIRE(operation.has_value());
    REQUIRE(operations.Update(*operation, OperationUpdate{.state = OperationState::Succeeded,
                                                          .phase = "complete",
                                                          .message = "Asset import completed",
                                                          .progress = 1.0F}));

    auto modal = std::make_unique<TestAssetImportModal>(fonts, jobs, PublishCatalog(BasicContribution()),
                                                        AssetImportModalServices{.operationStore = &operations});
    auto *modalPtr = modal.get();
    REQUIRE(modalHost.OpenRoot(std::move(modal)).HasValue());
    modalHost.OnUpdate(0.016F);

    REQUIRE(modalPtr->Snapshot().items.empty());
    REQUIRE(modalPtr->ImportHistory().size() == 1);
    CHECK(modalPtr->ImportHistory().front().title == "sylvan_razorback");
    CHECK(modalPtr->ImportHistory().front().state == OperationState::Succeeded);
}

TEST_CASE("AssetImportModal keeps bounded incremental import history", "[native]") {
    const Theme::Fonts fonts{};
    JobSystem jobs;
    OperationStore operations{64, 64};
    for (int index = 0; index < 55; ++index)
        CompleteImport(operations, std::format("import-{}", index));

    EditorDataBus events;
    Input::InputRouter inputRouter;
    EditorModalHost modalHost{events, inputRouter};
    auto modal = std::make_unique<TestAssetImportModal>(fonts, jobs, PublishCatalog(BasicContribution()),
                                                        AssetImportModalServices{.operationStore = &operations});
    auto *modalPtr = modal.get();
    REQUIRE(modalHost.OpenRoot(std::move(modal)).HasValue());
    modalHost.OnUpdate(0.016F);
    const auto &history = modalPtr->ImportHistory();
    REQUIRE(history.size() == 50);
    CHECK(history.front().title == "import-54");
    CHECK(history.back().title == "import-5");
}

TEST_CASE("AssetImportModal presets are scoped by importer contribution and extension", "[native]") {
    const Theme::Fonts fonts{};
    JobSystem jobs;
    TestAssetImportModal modal{fonts, jobs, PublishCatalog(PresetContribution())};
    const ScopedTempDirectory project{"horo-import-presets"};
    CancellationToken cancellation;
    REQUIRE((modal.BeginImport({project.Path() / "cube.obj", project.Path() / "character.fbx"}, project.Path(), cancellation).HasValue()));

    auto &objItem = modal.MutableSnapshot().items[0];
    ConfigureFastPreset(objItem);
    REQUIRE((modal.CreatePreset(0, "Fast")));
    REQUIRE((modal.ActivePresetName(0) == "Fast"));
    REQUIRE((modal.PresetNames(0) == std::vector<std::string>{"Default", "Fast"}));
    REQUIRE((modal.PresetNames(1) == std::vector<std::string>{"Default"}));

    ChangePresetFields(objItem);
    REQUIRE((modal.ApplyPreset(0, "Fast")));
    CheckFastPreset(objItem);
    REQUIRE((modal.ApplyPreset(0, "Default")));
    REQUIRE((objItem.displayName == "ChangedName"));
    REQUIRE((objItem.destinationFolder.empty()));
    REQUIRE((objItem.settings["settings.optimize"] == "false"));
    REQUIRE((objItem.settings["settings.sourceTag"] == "second-source"));
}

TEST_CASE("AssetImportModal captures a selected project alias before genuine native publication", "[native][asset-import-root]") {
    const Theme::Fonts fonts{};
    JobSystem jobs;
    const ScopedTempDirectory project{"horo-import-canonical-root"};
    const auto canonicalRoot = std::filesystem::canonical(project.Path());
    std::filesystem::create_directory(canonicalRoot / "assets");
    const auto alias = canonicalRoot / "selected-root";
    std::error_code error;
    std::filesystem::create_directory_symlink(canonicalRoot, alias, error);
    if (error)
        SKIP("Directory symlink creation is unavailable to this test process.");
    const auto source = canonicalRoot / "cube.obj";
    {
        std::ofstream file(source);
        file << "mesh";
    }
    auto storage = std::make_shared<NativeTestCommitter>(nullptr);
    TestAssetImportModal modal{fonts, jobs, PublishCatalog(BasicContribution()), {.committer = storage}};
    modal.SetProjectRoot(alias);
    modal.AddSourceFiles({source});
    REQUIRE(modal.Snapshot().items.size() == 1);
    auto &item = modal.MutableSnapshot().items[0];
    item.destinationFolder = "assets";
    item.subfolderByType = 2;
    REQUIRE(modal.ImportSingleItem(0, {}).HasValue());
    REQUIRE(storage->capturedRoot == canonicalRoot);
    REQUIRE(std::filesystem::exists(canonicalRoot / "assets/cube.horoasset"));
}

TEST_CASE("AssetImportModal invalid selected roots cannot discover a substitute project", "[native][asset-import-root]") {
    const Theme::Fonts fonts{};
    JobSystem jobs;
    const ScopedTempDirectory project{"horo-import-invalid-root"};
    const auto source = project.Path() / "cube.obj";
    {
        std::ofstream file(source);
        file << "mesh";
    }
    TestAssetImportModal modal{fonts, jobs, PublishCatalog(BasicContribution())};
    modal.AddSourceFiles({source});
    REQUIRE(modal.Snapshot().items.empty());
    modal.SetProjectRoot(project.Path() / "missing-project");
    modal.AddSourceFiles({source});
    REQUIRE(modal.Snapshot().items.empty());
    REQUIRE(modal.BeginImport({source}, project.Path() / "missing-project", {}).HasError());
    REQUIRE(modal.BeginImport({}, {}).HasError());
    REQUIRE_FALSE(std::filesystem::exists(project.Path() / "assets/cube.horoasset"));
}

TEST_CASE("AssetImportModal admits a fresh import after rejected startup", "[native][editor][asset-import]") {
    const Theme::Fonts fonts{};
    JobSystem jobs;
    OperationStore operations{4, 4};
    const ScopedTempDirectory first{"horo-import-rejected"};
    const ScopedTempDirectory other{"horo-import-retry"};
    const auto storage = std::make_shared<NativeTestCommitter>(nullptr);
    TestAssetImportModal modal{fonts, jobs, PublishCatalog(BasicContribution()), {.operationStore = &operations, .committer = storage}};
    auto retryRoot = std::filesystem::canonical(first.Path());
    SECTION("cancelled start permits a retry in the same project") {
        CancellationSource caller;
        caller.RequestCancellation();
        const auto result = modal.BeginImport({first.Path() / "cancelled.obj"}, first.Path(), caller.Token());
        REQUIRE(result.HasError());
        CHECK(result.ErrorValue().code.Value() == "asset.import.cancelled");
    }
    SECTION("an empty explicit request does not bind the project") {
        REQUIRE(modal.BeginImport({}, first.Path(), {}).HasError());
        retryRoot = std::filesystem::canonical(other.Path());
    }
    SECTION("cancellation precedes empty queue validation") {
        CancellationSource caller;
        caller.RequestCancellation();
        const auto result = modal.BeginImport({}, first.Path(), caller.Token());
        REQUIRE(result.HasError());
        CHECK(result.ErrorValue().code.Value() == "asset.import.cancelled");
        retryRoot = std::filesystem::canonical(other.Path());
    }
#ifndef _WIN32
    SECTION("no eligible project paths remain") {
        // A literal backslash is legal in a POSIX filename but separates portable project path segments.
        const auto invalid = other.Path() / R"(..\bad.obj)";
        std::ofstream{invalid} << "mesh";
        REQUIRE(modal.BeginImport({invalid}, first.Path(), {}).HasError());
    }
#endif
    CHECK(modal.ProjectRoot().empty());
    CHECK(modal.Snapshot().items.empty());
    CHECK_FALSE(operations.SnapshotIfChanged(0));
    CHECK(storage->capturedRoot.empty());

    std::filesystem::create_directory(retryRoot / "assets");
    const auto source = retryRoot / "cube.obj";
    std::ofstream{source} << "mesh";
    REQUIRE(modal.BeginImport({source}, retryRoot, {}).HasValue());
    REQUIRE(modal.Snapshot().items.size() == 1);
    const auto running = operations.SnapshotIfChanged(0);
    REQUIRE(running);
    REQUIRE(running->operations.size() == 1);
    CHECK(running->operations.front().state == OperationState::Running);
    auto &item = modal.MutableSnapshot().items.front();
    item.destinationFolder = "assets";
    item.subfolderByType = 2;
    REQUIRE(modal.ImportSingleItem(0, {}).HasValue());
    CHECK(storage->capturedRoot == retryRoot);
    CHECK(std::filesystem::exists(retryRoot / "assets/cube.horoasset"));
    const auto terminal = operations.SnapshotIfChanged(running->revision);
    REQUIRE(terminal);
    REQUIRE(terminal->operations.size() == 1);
    CHECK(terminal->operations.front().id == running->operations.front().id);
    CHECK(terminal->operations.front().state == OperationState::Succeeded);
}

TEST_CASE("AssetImportModal unavailable storage reports one terminal failed operation", "[native][asset-import-root]") {
    const Theme::Fonts fonts{};
    JobSystem jobs;
    OperationStore operations{4, 4};
    const ScopedTempDirectory project{"horo-import-unavailable-storage"};
    const auto source = project.Path() / "cube.obj";
    {
        std::ofstream file(source);
        file << "mesh";
    }
    AssetImportModal modal{fonts, jobs, PublishCatalog(BasicContribution()), {.operationStore = &operations}};
    REQUIRE(modal.BeginImport({source}, project.Path(), {}).HasValue());
    const auto running = operations.SnapshotIfChanged(0);
    REQUIRE(running.has_value());
    REQUIRE(running->operations.size() == 1);
    REQUIRE(running->operations.front().state == OperationState::Running);
    REQUIRE(modal.ImportSingleItem(0, {}).HasError());
    const auto terminal = operations.SnapshotIfChanged(running->revision);
    REQUIRE(terminal.has_value());
    REQUIRE(terminal->operations.size() == 1);
    REQUIRE(terminal->operations.front().state == OperationState::Failed);
    REQUIRE(terminal->operations.front().phase == "commit");
    REQUIRE(terminal->operations.front().error.has_value());
    REQUIRE(terminal->operations.front().error->code.Value() == "assets.source.authority");
    REQUIRE_FALSE(modal.IsImportComplete());
    REQUIRE(modal.ImportSingleItem(0, {}).HasError());
    REQUIRE_FALSE(operations.SnapshotIfChanged(terminal->revision).has_value());
    REQUIRE_FALSE(std::filesystem::exists(project.Path() / "assets/cube.horoasset"));
}

TEST_CASE("AssetImportModal applies an absolute Content Browser destination", "[native]") {
    const Theme::Fonts fonts{};
    JobSystem jobs;
    const auto catalogSnapshot = PublishCatalog(BasicContribution());

    const ScopedTempDirectory project{"horo-import-destination"};
    const auto &projectRoot = project.Path();
    const std::filesystem::path destination = projectRoot / "assets/Meshes";
    std::filesystem::create_directories(destination);

    TestAssetImportModal modal{fonts, jobs, catalogSnapshot};
    modal.SetProjectRoot(projectRoot);
    modal.SetDefaultDestination(destination);
    CancellationToken cancellation;
    REQUIRE((modal.BeginImport({projectRoot / "source/cube.obj"}, projectRoot, cancellation).HasValue()));
    REQUIRE((modal.Snapshot().items.size() == 1));
    REQUIRE((modal.Snapshot().items[0].destinationFolder == "assets/Meshes"));
}

TEST_CASE("AssetImportModal does not duplicate an already selected type folder", "[native]") {
    const Theme::Fonts fonts{};
    JobSystem jobs;
    AssetImporterCatalog catalog;
    REQUIRE((catalog
                 .Register(AssetImporterContribution{
                     .contributionId = "test.mesh",
                     .packageId = "test",
                     .moduleId = "mesh",
                     .moduleVersion = "1.0.0",
                     .version = "1.0.0",
                     .fileExtensions = {"fbx"},
                     .assetTypes = {AssetTypeId::Parse("core.mesh").Value()},
                     .subfolderCategory = "Meshes",
                     .strategy = std::make_shared<const ::Horo::Tests::BasicAssetImporter>(),
                 })
                 .HasValue()));
    auto catalogSnapshot = catalog.Publish();
    REQUIRE(catalogSnapshot.HasValue());

    const ScopedTempDirectory project{"horo-import-destination"};
    const auto &projectRoot = project.Path();
    const std::filesystem::path sourcePath = projectRoot / "source.fbx";
    std::filesystem::create_directories(projectRoot / "assets/Meshes");
    {
        std::ofstream source(sourcePath, std::ios::binary);
        source << "fbx";
    }

    TestAssetImportModal modal{fonts, jobs, catalogSnapshot.Value()};
    CancellationToken cancellation;
    REQUIRE((modal.BeginImport({sourcePath}, projectRoot, cancellation).HasValue()));
    auto &item = modal.MutableSnapshot().items[0];
    item.destinationFolder = "assets/Meshes";
    item.subfolderByType = 0;
    REQUIRE((modal.ImportSingleItem(0, cancellation).HasValue()));

    REQUIRE((std::filesystem::exists(projectRoot / "assets/Meshes/source.horoasset")));
    REQUIRE((!std::filesystem::exists(projectRoot / "assets/Meshes/Meshes")));
}

TEST_CASE("AssetImportModal accepts asset destinations and rejects folders outside assets", "[native]") {
    const Theme::Fonts fonts{};
    JobSystem jobs;
    const ScopedTempDirectory project{"horo-import-default-destination"};
    TestAssetImportModal modal{fonts, jobs, PublishCatalog(BasicContribution())};
    modal.SetProjectRoot(project.Path());
    std::filesystem::create_directories(project.Path() / "assets/Imported");
    modal.SetDefaultDestination(project.Path() / "assets/Imported");
    CHECK(modal.DefaultDestinationFolder() == "assets/Imported");
    modal.SetDefaultDestination(project.Path() / "outside");
    CHECK(modal.DefaultDestinationFolder() == "assets/Imported");
    modal.SetDefaultDestination("assets/Imported");
    CHECK(modal.DefaultDestinationFolder() == "assets/Imported");
}

TEST_CASE("AssetImportModal tracks included queue items and appends files safely", "[native]") {
    const Theme::Fonts fonts{};
    JobSystem jobs;
    OperationStore operations{4, 4};
    const ScopedTempDirectory project{"horo-import-inclusion"};
    const auto firstSource = project.Path() / "first.obj";
    const auto secondSource = project.Path() / "second.obj";
    {
        std::ofstream first{firstSource};
        first << "first";
        std::ofstream second{secondSource};
        second << "second";
    }

    TestAssetImportModal modal{fonts, jobs, PublishCatalog(BasicContribution()), AssetImportModalServices{.operationStore = &operations}};

    CancellationToken cancellation;
    REQUIRE((modal.BeginImport({firstSource}, project.Path(), cancellation).HasValue()));
    REQUIRE((modal.BeginImport({secondSource}, project.Path(), cancellation).HasValue()));
    REQUIRE(modal.Snapshot().items.size() == 2);
    REQUIRE(modal.SourceFileSize(0).has_value());
    REQUIRE(modal.SourceFileSize(1).has_value());
    CHECK(modal.IncludedItemCount() == 2);

    modal.SetItemIncluded(0, false);
    modal.SetItemIncluded(1, false);
    modal.SetItemIncluded(99, true);
    CHECK_FALSE(modal.IsItemIncluded(0));
    CHECK_FALSE(modal.IsItemIncluded(1));
    CHECK(modal.IncludedItemCount() == 0);
    REQUIRE((modal.ImportIncludedItems(cancellation).HasValue()));
    CHECK_FALSE(modal.IsImportComplete());
    modal.SetItemIncluded(0, true);
    modal.SetItemIncluded(1, true);
    CHECK(modal.IncludedItemCount() == 2);
    REQUIRE((modal.ImportIncludedItems(cancellation).HasValue()));
    CHECK(modal.IsImportComplete());
    REQUIRE((modal.ImportIncludedItems(cancellation).HasValue()));
    CHECK_FALSE(modal.SourceFileSize(99).has_value());

    TestAssetImportModal batchModal{fonts, jobs, PublishCatalog(BasicContribution()),
                                    AssetImportModalServices{.operationStore = &operations}};
    REQUIRE((batchModal.BeginImport({firstSource, secondSource}, project.Path(), cancellation).HasValue()));
    const auto visibleOperations = operations.SnapshotIfChanged(0);
    REQUIRE(visibleOperations.has_value());
    CHECK(visibleOperations->operations.back().title == "first +1");
}

TEST_CASE("AssetImportModal rejects unresolved conflicts and invalid batch items", "[native]") {
    const Theme::Fonts fonts{};
    JobSystem jobs;
    const ScopedTempDirectory project{"horo-import-validation"};
    const auto source = project.Path() / "source.obj";
    {
        std::ofstream output{source};
        output << "source";
    }
    std::filesystem::create_directories(project.Path() / "Assets");
    {
        std::ofstream existing{project.Path() / "Assets/source.horoasset"};
        existing << "existing";
    }

    CancellationToken cancellation;
    TestAssetImportModal conflictModal{fonts, jobs, PublishCatalog(BasicContribution())};
    REQUIRE((conflictModal.BeginImport({source}, project.Path(), cancellation).HasValue()));
    REQUIRE((conflictModal.ImportSingleItem(0, cancellation).HasValue()));
    REQUIRE(conflictModal.HasPendingConflicts());
    const auto blocked = conflictModal.ImportIncludedItems(cancellation);
    REQUIRE(blocked.HasError());
    CHECK(blocked.ErrorValue().code.Value() == "editor.asset_import.conflict_pending");
    conflictModal.ResolveCurrentConflict(AssetImportModal::ConflictChoice::Skip, false);
    CHECK_FALSE(conflictModal.HasPendingConflicts());
    CHECK(conflictModal.IsImportComplete());

    TestAssetImportModal invalidModal{fonts, jobs, PublishCatalog(BasicContribution())};
    REQUIRE((invalidModal.BeginImport({source}, project.Path(), cancellation).HasValue()));
    invalidModal.MutableSnapshot().items.front().displayName.clear();
    const auto invalid = invalidModal.ImportIncludedItems(cancellation);
    REQUIRE(invalid.HasError());
    CHECK(invalid.ErrorValue().code.Value() == "editor.asset_import.invalid_asset_name");

    OperationStore operations{4, 4};
    TestAssetImportModal cancelledModal{fonts, jobs, PublishCatalog(BasicContribution()),
                                        AssetImportModalServices{.operationStore = &operations}};
    REQUIRE((cancelledModal.BeginImport({source}, project.Path(), cancellation).HasValue()));
    const auto visibleOperations = operations.SnapshotIfChanged(0);
    REQUIRE(visibleOperations.has_value());
    REQUIRE(operations.RequestCancel(visibleOperations->operations.front().id));
    CHECK(cancelledModal.ImportIncludedItems(cancellation).HasError());
}

TEST_CASE("AssetImportModal projects terminal import history while ignoring other operations", "[native]") {
    ::Horo::Editor::Tests::HeadlessEditorGuiFixture imgui;
    EditorDataBus events;
    Input::InputRouter inputRouter;
    EditorModalHost modalHost{events, inputRouter};
    ::Horo::Editor::Tests::ScopedJobSystem jobs;
    OperationStore operations{8, 8};

    const auto build = operations.Begin(OperationDescriptor{
        .kind = OperationKind::Build,
        .title = "build",
        .phase = "build",
        .message = "Building",
    });
    REQUIRE(build.has_value());
    REQUIRE(operations.Update(*build, OperationUpdate{.state = OperationState::Succeeded, .phase = "complete", .message = "Built"}));
    const auto import = operations.Begin(OperationDescriptor{
        .kind = OperationKind::Import,
        .title = "queued-import",
        .phase = "import",
        .message = "Importing",
    });
    REQUIRE(import.has_value());

    auto modal = std::make_unique<AssetImportModal>(imgui.Fonts(), jobs.Get(), PublishCatalog(BasicContribution()),
                                                    AssetImportModalServices{.operationStore = &operations});
    auto *const modalPtr = modal.get();
    REQUIRE(modalHost.OpenRoot(std::move(modal)).HasValue());
    modalHost.OnUpdate(0.016F);
    CHECK(modalPtr->ImportHistory().empty());

    REQUIRE(operations.Update(*import, OperationUpdate{.state = OperationState::Failed, .phase = "import", .message = "Import failed"}));
    imgui.BeginFrame();
    static_cast<void>(modalPtr->Draw());
    imgui.EndFrame();
    REQUIRE(modalPtr->ImportHistory().size() == 1);
    CHECK(modalPtr->ImportHistory().front().title == "queued-import");

    imgui.BeginFrame();
    static_cast<void>(modalPtr->Draw());
    imgui.EndFrame();
    CHECK(modalPtr->ImportHistory().size() == 1);
}

TEST_CASE("AssetImportModal retains typed provider failures through operation history and settings edits",
          "[native][editor][asset-import]") {
    struct RejectingImporter final : IAssetImporter {
        Result<PreparedAssetImport> Import(const AssetImportInput &, const CancellationToken &) const override {
            Error outer{.code = ErrorCode{"test.import.invalid_mesh"},
                        .domain = ErrorDomainId{"test.import"},
                        .severity = ErrorSeverity::Critical,
                        .message = "Mesh validation failed"};
            outer.diagnostics.push_back({.code = DiagnosticCode{"test.import.face"},
                                         .message = "Invalid face",
                                         .location = {"mesh.obj", 7, 3},
                                         .path = "/faces/1"});
            outer.diagnostics.push_back({.code = DiagnosticCode{"test.import.vertex"},
                                         .severity = DiagnosticSeverity::Note,
                                         .message = "Referenced vertex",
                                         .location = {"mesh.obj", 2, 1}});
            Error cause{.code = ErrorCode{"test.geometry.index"}, .domain = ErrorDomainId{"test.geometry"}, .message = "Invalid index"};
            return Result<PreparedAssetImport>::Failure(WithCause(std::move(outer), std::move(cause)));
        }
    };

    const Theme::Fonts fonts{};
    JobSystem jobs;
    OperationStore operations{4, 4};
    const ScopedTempDirectory project{"horo-import-typed-error"};
    const auto source = project.Path() / "mesh.obj";
    std::ofstream{source} << "mesh";
    auto contribution = PresetContribution();
    contribution.strategy = std::make_shared<RejectingImporter>();
    TestAssetImportModal modal{fonts, jobs, PublishCatalog(std::move(contribution)), {.operationStore = &operations}};
    REQUIRE(modal.BeginImport({source}, project.Path(), {}).HasValue());
    const auto rejected = modal.ImportSingleItem(0, {});
    REQUIRE(rejected.HasError());
    const auto &item = modal.Snapshot().items.front();
    REQUIRE(item.preparationError);
    REQUIRE(item.diagnostics.size() == 1);
    CHECK(item.diagnostics.front().line == 7);
    const auto terminal = operations.SnapshotIfChanged(0);
    REQUIRE(terminal);
    REQUIRE(terminal->operations.size() == 1);
    const auto &record = terminal->operations.front();
    REQUIRE(record.state == OperationState::Failed);
    REQUIRE(record.error);
    for (const auto *error : {item.preparationError.get(), &rejected.ErrorValue(), &*record.error}) {
        CHECK(error->domain.Value() == "test.import");
        CHECK(error->code.Value() == "test.import.invalid_mesh");
        CHECK(error->severity == ErrorSeverity::Critical);
        REQUIRE(error->diagnostics.size() == 2);
        CHECK(error->diagnostics.front().path == "/faces/1");
        CHECK(error->diagnostics.front().location.column == 3);
        CHECK(error->diagnostics.back().severity == DiagnosticSeverity::Note);
        REQUIRE(error->cause.Get());
        CHECK(error->cause.Get()->code.Value() == "test.geometry.index");
    }
    const auto &setting = modal.ImporterFor(0)->settings.front();
    modal.SetSettingValue(0, setting, false);
    CHECK(item.preparationError);
    modal.SetSettingValue(0, setting, true);
    CHECK_FALSE(item.preparationError);
    CHECK(item.diagnostics.empty());
    CHECK_FALSE(operations.SnapshotIfChanged(terminal->revision));
}

TEST_CASE("AssetImportModal stops the batch on a failed source snapshot and keeps one terminal diagnostic",
          "[native][editor][asset-import]") {
    const Theme::Fonts fonts{};
    JobSystem jobs;
    OperationStore operations{4, 4};
    const ScopedTempDirectory project{"horo-import-failed-snapshot"};
    const auto source = project.Path() / "first.obj";
    const auto next = project.Path() / "second.obj";
    std::ofstream{source} << "first";
    std::ofstream{next} << "second";
    const auto storage = std::make_shared<NativeTestCommitter>(nullptr);
    TestAssetImportModal modal{fonts, jobs, PublishCatalog(BasicContribution()), {.operationStore = &operations, .committer = storage}};
    REQUIRE(modal.BeginImport({source, next}, project.Path(), {}).HasValue());
    const auto running = operations.SnapshotIfChanged(0);
    REQUIRE(running);
    REQUIRE(running->operations.size() == 1);
    REQUIRE(std::filesystem::remove(source));
    const auto result = modal.ImportIncludedItems({});
    REQUIRE(result.HasError());
    CHECK(modal.Snapshot().phase == AssetImportPhase::Failed);
    CHECK(modal.Snapshot().items.front().preparationRevision != 0);
    CHECK_FALSE(modal.Snapshot().items.front().result);
    REQUIRE_FALSE(modal.Snapshot().items.front().diagnostics.empty());
    const auto &failure = modal.Snapshot().items.front().diagnostics.back();
    CHECK(result.ErrorValue().code.Value() == failure.code);
    CHECK(result.ErrorValue().message == failure.message);
    CHECK_FALSE(modal.Snapshot().items.back().result);
    CHECK(storage->capturedRoot.empty());
    CHECK_FALSE(modal.IsImportComplete());
    const auto terminal = operations.SnapshotIfChanged(running->revision);
    REQUIRE(terminal);
    REQUIRE(terminal->operations.size() == 1);
    const auto &record = terminal->operations.front();
    CHECK(record.id == running->operations.front().id);
    CHECK(record.state == OperationState::Failed);
    CHECK(record.phase == "import");
    REQUIRE(record.error);
    CHECK(record.error->code.Value() == failure.code);
    modal.OnClose(ModalCloseReason::Cancelled);
    CHECK_FALSE(operations.SnapshotIfChanged(terminal->revision));
}

TEST_CASE("AssetImportModal propagates operation cancellation through direct and conflict publication", "[native][editor][asset-import]") {
    const Theme::Fonts fonts{};
    JobSystem jobs;
    OperationStore operations{4, 4};
    const ScopedTempDirectory project{"horo-import-commit-cancel"};
    const auto source = project.Path() / "cube.obj";
    const auto target = project.Path() / "Assets/cube.horoasset";
    std::ofstream{source} << "mesh";
    const auto storage = std::make_shared<NativeTestCommitter>(nullptr);
    TestAssetImportModal modal{fonts, jobs, PublishCatalog(BasicContribution()), {.operationStore = &operations, .committer = storage}};
    REQUIRE(modal.BeginImport({source}, project.Path(), {}).HasValue());
    const auto running = operations.SnapshotIfChanged(0);
    REQUIRE(running);
    REQUIRE(running->operations.size() == 1);
    const auto id = running->operations.front().id;
    SECTION("caller cancellation before preparation") {
        CancellationSource caller;
        caller.RequestCancellation();
        REQUIRE(modal.ImportSingleItem(0, caller.Token()).HasError());
        CHECK(storage->capturedRoot.empty());
        CHECK(modal.Snapshot().phase == AssetImportPhase::Cancelled);
        CHECK_FALSE(modal.Snapshot().canCommit);
        const auto terminal = operations.SnapshotIfChanged(running->revision);
        REQUIRE(terminal);
        REQUIRE(terminal->operations.size() == 1);
        CHECK(terminal->operations.front().state == OperationState::Cancelled);
        CHECK(terminal->operations.front().phase == "import");
        return;
    }
    SECTION("operation cancellation when the committer starts") {
        storage->beforeCommit = [&] {
            REQUIRE(operations.RequestCancel(id));
        };
        REQUIRE(modal.ImportSingleItem(0, {}).HasError());
        CHECK_FALSE(std::filesystem::exists(target));
    }
    SECTION("deferred publication observes the caller's cancellation scope") {
        std::filesystem::create_directories(target.parent_path());
        std::ofstream{target} << "original";
        CancellationSource caller;
        REQUIRE(modal.ImportSingleItem(0, caller.Token()).HasValue());
        REQUIRE(modal.HasPendingConflicts());
        REQUIRE(modal.CurrentConflict().snapshotIndex == 0);
        SECTION("cancel before resolving the conflict") {
            caller.RequestCancellation();
            modal.ResolveCurrentConflict(AssetImportModal::ConflictChoice::Overwrite, false);
            CHECK(storage->capturedRoot.empty());
        }
        SECTION("cancel during the deferred commit") {
            storage->beforeCommit = [&] {
                caller.RequestCancellation();
            };
            modal.ResolveCurrentConflict(AssetImportModal::ConflictChoice::Overwrite, false);
            CHECK_FALSE(storage->capturedRoot.empty());
        }
        CHECK_FALSE(modal.HasPendingConflicts());
        std::string contents;
        std::ifstream{target} >> contents;
        CHECK(contents == "original");
    }
    SECTION("operation cancellation while awaiting conflict resolution") {
        std::filesystem::create_directories(target.parent_path());
        std::ofstream{target} << "original";
        REQUIRE(modal.ImportSingleItem(0, {}).HasValue());
        REQUIRE(modal.HasPendingConflicts());
        REQUIRE(operations.RequestCancel(id));
        modal.ResolveCurrentConflict(AssetImportModal::ConflictChoice::Overwrite, false);
        std::string contents;
        std::ifstream{target} >> contents;
        CHECK(contents == "original");
    }
    CHECK_FALSE(modal.IsImportComplete());
    CHECK(modal.Snapshot().phase == AssetImportPhase::Cancelled);
    CHECK_FALSE(modal.Snapshot().canCommit);
    CHECK_FALSE(modal.Snapshot().canCancel);
    const auto terminal = operations.SnapshotIfChanged(running->revision);
    REQUIRE(terminal);
    REQUIRE(terminal->operations.size() == 1);
    const auto &record = terminal->operations.front();
    CHECK(record.id == id);
    CHECK(record.state == OperationState::Cancelled);
    CHECK(record.phase == "commit");
    REQUIRE(record.error);
    CHECK(record.error->code.Value() == "assets.source.cancelled");
    modal.OnClose(ModalCloseReason::Cancelled);
    CHECK_FALSE(operations.SnapshotIfChanged(terminal->revision));
}
