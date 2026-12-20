#include "Horo/Assets/AssetErrorDomain.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Foundation/OperationStore.h"
#include "NativeCacheFiles.h"
#include "RecordingImmutableFiles.h"
#include "assets/AssetCookServiceFixture.h"

#include <stdexcept>

using namespace Horo;
using namespace Horo::Assets;
using namespace Horo::Assets::ServiceTestSupport;

TEST_CASE("AssetCook prepared activity rejects other stores and retains its original cancellation", "[native]") {
    OperationStore owner{1, 2};
    OperationStore other{1, 2};
    BuildOutputStore output{4};
    JobSystem jobs;
    AssetCookService service{jobs, {}};
    AssetCookRequest request{.buildOutputStore = &output, .operationStore = &owner};
    CancellationSource cancellation;
    auto activity = AssetCookActivity::Begin(request, cancellation.Token(), "Cook project", "capture");
    REQUIRE(activity.HasValue());

    SECTION("Cancellation before prepared inputs are admitted terminates the same operation") {
        cancellation.RequestCancellation();
        const auto cooked = service.CookPrepared(request, std::move(activity).Value());
        REQUIRE(cooked.HasError());
        CHECK(cooked.ErrorValue().code.Value() == CookErrors::Cancelled.code.Value());
        const auto snapshot = owner.SnapshotIfChanged(0);
        REQUIRE(snapshot);
        REQUIRE(snapshot->operations.size() == 1);
        CHECK(snapshot->operations.front().state == OperationState::Cancelled);
    }
    SECTION("An activity never projects into a different operation store") {
        request.operationStore = &other;
        const auto cooked = service.CookPrepared(request, std::move(activity).Value());
        REQUIRE(cooked.HasError());
        CHECK(cooked.ErrorValue().code.Value() == CookErrors::OperationAdmissionFailed.code.Value());
        const auto snapshot = owner.SnapshotIfChanged(0);
        REQUIRE(snapshot);
        REQUIRE(snapshot->operations.size() == 1);
        CHECK(snapshot->operations.front().state == OperationState::Failed);
        CHECK_FALSE(other.SnapshotIfChanged(0).has_value());
    }
}

TEST_CASE("AssetCookService publishes cache hits as cached scoped results", "[native]") {
    TestProject project;
    TempDir cacheDir;
    TempDir cookedDir;
    JobSystem jobs;

    AssetRegistry registry;
    const auto sourcePath = ProjectPath::Parse("assets/test_mesh.fbx");
    const auto metadataPath = ProjectPath::Parse("assets/test_mesh.fbx.horo");
    REQUIRE(sourcePath.HasValue());
    REQUIRE(metadataPath.HasValue());
    const AssetRegistryBuildReport registryBuild = registry.Publish({AssetRecord{.id = Id("00000000-0000-0000-0000-0000000000a1"),
                                                                                 .type = Type("core.mesh"),
                                                                                 .sourcePath = sourcePath.Value(),
                                                                                 .metadataPath = metadataPath.Value()}});
    REQUIRE((registryBuild.status == AssetRegistryBuildStatus::Complete));

    CookerCatalog catalog;
    REQUIRE((RegisterHeadlessMeshCooker(catalog).HasValue()));
    const auto catalogSnapshot = catalog.Publish();
    REQUIRE(catalogSnapshot.HasValue());
    AssetCookService service(jobs, catalogSnapshot.Value());
    BuildOutputStore buildOutput{16};
    AssetCookRequest request{
        .sourceRoot = project.dir.path,
        .cacheFiles = Horo::TestSupport::NativeCacheFiles(cacheDir.path),
        .cookedRoot = cookedDir.path,
        .registry = registry.Snapshot(),
        .target = Target("headless-null"),
        .buildOutputStore = &buildOutput,
    };
    Horo::Assets::CookPublicationTestSupport::ConfigureNativeCookPublication(request);
    CancellationToken cancellation;

    REQUIRE(service.Cook(request, cancellation).HasValue());
    const auto firstSnapshot = buildOutput.SnapshotIfChanged(0);
    REQUIRE(firstSnapshot.has_value());
    REQUIRE(service.Cook(request, cancellation).HasValue());
    const auto secondSnapshot = buildOutput.SnapshotIfChanged(firstSnapshot->revision);
    REQUIRE(secondSnapshot.has_value());
    AssertCachedCookOutput(*firstSnapshot, *secondSnapshot, project.sourceFile);
}

TEST_CASE("AssetCookService isolates cache entries by exact strategy settings", "[native]") {
    TestProject project;
    TempDir cacheDir;
    TempDir cookedDir;
    JobSystem jobs;
    AssetRegistry registry;
    REQUIRE(registry.Publish({TestMeshRecord()}).status == AssetRegistryBuildStatus::Complete);

    const auto target = Target("headless-null");
    AssetCookRequest request{
        .sourceRoot = project.dir.path,
        .cacheFiles = Horo::TestSupport::NativeCacheFiles(cacheDir.path),
        .cookedRoot = cookedDir.path,
        .registry = registry.Snapshot(),
        .target = target,
    };
    Horo::Assets::CookPublicationTestSupport::ConfigureNativeCookPublication(request);
    const auto cookWithSetting = [&](const std::uint8_t setting) {
        CookerCatalog catalog;
        REQUIRE(catalog
                    .Register(CookerContribution{
                        .contributionId = "test.settings-cooker",
                        .assetType = Type("core.mesh"),
                        .targets = {target},
                        .strategy = std::make_shared<const SettingsCooker>(setting),
                    })
                    .HasValue());
        auto snapshot = catalog.Publish();
        REQUIRE(snapshot.HasValue());
        AssetCookService service(jobs, snapshot.Value());
        return service.Cook(request, CancellationToken{});
    };

    auto first = cookWithSetting(1);
    REQUIRE(first.HasValue());
    CHECK(first.Value().cookedAssets == 1);
    auto different = cookWithSetting(2);
    REQUIRE(different.HasValue());
    CHECK(different.Value().cookedAssets == 1);
    CHECK(different.Value().cacheHits == 0);
    auto sameAgain = cookWithSetting(2);
    REQUIRE(sameAgain.HasValue());
    CHECK(sameAgain.Value().cookedAssets == 0);
    CHECK(sameAgain.Value().cacheHits == 1);
    jobs.Shutdown(ShutdownPolicy::Drain);
}

TEST_CASE("AssetCookService reports source admission failures with navigable diagnostics", "[native]") {
    TestProject project;
    TempDir cacheDir;
    TempDir cookedDir;
    JobSystem jobs;
    AssetRegistry registry;
    REQUIRE(registry.Publish({TestMeshRecord()}).status == AssetRegistryBuildStatus::Complete);
    CookerCatalog catalog;
    const auto catalogSnapshot = catalog.Publish();
    REQUIRE(catalogSnapshot.HasValue());
    AssetCookService service(jobs, catalogSnapshot.Value());
    BuildOutputStore output{8};
    OperationStore operations{4, 4};
    AssetCookRequest request{.sourceRoot = project.dir.path,
                             .cacheFiles = Horo::TestSupport::NativeCacheFiles(cacheDir.path),
                             .cookedRoot = cookedDir.path,
                             .registry = registry.Snapshot(),
                             .target = Target("headless-null"),
                             .buildOutputStore = &output,
                             .operationStore = &operations};
    Horo::Assets::CookPublicationTestSupport::ConfigureNativeCookPublication(request);
    CancellationToken cancellation;

    const auto result = service.Cook(request, cancellation);
    REQUIRE(result.HasError());
    REQUIRE(result.ErrorValue().code.Value() == "asset.cook.cooker_missing");
    CHECK(result.ErrorValue().domain.Value() == AssetErrorDomain().id.Value());
    const auto snapshot = output.SnapshotIfChanged(0);
    REQUIRE(snapshot.has_value());
    REQUIRE(snapshot->records.size() == 3);
    REQUIRE(snapshot->records[1].code.Value() == "asset.cook.cooker_missing");
    REQUIRE(snapshot->records[1].source.has_value());
    REQUIRE(snapshot->records[1].source->absolutePath == project.sourceFile.string());
    REQUIRE(snapshot->records[1].result == BuildOutputResult::Failed);
    REQUIRE(snapshot->records[2].result == BuildOutputResult::Failed);
}

TEST_CASE("AssetCookService reports unreadable source paths without publishing a generation", "[native]") {
    TestProject project;
    TempDir cacheDir;
    TempDir cookedDir;
    JobSystem jobs;
    AssetRegistry registry;
    REQUIRE(registry.Publish({TestMeshRecord()}).status == AssetRegistryBuildStatus::Complete);
    CookerCatalog catalog;
    REQUIRE(RegisterHeadlessMeshCooker(catalog).HasValue());
    const auto catalogSnapshot = catalog.Publish();
    REQUIRE(catalogSnapshot.HasValue());
    AssetCookService service(jobs, catalogSnapshot.Value());
    BuildOutputStore output{8};
    AssetCookRequest request{.sourceRoot = project.dir.path,
                             .cacheFiles = Horo::TestSupport::NativeCacheFiles(cacheDir.path),
                             .cookedRoot = cookedDir.path,
                             .registry = registry.Snapshot(),
                             .target = Target("headless-null"),
                             .buildOutputStore = &output};
    Horo::Assets::CookPublicationTestSupport::ConfigureNativeCookPublication(request);
    REQUIRE(std::filesystem::remove(project.sourceFile));
    CancellationToken cancellation;

    const auto result = service.Cook(request, cancellation);
    REQUIRE(result.HasError());
    const auto snapshot = output.SnapshotIfChanged(0);
    REQUIRE(snapshot.has_value());
    REQUIRE(snapshot->records.size() == 3);
    REQUIRE(snapshot->records[1].code.Value() == result.ErrorValue().code.Value());
    REQUIRE(snapshot->records[1].source.has_value());
    REQUIRE(snapshot->records[1].source->absolutePath == project.sourceFile.string());
    REQUIRE_FALSE(std::filesystem::exists(cookedDir.path / "current.json"));
}

TEST_CASE("AssetCookService rejects cook when operation admission is full", "[native]") {
    TestProject project;
    TempDir cacheDir;
    TempDir cookedDir;
    JobSystem jobs;
    AssetRegistry registry;
    CookerCatalog catalog;
    REQUIRE(RegisterHeadlessMeshCooker(catalog).HasValue());
    const auto catalogSnapshot = catalog.Publish();
    REQUIRE(catalogSnapshot.HasValue());
    AssetCookService service(jobs, catalogSnapshot.Value());
    BuildOutputStore output{8};
    OperationStore operations{1, 4};
    const auto occupied = operations.Begin(OperationDescriptor{.kind = OperationKind::Cook, .title = "Other cook"});
    REQUIRE(occupied.has_value());
    AssetCookRequest request{.sourceRoot = project.dir.path,
                             .cacheFiles = Horo::TestSupport::NativeCacheFiles(cacheDir.path),
                             .cookedRoot = cookedDir.path,
                             .registry = registry.Snapshot(),
                             .target = Target("headless-null"),
                             .buildOutputStore = &output,
                             .operationStore = &operations};
    Horo::Assets::CookPublicationTestSupport::ConfigureNativeCookPublication(request);
    CancellationToken cancellation;

    const auto result = service.Cook(request, cancellation);
    REQUIRE(result.HasError());
    REQUIRE(result.ErrorValue().code.Value() == "asset.cook.operation_admission_failed");
    REQUIRE_FALSE(output.SnapshotIfChanged(0).has_value());
    REQUIRE_FALSE(std::filesystem::exists(cookedDir.path / "current.json"));
}

TEST_CASE("Cook projects storage cancellation with its original identity and no published generation", "[cache][authority]") {
    TestProject project;
    TempDir cooked;
    JobSystem jobs;
    CookerCatalog catalog;
    REQUIRE(RegisterHeadlessMeshCooker(catalog).HasValue());
    AssetCookService service{jobs, catalog.Publish().Value()};
    AssetRegistry registry;
    REQUIRE(registry.Publish({TestMeshRecord()}).status == AssetRegistryBuildStatus::Complete);
    auto cache = std::make_shared<Horo::TestSupport::RecordingImmutableFiles>();
    cache->loadError = MakeError(FileStorageErrors::Cancelled);
    OperationStore operations{4, 4};
    BuildOutputStore output{16};
    AssetCookRequest request{.sourceRoot = project.dir.path,
                             .cacheFiles = cache,
                             .cookedRoot = cooked.path,
                             .registry = registry.Snapshot(),
                             .target = Target("headless-null"),
                             .buildOutputStore = &output,
                             .operationStore = &operations};
    Horo::Assets::CookPublicationTestSupport::ConfigureNativeCookPublication(request);
    const auto result = service.Cook(request, {});
    REQUIRE(result.HasError());
    CHECK(result.ErrorValue().code.Value() == FileStorageErrors::Cancelled.code.Value());
    const auto snapshot = operations.SnapshotIfChanged(0);
    REQUIRE(snapshot);
    REQUIRE(snapshot->operations.size() == 1);
    CHECK(snapshot->operations.front().state == OperationState::Cancelled);
    const auto records = output.SnapshotIfChanged(0);
    REQUIRE(records);
    CHECK(records->records.back().result == BuildOutputResult::Cancelled);
    CHECK(cache->stores == 0);
    CHECK_FALSE(std::filesystem::exists(cooked.path / "current.json"));
}

TEST_CASE("Cooker exceptions retain source navigation without publishing private provider text", "[native][assets][exception]") {
    struct FaultingCooker final : ICookerStrategy {
        bool foreign{};

        Result<CookOutputSink> Cook(const CookSourceView &, const CancellationToken &) const override {
            if (foreign)
                throw 42;
            throw std::runtime_error{"private-cooker-detail"};
        }
    };

    TestProject project;
    TempDir cacheDir;
    TempDir cookedDir;
    JobSystem jobs;
    AssetRegistry registry;
    REQUIRE(registry.Publish({TestMeshRecord()}).status == AssetRegistryBuildStatus::Complete);
    const auto target = Target("headless-null");
    auto cooker = std::make_shared<FaultingCooker>();
    SECTION("foreign exception") {
        cooker->foreign = true;
    }
    SECTION("standard exception") {}
    CookerCatalog catalog;
    REQUIRE(catalog.Register({"test.exception", Type("core.mesh"), {target}, cooker}).HasValue());
    AssetCookService service{jobs, catalog.Publish().Value()};
    BuildOutputStore output{8};
    AssetCookRequest request{.sourceRoot = project.dir.path,
                             .cacheFiles = Horo::TestSupport::NativeCacheFiles(cacheDir.path),
                             .cookedRoot = cookedDir.path,
                             .registry = registry.Snapshot(),
                             .target = target,
                             .buildOutputStore = &output};
    CookPublicationTestSupport::ConfigureNativeCookPublication(request);
    const auto result = service.Cook(request, {});
    REQUIRE(result.HasError());
    CHECK(result.ErrorValue().message.find("private-cooker-detail") == std::string::npos);
    CHECK_FALSE(std::filesystem::exists(cookedDir.path / "current.json"));
    const auto snapshot = output.SnapshotIfChanged(0);
    REQUIRE(snapshot);
    bool found{};
    for (const auto &record : snapshot->records) {
        CHECK(record.message.find("private-cooker-detail") == std::string::npos);
        if (record.code.Value() == "asset.cook.cooker_failed" && record.source) {
            found = true;
            CHECK(record.source->absolutePath == project.sourceFile.string());
        }
    }
    CHECK(found);
}

TEST_CASE("Cached payload validator exceptions preserve the current generation and report the owning asset",
          "[native][assets][exception][cache]") {
    struct Validator final : ICookerStrategy {
        enum class Fault {
            None,
            Standard,
            Foreign
        };
        Fault fault{Fault::None};

        Result<CookOutputSink> Cook(const CookSourceView &, const CancellationToken &) const override {
            return Result<CookOutputSink>::Success(CookOutputSink{.payload = {1}});
        }

        Result<void> ValidateCookedPayload(const CookSourceView &, std::span<const std::uint8_t>) const override {
            if (fault == Fault::Foreign)
                throw 42;
            if (fault == Fault::Standard)
                throw std::runtime_error{"private-validator-detail"};
            return Result<void>::Success();
        }
    };

    TestProject project;
    TempDir cache;
    TempDir cooked;
    JobSystem jobs;
    AssetRegistry registry;
    REQUIRE(registry.Publish({TestMeshRecord()}).status == AssetRegistryBuildStatus::Complete);
    const auto target = Target("headless-null");
    const auto validator = std::make_shared<Validator>();
    CookerCatalog catalog;
    REQUIRE(catalog.Register({"test.validator", Type("core.mesh"), {target}, validator}).HasValue());
    AssetCookService service{jobs, catalog.Publish().Value()};
    AssetCookRequest request{.sourceRoot = project.dir.path,
                             .cacheFiles = Horo::TestSupport::NativeCacheFiles(cache.path),
                             .cookedRoot = cooked.path,
                             .registry = registry.Snapshot(),
                             .target = target};
    CookPublicationTestSupport::ConfigureNativeCookPublication(request);
    const auto first = service.Cook(request, {});
    REQUIRE(first.HasValue());
    REQUIRE(first.Value().cookedAssets == 1);

    OperationStore operations{4, 4};
    BuildOutputStore output{16};
    request.operationStore = &operations;
    request.buildOutputStore = &output;
    SECTION("foreign exception") {
        validator->fault = Validator::Fault::Foreign;
    }
    SECTION("standard exception") {
        validator->fault = Validator::Fault::Standard;
    }
    const auto rejected = service.Cook(request, {});
    REQUIRE(rejected.HasError());
    CHECK(rejected.ErrorValue().code.Value() == "asset.cook.cooker_failed");
    CHECK(rejected.ErrorValue().message.find("private-validator-detail") == std::string::npos);
    const auto snapshot = operations.SnapshotIfChanged(0);
    REQUIRE(snapshot);
    REQUIRE(snapshot->operations.size() == 1);
    CHECK(snapshot->operations.front().state == OperationState::Failed);
    const auto records = output.SnapshotIfChanged(0);
    REQUIRE(records);
    bool located{};
    for (const auto &record : records->records) {
        CHECK(record.message.find("private-validator-detail") == std::string::npos);
        if (record.stage == "cache_check" && record.code.Value() == "asset.cook.cooker_failed" && record.source) {
            located = true;
            CHECK(record.source->absolutePath == project.sourceFile.string());
            CHECK(record.result == BuildOutputResult::Failed);
        }
    }
    CHECK(located);
    const auto current = ResolveCurrentCookGeneration(NativeDurableFileSystem{}, cooked.path);
    REQUIRE(current.HasValue());
    CHECK(current.Value().manifestDigest == first.Value().generation.manifestDigest);
    validator->fault = Validator::Fault::None;
    const auto retry = service.Cook(request, {});
    REQUIRE(retry.HasValue());
    CHECK(retry.Value().cacheHits == 1);
}
