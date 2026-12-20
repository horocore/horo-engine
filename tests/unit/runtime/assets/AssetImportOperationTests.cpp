#include "../../support/AssetImportTestSupport.h"
#include "Horo/Assets/AssetImportMetadata.h"
#include "Horo/Assets/AssetImportOperation.h"
#include "Horo/Assets/AssetImporter.h"
#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Foundation/JobSystem.h"

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {
    using namespace Horo;
    using namespace Horo::Assets;

    TEST_CASE("Captured import metadata decodes the admitted generation with the existing finite schema", "[assets][reimport-source]") {
        const auto decoded =
            DecodeAssetImportMetadata(R"({"schemaVersion":1,"assetId":"00000000-0000-0000-0000-000000000081","assetType":"core.terrain"})");
        REQUIRE(decoded.HasValue());
        CHECK(decoded.Value().assetId == AssetId::Parse("00000000-0000-0000-0000-000000000081").Value());
        CHECK(decoded.Value().assetType.Value() == "core.terrain");
        CHECK(decoded.Value().importerContributionId.empty());
        const std::string prefab = R"({"schemaVersion":1,"assetId":"00000000-0000-0000-0000-000000000081","assetType":"core.prefab"})";
        REQUIRE(DecodeAssetImportMetadata(prefab).HasValue());
        CHECK(DecodeAssetImportMetadata(prefab + '\0' + "{}").HasError());
        CHECK(DecodeAssetImportMetadata("").HasError());
        CHECK(DecodeAssetImportMetadata("{invalid").HasError());
        CHECK(DecodeAssetImportMetadata(std::string(1024 * 1024 + 1, ' ')).HasError());
        CHECK(DecodeAssetImportMetadata(R"({"schemaVersion":2})").HasError());
        CHECK(DecodeAssetImportMetadata(
                  R"({"schemaVersion":4294967297,"assetId":"00000000-0000-0000-0000-000000000081","assetType":"core.terrain"})")
                  .HasError());
    }

    TEST_CASE("Retained numeric import settings require complete finite values", "[assets][reimport-source]") {
        AssetImporterContribution contribution;
        contribution.settings = {{.id = "mode", .kind = ImportSettingKind::Choice, .choices = {{.value = true}}},
                                 {.id = "scale", .kind = ImportSettingKind::Float}};
        const auto valid = ResolveImportSettings(contribution, {{"settings.mode", "0"}, {"settings.scale", "-1.25e2"}});
        REQUIRE(valid.HasValue());
        CHECK(std::get<bool>(valid.Value()[0]));
        CHECK(std::get<double>(valid.Value()[1]) == -125.0);
        for (const auto *invalid : {"0x1", "0.5", "-0", "18446744073709551616"})
            CHECK(ResolveImportSettings(contribution, {{"settings.mode", invalid}}).HasError());
        for (const auto *invalid : {"nan", "inf", "1.0x", "1e", "1e400", ""})
            CHECK(ResolveImportSettings(contribution, {{"settings.scale", invalid}}).HasError());
    }

    using ScopedTempDirectory = Tests::ScopedAssetImportTempDirectory;

    [[nodiscard]] AssetImporterContribution BasicContribution() {
        return Tests::BasicAssetImporterContribution();
    }

    class SettingsCapturingImporter final : public IAssetImporter {
    public:
        [[nodiscard]] Result<PreparedAssetImport> Import(const AssetImportInput &input,
                                                         const CancellationToken & /*cancellation*/) const override {
            receivedSettings = input.settings;
            PreparedAssetImport result;
            result.type = AssetTypeId::Parse("core.mesh").Value();
            return Result<PreparedAssetImport>::Success(std::move(result));
        }

        mutable std::vector<ImportSettingValue> receivedSettings;
    };

    class ReportingImporter final : public IAssetImporter {
    public:
        [[nodiscard]] Result<PreparedAssetImport> Import(const AssetImportInput &input,
                                                         const CancellationToken & /*cancellation*/) const override {
            input.progress.Report(2, 3, "decode");
            auto result = Tests::MakeBasicPreparedAssetImport(input);
            result.diagnostics.push_back({
                .severity = ImportDiagnostic::Severity::Warning,
                .code = "asset.import.warning",
                .message = "source used a compatibility path",
            });
            return Result<PreparedAssetImport>::Success(std::move(result));
        }
    };

    class BlockingReportingImporter final : public IAssetImporter {
    public:
        [[nodiscard]] Result<PreparedAssetImport> Import(const AssetImportInput &input,
                                                         const CancellationToken & /*cancellation*/) const override {
            input.progress.Report(1, 2, "blocked");
            {
                std::unique_lock lock{mutex_};
                providerEntered_ = true;
                changed_.notify_all();
                changed_.wait(lock, [this] {
                    return released_;
                });
            }
            input.progress.Report(2, 2, "done");
            return Result<PreparedAssetImport>::Success(Tests::MakeBasicPreparedAssetImport(input));
        }

        void WaitUntilProviderEntered() const {
            std::unique_lock lock{mutex_};
            changed_.wait(lock, [this] {
                return providerEntered_;
            });
        }

        void Release() {
            const std::scoped_lock lock{mutex_};
            released_ = true;
            changed_.notify_all();
        }

    private:
        mutable std::mutex mutex_;
        mutable std::condition_variable changed_;
        mutable bool providerEntered_{};
        bool released_{};
    };

    [[nodiscard]] AssetImporterContribution SettingsContribution(const std::shared_ptr<SettingsCapturingImporter> &importer) {
        return AssetImporterContribution{
            .contributionId = "test.obj.settings",
            .packageId = "test",
            .moduleId = "test",
            .moduleVersion = "1.0.0",
            .version = "1.0.0",
            .fileExtensions = {"obj"},
            .assetTypes = {AssetTypeId::Parse("core.mesh").Value()},
            .settings =
                {
                    ImportSettingDescriptor{.id = "optimize",
                                            .labelKey = "Optimize",
                                            .descriptionKey = "",
                                            .kind = ImportSettingKind::Boolean,
                                            .defaultValue = false},
                    ImportSettingDescriptor{.id = "quality",
                                            .labelKey = "Quality",
                                            .descriptionKey = "",
                                            .kind = ImportSettingKind::Integer,
                                            .defaultValue = std::int64_t{1}},
                },
            .strategy = importer,
        };
    }

}  // namespace

TEST_CASE("AssetImportOperation Start enters Selecting phase", "[native]") {
    JobSystem jobs;

    const auto catSnapshot = Tests::PublishAssetImporterCatalog(BasicContribution());
    REQUIRE(catSnapshot != nullptr);
    AssetImportOperation operation(jobs, catSnapshot);

    AssetImportRequest request{
        .projectRoot = "test_project",
        .sourceFiles = {"test_project/assets/cube.obj"},
    };

    CancellationToken cancellation;
    auto result = operation.Start(request, cancellation);
    REQUIRE((result.HasValue()));

    const auto &snap = result.Value();
    REQUIRE((snap.phase == AssetImportPhase::Selecting));
    REQUIRE((snap.items.size() == 1));
    REQUIRE((snap.canCancel));
}

TEST_CASE("AssetImportOperation diagnostics for unsupported extension", "[native]") {
    JobSystem jobs;

    AssetImporterCatalog catalog;
    auto catSnapshot = catalog.Publish();
    REQUIRE((catSnapshot.HasValue()));

    AssetImportOperation operation(jobs, catSnapshot.Value());

    AssetImportRequest request{
        .projectRoot = "test_project",
        .sourceFiles = {"test_project/assets/unknown.xyz"},
    };

    CancellationToken cancellation;
    auto result = operation.Start(request, cancellation);
    REQUIRE((result.HasValue()));

    auto &item = result.Value().items[0];
    REQUIRE((!item.diagnostics.empty()));
    REQUIRE((item.diagnostics[0].code == "asset.import.no_importer"));
    REQUIRE(item.preparationError);
    CHECK(item.preparationError->code.Value() == item.diagnostics.front().code);

    const auto importResult = operation.ImportSingleItem(0, cancellation);
    REQUIRE(importResult.HasValue());
    CHECK(importResult.Value().phase == AssetImportPhase::Failed);
    CHECK_FALSE(importResult.Value().canCommit);
    CHECK_FALSE(importResult.Value().canCancel);
}

TEST_CASE("AssetImportOperation honours cancellation", "[native]") {
    JobSystem jobs;

    const auto catSnapshot = Tests::PublishAssetImporterCatalog(BasicContribution());
    REQUIRE(catSnapshot != nullptr);
    AssetImportOperation operation(jobs, catSnapshot);

    CancellationSource cancelSource;
    cancelSource.RequestCancellation();

    AssetImportRequest request{
        .projectRoot = "test_project",
        .sourceFiles = {"test_project/assets/cube.obj"},
    };

    const auto checkCancelled = [](const Result<AssetImportSnapshot> &result) {
        REQUIRE(result.HasError());
        CHECK(result.ErrorValue().code.Value() == "asset.import.cancelled");
        CHECK(result.ErrorValue().domain.Value() == "horo.asset");
        CHECK_FALSE(result.ErrorValue().message.empty());
    };
    checkCancelled(operation.Start(request, cancelSource.Token()));
    const auto started = operation.Start(request, {});
    REQUIRE(started.HasValue());
    checkCancelled(operation.AddFiles(request.sourceFiles, request.projectRoot, cancelSource.Token()));
    CHECK(operation.Snapshot().revision == started.Value().revision);
    checkCancelled(operation.ImportSingleItem(0, cancelSource.Token()));
    CHECK(operation.Snapshot().phase == AssetImportPhase::Cancelled);
    checkCancelled(operation.ImportSingleItem(0, {}));
    REQUIRE(operation.Start(request, {}).HasValue());
    CHECK(operation.Snapshot().phase == AssetImportPhase::Selecting);
}

TEST_CASE("Missing importer catalogs produce typed failures even for a direct item request", "[native][assets][importer]") {
    JobSystem jobs;
    AssetImportOperation operation(jobs, nullptr);
    const auto revision = operation.Snapshot().revision;
    for (const auto &result : {operation.Start({}, {}), operation.AddFiles({}, {}, {}), operation.ImportSingleItem(0, {})}) {
        REQUIRE(result.HasError());
        CHECK(result.ErrorValue().code.Value() == "asset.import.no_importer");
        CHECK(result.ErrorValue().domain.Value() == "horo.asset");
        CHECK_FALSE(result.ErrorValue().message.empty());
    }
    CHECK(operation.Snapshot().revision == revision);
}

TEST_CASE("AssetImportOperation resolves queued importer settings", "[native]") {
    const ScopedTempDirectory temp{"horo-asset-import-settings"};
    const auto sourceFile = temp.Path() / "settings.obj";
    {
        std::ofstream source{sourceFile};
        source << "o settings";
    }

    JobSystem jobs;
    auto importer = std::make_shared<SettingsCapturingImporter>();
    AssetImporterCatalog catalog;
    REQUIRE(catalog.Register(SettingsContribution(importer)).HasValue());
    auto snapshot = catalog.Publish();
    REQUIRE((snapshot.HasValue()));

    AssetImportOperation operation(jobs, snapshot.Value());
    CancellationToken cancellation;
    auto start = operation.Start(
        AssetImportRequest{
            .projectRoot = sourceFile.parent_path(),
            .sourceFiles = {sourceFile},
        },
        cancellation);
    REQUIRE((start.HasValue()));
    REQUIRE((start.Value().items[0].displayName == sourceFile.stem().string()));
    REQUIRE((start.Value().items[0].settings.at("settings.optimize") == "false"));
    REQUIRE((start.Value().items[0].settings.at("settings.quality") == "1"));

    auto configured = operation.SetItemSettings(0, {{"settings.optimize", "true"}, {"settings.quality", "7"}});
    REQUIRE((configured.HasValue()));
    REQUIRE((operation.ImportSingleItem(0, cancellation).HasValue()));
    REQUIRE((importer->receivedSettings.size() == 2));
    REQUIRE((std::get<bool>(importer->receivedSettings[0])));
    REQUIRE((std::get<std::int64_t>(importer->receivedSettings[1]) == 7));
}

TEST_CASE("AssetImportOperation projects importer progress diagnostics and terminal readiness", "[native][assets][importer]") {
    const ScopedTempDirectory temp{"horo-asset-import-progress"};
    const auto sourceFile = temp.Path() / "progress.raw";
    {
        std::ofstream source{sourceFile, std::ios::binary};
        source << "source";
    }

    JobSystem jobs;
    AssetImporterCatalog catalog;
    REQUIRE((catalog
                 .Register(AssetImporterContribution{
                     .contributionId = "test.raw.reporting",
                     .packageId = "test",
                     .moduleId = "test",
                     .moduleVersion = "1.0.0",
                     .version = "1.0.0",
                     .fileExtensions = {"raw"},
                     .assetTypes = {AssetTypeId::Parse("core.mesh").Value()},
                     .strategy = std::make_shared<const ReportingImporter>(),
                 })
                 .HasValue()));
    auto published = catalog.Publish();
    REQUIRE(published.HasValue());

    AssetImportOperation operation{jobs, published.Value()};
    CancellationToken cancellation;
    REQUIRE(operation
                .Start(
                    AssetImportRequest{
                        .projectRoot = sourceFile.parent_path(),
                        .sourceFiles = {sourceFile},
                    },
                    cancellation)
                .HasValue());
    const auto imported = operation.ImportSingleItem(0, cancellation);
    REQUIRE(imported.HasValue());
    CHECK(imported.Value().phase == AssetImportPhase::ReadyToCommit);
    CHECK(imported.Value().canCommit);
    CHECK_FALSE(imported.Value().canCancel);
    const AssetImportItem &item = imported.Value().items.front();
    CHECK(item.progressCompletedUnits == 2);
    CHECK(item.progressTotalUnits == 3);
    CHECK(item.progressMessage == "decode");
    REQUIRE(item.diagnostics.size() == 1);
    CHECK(item.diagnostics.front().code == "asset.import.warning");

    std::error_code error;
    std::filesystem::remove(sourceFile, error);
}

TEST_CASE("AssetImportOperation publishes worker progress and cancellation without data races", "[native][assets][importer]") {
    const ScopedTempDirectory temp{"horo-asset-import-concurrency"};
    const auto sourceFile = temp.Path() / "concurrent.raw";
    {
        std::ofstream source{sourceFile, std::ios::binary};
        source << "source";
    }

    JobSystem jobs;
    auto importer = std::make_shared<BlockingReportingImporter>();
    AssetImporterCatalog catalog;
    REQUIRE(catalog
                .Register(AssetImporterContribution{
                    .contributionId = "test.raw.concurrent",
                    .packageId = "test",
                    .moduleId = "test",
                    .moduleVersion = "1.0.0",
                    .version = "1.0.0",
                    .fileExtensions = {"raw"},
                    .assetTypes = {AssetTypeId::Parse("core.mesh").Value()},
                    .strategy = importer,
                })
                .HasValue());
    auto published = catalog.Publish();
    REQUIRE(published.HasValue());

    AssetImportOperation operation{jobs, published.Value()};
    CancellationToken cancellation;
    REQUIRE(operation.Start({.projectRoot = temp.Path(), .sourceFiles = {sourceFile}}, cancellation).HasValue());
    std::optional<Result<AssetImportSnapshot>> importResult;
    std::thread worker{[&] {
        importResult = operation.ImportSingleItem(0, cancellation);
    }};

    importer->WaitUntilProviderEntered();
    const auto progress = operation.Snapshot();
    CHECK(progress.items.front().progressCompletedUnits == 1);
    CHECK(progress.items.front().progressTotalUnits == 2);
    CHECK(progress.items.front().progressMessage == "blocked");
    operation.Cancel();
    CHECK(operation.Snapshot().phase == AssetImportPhase::Cancelled);
    importer->Release();
    worker.join();
    REQUIRE(importResult.has_value());
    CHECK(importResult->HasError());
}

TEST_CASE("Importer exceptions fail the item without exposing provider text and permit retry", "[native][assets][exception]") {
    struct FaultingImporter final : IAssetImporter {
        bool fail{true};
        bool foreign{};

        Result<PreparedAssetImport> Import(const AssetImportInput &input, const CancellationToken &) const override {
            if (!fail)
                return Result<PreparedAssetImport>::Success(Tests::MakeBasicPreparedAssetImport(input));
            if (foreign)
                throw 42;
            throw std::runtime_error{"private-importer-detail"};
        }
    };

    const ScopedTempDirectory temp{"asset-import-throw"};
    const auto source = temp.Path() / "throw.obj";
    std::ofstream{source} << "source";
    auto importer = std::make_shared<FaultingImporter>();
    SECTION("foreign exception") {
        importer->foreign = true;
    }
    SECTION("standard exception") {}
    auto contribution = BasicContribution();
    contribution.strategy = importer;
    JobSystem jobs;
    AssetImportOperation operation{jobs, Tests::PublishAssetImporterCatalog(std::move(contribution))};
    const AssetImportRequest request{.projectRoot = temp.Path(), .sourceFiles = {source}};
    REQUIRE(operation.Start(request, {}).HasValue());
    const auto failed = operation.ImportSingleItem(0, {});
    REQUIRE(failed.HasValue());
    CHECK(failed.Value().phase == AssetImportPhase::Failed);
    CHECK_FALSE(failed.Value().canCommit);
    const auto &item = failed.Value().items.front();
    CHECK_FALSE(item.result);
    REQUIRE(item.diagnostics.size() == 1);
    CHECK(item.diagnostics.front().code == "asset.import.provider_failed");
    CHECK(item.diagnostics.front().message.find("private-importer-detail") == std::string::npos);
    REQUIRE(item.preparationError);
    CHECK(item.preparationError->message == item.diagnostics.front().message);
    CHECK(operation.SetItemSettings(0, item.settings).Value().items.front().preparationError == item.preparationError);
    const auto edited = operation.SetItemSettings(0, {{"settings.optimize", "true"}});
    REQUIRE(edited.HasValue());
    CHECK_FALSE(edited.Value().items.front().preparationError);
    CHECK(edited.Value().items.front().diagnostics.empty());
    REQUIRE(operation.SetItemSettings(0, item.settings).HasValue());
    REQUIRE(operation.ImportSingleItem(0, {}).Value().items.front().preparationError);
    importer->fail = false;
    const auto retried = operation.ImportSingleItem(0, {});
    REQUIRE(retried.HasValue());
    CHECK(retried.Value().canCommit);
    CHECK_FALSE(retried.Value().items.front().preparationError);
    CHECK(retried.Value().items.front().diagnostics.empty());
    CHECK(item.preparationError->code.Value() == "asset.import.provider_failed");
}

TEST_CASE("Settings replacement invalidates only the affected prepared item and its source evidence", "[native][assets][revision]") {
    const ScopedTempDirectory temp{"asset-import-settings-replace"};
    const auto first = temp.Path() / "a.obj";
    const auto second = temp.Path() / "b.obj";
    std::ofstream{first} << "first";
    std::ofstream{second} << "second";
    JobSystem jobs;
    auto importer = std::make_shared<SettingsCapturingImporter>();
    AssetImportOperation operation{jobs, Tests::PublishAssetImporterCatalog(SettingsContribution(importer))};
    REQUIRE(operation.Start({.projectRoot = temp.Path(), .sourceFiles = {first}}, {}).HasValue());
    const auto prepared = operation.ImportSingleItem(0, {}).Value();
    REQUIRE(prepared.canCommit);
    const auto unchanged = operation.SetItemSettings(0, prepared.items.front().settings).Value();
    CHECK(unchanged.canCommit);
    CHECK(unchanged.revision == prepared.revision);
    const auto appended = operation.AddFiles({second}, temp.Path(), {}).Value();
    CHECK_FALSE(appended.canCommit);
    CHECK(appended.canCancel);
    CHECK(appended.phase == AssetImportPhase::Selecting);
    REQUIRE(operation.ImportSingleItem(1, {}).Value().canCommit);
    auto settings = prepared.items.front().settings;
    settings["settings.quality"] = "9";
    const auto changed = operation.SetItemSettings(0, settings).Value();
    CHECK_FALSE(changed.canCommit);
    CHECK(changed.canCancel);
    CHECK(changed.phase == AssetImportPhase::Selecting);
    CHECK_FALSE(changed.items.front().result);
    CHECK_FALSE(changed.items.front().resolvedType);
    CHECK(changed.items.front().sourceHash.empty());
    CHECK(changed.items.front().sourceByteSize == 0);
    CHECK(changed.items.back().result.has_value());
    const auto fresh = operation.ImportSingleItem(0, {}).Value();
    REQUIRE(fresh.canCommit);
    CHECK(std::get<std::int64_t>(importer->receivedSettings.at(1)) == 9);
}

TEST_CASE("An in-flight importer cannot revive previous settings even after an ABA edit", "[native][assets][revision]") {
    const ScopedTempDirectory temp{"asset-import-settings-pending"};
    const auto source = temp.Path() / "test.obj";
    std::ofstream{source} << "source";
    auto importer = std::make_shared<BlockingReportingImporter>();
    auto contribution = SettingsContribution(std::make_shared<SettingsCapturingImporter>());
    contribution.strategy = importer;
    JobSystem jobs;
    AssetImportOperation operation{jobs, Tests::PublishAssetImporterCatalog(std::move(contribution))};
    const auto initial = operation.Start({.projectRoot = temp.Path(), .sourceFiles = {source}}, {}).Value();
    auto settings = initial.items.front().settings;
    settings["settings.quality"] = "9";
    std::optional<Result<AssetImportSnapshot>> late;
    std::thread worker{[&] {
        late = operation.ImportSingleItem(0, {});
    }};
    importer->WaitUntilProviderEntered();
    const auto replaced = operation.SetItemSettings(0, settings);
    const auto restored = operation.SetItemSettings(0, initial.items.front().settings);
    importer->Release();
    worker.join();
    REQUIRE(replaced.HasValue());
    REQUIRE(restored.HasValue());
    REQUIRE(late->HasError());
    CHECK(late->ErrorValue().code.Value() == "asset.import.superseded");
    const auto snapshot = operation.Snapshot();
    CHECK(snapshot.revision == restored.Value().revision);
    CHECK(snapshot.items.front().progressMessage.empty());
    CHECK_FALSE(snapshot.items.front().result);
    CHECK_FALSE(snapshot.canCommit);
    CHECK(operation.ImportSingleItem(0, {}).Value().canCommit);
}

TEST_CASE("Cancellation during a sibling import permanently revokes queued progress and results", "[native][assets][revision]") {
    const ScopedTempDirectory temp{"asset-import-cancel-sibling"};
    const auto source = temp.Path() / "item.obj";
    std::ofstream{source} << "source";
    auto importer = std::make_shared<BlockingReportingImporter>();
    auto contribution = BasicContribution();
    contribution.strategy = importer;
    JobSystem jobs;
    AssetImportOperation operation{jobs, Tests::PublishAssetImporterCatalog(std::move(contribution))};
    const AssetImportRequest request{.projectRoot = temp.Path(), .sourceFiles = {source, source}};
    REQUIRE(operation.Start(request, {}).HasValue());
    std::optional<Result<AssetImportSnapshot>> late;
    std::thread worker{[&] {
        late = operation.ImportSingleItem(0, {});
    }};
    importer->WaitUntilProviderEntered();
    CancellationSource stop;
    stop.RequestCancellation();
    const auto rejected = operation.ImportSingleItem(1, stop.Token());
    const auto cancelled = operation.Snapshot();
    importer->Release();
    worker.join();
    REQUIRE(rejected.HasError());
    REQUIRE(late->HasError());
    operation.Cancel();
    CHECK(operation.AddFiles({source}, temp.Path(), {}).HasError());
    CHECK(operation.SetItemSettings(0, {}).HasError());
    const auto final = operation.Snapshot();
    CHECK(final.phase == AssetImportPhase::Cancelled);
    CHECK(final.revision == cancelled.revision);
    CHECK_FALSE(final.items.front().result);
    CHECK(final.items.front().progressMessage == "blocked");
    REQUIRE(operation.Start(request, {}).HasValue());
    CHECK(operation.ImportSingleItem(0, {}).Value().items.front().result.has_value());
}
