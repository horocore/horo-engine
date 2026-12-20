#include "Horo/Application/ProjectAssetImportCommitter.h"
#include "Horo/Application/TerrainAuthoringCook.h"
#include "Horo/Assets/AssetCookOutput.h"
#include "Horo/Assets/AssetCookService.h"
#include "Horo/Assets/AssetSourcePublication.h"
#include "Horo/Foundation/OperationStore.h"
#include "NativeCacheFiles.h"
#include "OwnedTestDirectory.h"
#include "TerrainAuthoringCookInternal.h"
#include "TerrainAuthoringCookTestSupport.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <semaphore>
#include <thread>

using namespace Horo;
using namespace Horo::Application;
using namespace Horo::Terrain;
using namespace Horo::Application::TerrainCookTestSupport;

namespace {
    /** @brief Bounds every length before slicing the independently verified Assets artifact. */
    struct BundleReader final {
        std::span<const std::uint8_t> bytes;
        std::size_t at{72};

        std::uint64_t U64() {
            REQUIRE(at <= bytes.size());
            REQUIRE(bytes.size() - at >= 8);
            std::uint64_t value{};
            for (std::size_t i = 0; i < 8; ++i)
                value |= std::uint64_t{bytes[at++]} << (8 * i);
            return value;
        }

        std::span<const std::uint8_t> Payload() {
            const auto size = U64();
            REQUIRE(size <= bytes.size() - at);
            const auto payload = bytes.subspan(at, static_cast<std::size_t>(size));
            at += size;
            return payload;
        }
    };

    void CheckGeometry(CookProject &project, const Assets::AssetCookReport &report) {
        const auto contents = Assets::ReadCookGenerationContents(project.files, report.generation, 4 * 1024 * 1024, project.profile.assets);
        REQUIRE(contents.HasValue());
        REQUIRE(contents.Value().artifacts.size() == 1);
        const auto artifact = Assets::DecodeCookedArtifact(contents.Value().artifacts.front(), project.profile.assets);
        REQUIRE(artifact.HasValue());
        REQUIRE(artifact.Value().id == Asset(1));
        const auto &payload = artifact.Value().payload;
        REQUIRE(payload.size() >= 104);
        REQUIRE(std::string_view(reinterpret_cast<const char *>(payload.data()), 4) == "HTAB");
        const auto body = std::span(payload).first(payload.size() - 32);
        const auto digest = ComputeSha256(std::as_bytes(body));
        CHECK(std::ranges::equal(digest.bytes, std::span(payload).last(32)));
        auto expected = CookTerrainSourceArtifacts(project.source.source, project.profile.artifacts, {}, {});
        REQUIRE(expected.HasValue());
        BundleReader reader{body};
        CHECK(std::ranges::equal(reader.Payload(), expected.Value().Manifest()));
        REQUIRE(reader.U64() == expected.Value().Tiles().tiles.size());
        for (const auto &tile : expected.Value().Tiles().tiles)
            CHECK(std::ranges::equal(reader.Payload(), tile.payload));
        REQUIRE(reader.U64() == 3);
        REQUIRE(expected.Value().Artifacts().size() == 3);
        for (const auto &role : expected.Value().Artifacts()) {
            const auto bytes = reader.Payload();
            CHECK(std::ranges::equal(bytes, role.payload));
            CHECK(VerifyTerrainSourceArtifactPayload(bytes, role.digest).HasValue());
        }
        CHECK(reader.U64() == 0);  // No authored foliage is present in this fixture.
        CHECK(reader.at == body.size());
    }
}  // namespace

TEST_CASE("Terrain cook host publishes real three-role geometry and reuses the exact source cache", "[terrain][cook-host]") {
    CookProject project;
    const auto first = project.Cook();
    CHECK(first.cookedAssets == 1);
    CHECK(first.cacheHits == 0);
    CheckGeometry(project, first);
    const auto second = project.Cook();
    CHECK(second.cookedAssets == 0);
    CHECK(second.cacheHits == 1);
    CheckGeometry(project, second);
}

TEST_CASE("Terrain cook rechecks project geometry limits before reusing a cached source", "[terrain][cook-host]") {
    CookProject project;
    project.profile.artifacts.tiles.interiorQuads = 4;
    project.profile.artifacts.tiles.lodLevels = 2;
    const auto prior = project.Cook();
    auto request = project.Request();
    auto configuration = request.profile.configuration.Data();
    configuration.limits = GetTerrainTierProfile(TerrainFeatureTier::Baseline).Value().limits;
    configuration.limits.maximumSamplesPerAxis = 9;
    configuration.limits.maximumTileInteriorQuads = 4;
    configuration.limits.maximumLodLevels = 2;

    project.profile.configuration = TerrainConfigurationSnapshot::Create(configuration).Value();
    const auto cached = project.Cook();
    CHECK(cached.cacheHits == 1);
    CHECK(cached.generation.generationRoot == prior.generation.generationRoot);

    const auto *expected = &TerrainTileCookErrors::InvalidProfile;
    SECTION("one sample over the project axis limit") {
        configuration.limits.maximumSamplesPerAxis = 8;
        expected = &TerrainTileCookErrors::LimitExceeded;
    }
    SECTION("tile geometry exceeds the project limit") {
        configuration.limits.maximumTileInteriorQuads = 2;
    }
    SECTION("LOD count exceeds the project limit") {
        configuration.limits.maximumLodLevels = 1;
    }
    SECTION("tile budget exceeds the project limit") {
        --configuration.limits.maximumActiveTerrainTiles;
    }
    SECTION("staging budget exceeds the project limit") {
        --configuration.limits.maximumStagingBytes;
    }
    SECTION("work budget exceeds the project limit") {
        --configuration.limits.maximumWorkItems;
    }
    SECTION("tile tier disagrees with the captured project tier") {
        request.profile.artifacts.tiles.tier = TerrainFeatureTier::Baseline;
    }
    request.profile.configuration = TerrainConfigurationSnapshot::Create(configuration).Value();
    REQUIRE(project.host->Start(request).HasValue());
    project.AwaitTerminal();
    const auto completed = project.Completion();
    REQUIRE(completed.result.HasError());
    CHECK(completed.result.ErrorValue().code.Value() == expected->code.Value());
    const auto current = Assets::ResolveCurrentCookGeneration(project.files, request.cookedRoot, project.profile.assets);
    REQUIRE(current.HasValue());
    CHECK(current.Value().manifestDigest == prior.generation.manifestDigest);
    CHECK(current.Value().generationRoot == prior.generation.generationRoot);
}

TEST_CASE("Terrain cook completion remains owned until consumed and survives explicit drain", "[terrain][cook-host]") {
    CookProject project;
    const auto request = project.Request();
    REQUIRE(project.host->Start(request).HasValue());
    project.AwaitTerminal();
    const auto busy = project.host->Start(request);
    REQUIRE(busy.HasError());
    CHECK(busy.ErrorValue().code.Value() == TerrainAuthoringCookErrors::Busy.code.Value());
    project.host->Drain();
    const auto closed = project.host->Start(request);
    REQUIRE(closed.HasError());
    CHECK(closed.ErrorValue().code.Value() == TerrainAuthoringCookErrors::Closed.code.Value());
    auto completed = project.host->Poll();
    REQUIRE(completed.has_value());
    CHECK(completed->fence == request.fence);
    REQUIRE(completed->result.HasValue());
    CheckGeometry(project, completed->result.Value());
    CHECK_FALSE(project.host->Poll().has_value());
}

TEST_CASE("Idle terrain cook hosts drain safely during control thread startup", "[terrain][cook-host]") {
    CookProject project;
    const auto environment = project.Environment();
    for (int attempt = 0; attempt < 64; ++attempt) {
        auto host = TerrainAuthoringCookHost::Create(environment);
        REQUIRE(host.HasValue());
        host.Value()->Drain();
        CHECK_FALSE(host.Value()->IsRunning());
        CHECK_FALSE(host.Value()->Poll().has_value());
    }
}

TEST_CASE("Terrain cook retirement cancels pending publication and drain preserves its receipt", "[terrain][cook-host]") {
    CookProject project;
    const auto prior = project.Cook();
    const std::array updatedToolchain{std::byte{3}};
    project.profile.artifacts.tiles.toolchainDigest = ComputeSha256(updatedToolchain);
    std::binary_semaphore entered{0};
    std::binary_semaphore resume{0};
    auto environment = project.Environment();
    environment.newPublicationOperationId = [&] {
        entered.release();
        if (!resume.try_acquire_for(std::chrono::seconds{10}))
            return Result<Assets::AssetId>::Failure(MakeError(TerrainAuthoringCookErrors::Failed));
        return Result<Assets::AssetId>::Success(Asset(20));
    };
    auto host = TerrainAuthoringCookHost::Create(std::move(environment));
    REQUIRE(host.HasValue());
    const auto request = project.Request();
    REQUIRE(host.Value()->Start(request).HasValue());
    REQUIRE(entered.try_acquire_for(std::chrono::seconds{10}));
    host.Value()->Retire();
    CHECK(host.Value()->IsRunning());
    resume.release();
    host.Value()->Drain();
    CHECK_FALSE(host.Value()->IsRunning());
    auto completed = host.Value()->Poll();
    REQUIRE(completed.has_value());
    CHECK(completed->fence == request.fence);
    REQUIRE(completed->result.HasError());
    CHECK(completed->result.ErrorValue().code.Value() == Assets::CookErrors::Cancelled.code.Value());
    CHECK_FALSE(host.Value()->Poll().has_value());
    const auto current = Assets::ResolveCurrentCookGeneration(project.files, request.cookedRoot, project.profile.assets);
    REQUIRE(current.HasValue());
    CHECK(current.Value().generationRoot == prior.generation.generationRoot);
    const auto recovered = project.Cook();
    CHECK(recovered.generation.generationRoot != prior.generation.generationRoot);
}

TEST_CASE("Terrain cook rejects changed saved source without replacing the prior generation", "[terrain][cook-host]") {
    CookProject project;
    const auto prior = project.Cook();
    const auto request = project.Request();
    project.source.source.heightsMeters[0] = 3;
    const auto changed = EncodeTerrainAuthoringSource(project.source);
    REQUIRE(changed.HasValue());
    REQUIRE(project.files.WriteDurable(project.SourcePath(), changed.Value()).HasValue());
    REQUIRE(project.host->Start(request).HasValue());
    project.AwaitTerminal();
    auto completed = project.Completion();
    REQUIRE(completed.result.HasError());
    CHECK(completed.result.ErrorValue().code.Value() == TerrainAuthoringCookErrors::Stale.code.Value());
    const auto current = Assets::ResolveCurrentCookGeneration(project.files, request.cookedRoot, project.profile.assets);
    REQUIRE(current.HasValue());
    CHECK(current.Value().manifestDigest == prior.generation.manifestDigest);
    CHECK(current.Value().generationRoot == prior.generation.generationRoot);
}

TEST_CASE("Terrain preparation reports one redacted failure and releases the operation for retry", "[terrain][cook-host][diagnostics]") {
    BuildOutputStore output{16};
    OperationStore operations{1, 4};
    CookProject project;
    const auto prior = project.Cook();
    auto environment = project.Environment();
    environment.buildOutput = &output;
    environment.operations = &operations;
    auto host = TerrainAuthoringCookHost::Create(std::move(environment));
    REQUIRE(host.HasValue());
    project.host = std::move(host).Value();

    auto request = project.Request();
    const auto *expected = &TerrainAuthoringCookErrors::Stale;
    std::string_view stage = "terrain.capture_sources";
    SECTION("saved source selection changed") {
        request.fence.sourceDigest.bytes.front() ^= 1;
    }
    SECTION("profile exceeds project authority") {
        request.profile.artifacts.tiles.tier = TerrainFeatureTier::Baseline;
        expected = &TerrainTileCookErrors::InvalidProfile;
        stage = "terrain.preflight";
    }
    REQUIRE(project.host->Start(request).HasValue());
    project.AwaitTerminal();
    const auto completed = project.Completion();
    REQUIRE(completed.result.HasError());
    CHECK(completed.result.ErrorValue().code.Value() == expected->code.Value());
    const auto records = output.SnapshotIfChanged(0);
    REQUIRE(records);
    REQUIRE(records->records.size() == 1);
    const auto &finding = records->records.front();
    CHECK(finding.result == BuildOutputResult::Failed);
    CHECK(finding.stage == stage);
    CHECK(finding.code.Value() == expected->code.Value());
    CHECK(finding.message.find(request.asset.ToString()) != std::string::npos);
    CHECK(finding.message.find(request.sourceRoot.string()) == std::string::npos);
    CHECK_FALSE(finding.source);
    REQUIRE(finding.sessionId);
    const auto progress = operations.SnapshotIfChanged(0);
    REQUIRE(progress);
    REQUIRE(progress->operations.size() == 1);
    const auto &terminal = progress->operations.front();
    CHECK(terminal.id == finding.operationId);
    CHECK(terminal.state == OperationState::Failed);
    REQUIRE(terminal.error);
    CHECK(terminal.error->message == finding.message);
    const auto current = Assets::ResolveCurrentCookGeneration(project.files, request.cookedRoot, project.profile.assets);
    REQUIRE(current.HasValue());
    CHECK(current.Value().manifestDigest == prior.generation.manifestDigest);

    CHECK(project.Cook().cacheHits == 1);
    const auto recovered = operations.SnapshotIfChanged(progress->revision);
    REQUIRE(recovered);
    REQUIRE(recovered->operations.size() == 2);
    CHECK(std::ranges::count(recovered->operations, OperationState::Succeeded, &OperationRecord::state) == 1);
    const auto retry = output.SnapshotIfChanged(records->revision);
    REQUIRE(retry);
    REQUIRE_FALSE(retry->records.empty());
    const auto &success = retry->records.back();
    CHECK(success.result == BuildOutputResult::Succeeded);
    CHECK(success.sessionId != finding.sessionId);
    CHECK(success.operationId != finding.operationId);
}

TEST_CASE("Terrain source decode cancellation preserves the cook activity's cancelled state", "[terrain][cook-host][diagnostics]") {
    BuildOutputStore output{16};
    OperationStore operations{1, 4};
    CookProject project;
    const auto request = project.Request();
    const auto encoded = EncodeTerrainAuthoringSource(project.source);
    REQUIRE(encoded.HasValue());
    CancellationSource cancellation;
    const Assets::AssetCookRequest cook{.target = request.profile.target, .buildOutputStore = &output, .operationStore = &operations};
    auto activity = Assets::AssetCookActivity::Begin(cook, cancellation.Token(), "Cook terrain", "terrain.capture_sources");
    REQUIRE(activity.HasValue());

    // Exercise the actual decoder result without racing cancellation against a worker's file read.
    cancellation.RequestCancellation();
    const auto decoded = DecodeTerrainAuthoringSource(encoded.Value(), request.asset, project.source.source.capability,
                                                      request.profile.source, cancellation.Token());
    REQUIRE(decoded.HasError());
    REQUIRE(decoded.ErrorValue().code.Value() == TerrainSourceErrors::Cancelled.code.Value());
    auto admitted = std::move(activity).Value();
    TerrainCookDetail::ReportPreparationFailure(admitted, request.asset, "terrain.capture_sources", decoded.ErrorValue());

    const auto records = output.SnapshotIfChanged(0);
    REQUIRE(records);
    REQUIRE(records->records.size() == 1);
    const auto &finding = records->records.front();
    CHECK(finding.result == BuildOutputResult::Cancelled);
    CHECK(finding.severity == DiagnosticSeverity::Warning);
    CHECK(finding.code.Value() == TerrainSourceErrors::Cancelled.code.Value());
    CHECK(finding.message.find(request.sourceRoot.string()) == std::string::npos);
    const auto progress = operations.SnapshotIfChanged(0);
    REQUIRE(progress);
    REQUIRE(progress->operations.size() == 1);
    const auto &terminal = progress->operations.front();
    CHECK(terminal.id == finding.operationId);
    CHECK(terminal.state == OperationState::Cancelled);
    REQUIRE(terminal.error);
    CHECK(terminal.error->domain.Value() == TerrainSourceErrors::Cancelled.domain.Value());

    auto environment = project.Environment();
    environment.buildOutput = &output;
    environment.operations = &operations;
    auto host = TerrainAuthoringCookHost::Create(std::move(environment));
    REQUIRE(host.HasValue());
    project.host = std::move(host).Value();
    CHECK(project.Cook().cookedAssets == 1);
}
