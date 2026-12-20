#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Foundation/ImmutableFileStorage.h"
#include "TerrainAuthoringCookInternal.h"

#include <chrono>

namespace Horo::Application::TerrainCookDetail {
    namespace {
        /** @brief The feature admits a finite envelope before native captures; canonical domain validators retain semantic authority. */
        bool CaptureLimits(const TerrainAuthoringCookProfile &profile) noexcept {
            constexpr std::uint64_t MiB = 1024 * 1024;
            return profile.maximumCapturedBytes > 0 && profile.maximumCapturedBytes <= 128 * MiB && profile.assets.maximumAssets > 0 &&
                   profile.assets.maximumAssets <= 4096 && profile.assets.maximumSourceBytes > 0 &&
                   profile.assets.maximumSourceBytes <= 64 * MiB;
        }

        bool OutputLimits(const TerrainAuthoringCookProfile &profile) noexcept {
            constexpr std::uint64_t MiB = 1024 * 1024;
            return profile.assets.maximumArtifactBytes >= 256 && profile.assets.maximumArtifactBytes <= 256 * MiB &&
                   profile.assets.maximumConcurrentCooks > 0 && profile.assets.maximumConcurrentCooks <= 8 &&
                   profile.source.maximumBytes > 0 && profile.source.maximumBytes <= 64 * MiB;
        }

        /** @brief Project limits can narrow the canonical tier even when the artifact cache key is unchanged. */
        bool FitsProjectProfile(const TerrainAuthoringCookProfile &profile) noexcept {
            const auto &configuration = profile.configuration.Data();
            const auto &limits = configuration.limits;
            const auto &artifacts = profile.artifacts;
            const auto &tiles = artifacts.tiles;
            return tiles.tier == configuration.tier && tiles.interiorQuads <= limits.maximumTileInteriorQuads &&
                   tiles.lodLevels <= limits.maximumLodLevels && tiles.maximumTiles <= limits.maximumActiveTerrainTiles &&
                   tiles.maximumPayloadBytes <= limits.maximumStagingBytes && tiles.maximumWorkItems <= limits.maximumWorkItems &&
                   artifacts.maximumOwnedBytes <= limits.maximumStagingBytes && artifacts.maximumWorkItems <= limits.maximumWorkItems &&
                   artifacts.maximumVertices <= limits.maximumWorkItems && artifacts.maximumTriangles <= limits.maximumWorkItems * 2;
        }

        Result<Assets::AssetRegistrySnapshot> RootRecord(const Capture &capture) {
            const auto *record = capture.inputs->Registry().Find(capture.source.source.sourceAsset);
            if (!record)
                return Result<Assets::AssetRegistrySnapshot>::Failure(MakeError(TerrainAuthoringCookErrors::Invalid));
            Assets::AssetRegistry selected;
            if (selected.Publish(std::vector<Assets::AssetRecord>{*record}).status != Assets::AssetRegistryBuildStatus::Complete)
                return Result<Assets::AssetRegistrySnapshot>::Failure(MakeError(TerrainAuthoringCookErrors::Invalid));
            return Result<Assets::AssetRegistrySnapshot>::Success(selected.Snapshot());
        }

        /** @brief The sole produced root keys every real source read; leaf sources are not fake compiled outputs. */
        Result<std::shared_ptr<const Assets::AssetCookKeyProjection>> Projection(const Capture &capture,
                                                                                 const TerrainAuthoringCookRequest &request) {
            auto inputs = capture.dependencies;
            inputs.push_back(request.asset);
            return Assets::AssetCookKeyProjection::Create(*capture.inputs,
                                                          {{request.asset, std::move(inputs), ProfileDigest(request.profile)}},
                                                          request.profile.assets.maximumAssets);
        }

        /** @brief Capture the exact source closure and configure the synchronous publication under the caller's mutation lease. */
        Result<std::shared_ptr<const Assets::CookerCatalogSnapshot>> PreparePublication(const TerrainAuthoringCookEnvironment &environment,
                                                                                        const TerrainAuthoringCookRequest &request,
                                                                                        const CancellationToken &cancellation,
                                                                                        Assets::AssetCookRequest &cook) {
            using Prepared = Result<std::shared_ptr<const Assets::CookerCatalogSnapshot>>;
            auto captured = CaptureSources(environment, request, cancellation);
            if (captured.HasError())
                return Prepared::Failure(std::move(captured).ErrorValue());
            auto capture = std::make_shared<const Capture>(std::move(captured).Value());
            auto catalog = MakeCatalog(capture, request, cancellation);
            if (catalog.HasError())
                return Prepared::Failure(std::move(catalog).ErrorValue());
            auto selected = RootRecord(*capture);
            if (selected.HasError())
                return Prepared::Failure(std::move(selected).ErrorValue());
            auto projection = Projection(*capture, request);
            if (projection.HasError())
                return Prepared::Failure(std::move(projection).ErrorValue());
            cook.registry = std::move(selected).Value();
            cook.pinnedInputs = capture->inputs;
            cook.keyProjection = std::move(projection).Value();
            cook.validateHostInputs = [&environment, &request, capture, cancellation] {
                return VerifySources(environment, request, *capture, cancellation);
            };
            return catalog;
        }

        /** @brief Report stable identities and remediation only. Native paths and producer detail stay in the private receipt. */
        void ReportFailure(Assets::AssetCookActivity &activity, const Assets::AssetId asset, const std::string_view stage,
                           const Error &error) noexcept {
            try {
                const bool cancelled =
                    ErrorChainContains(error, TerrainAuthoringCookErrors::Cancelled.domain, TerrainAuthoringCookErrors::Cancelled.code) ||
                    ErrorChainContains(error, Assets::CookErrors::Cancelled.domain, Assets::CookErrors::Cancelled.code) ||
                    ErrorChainContains(error, FileStorageErrors::Cancelled.domain, FileStorageErrors::Cancelled.code);
                const auto advice = cancelled                      ? "Cook cancelled. Retry when ready."
                                    : stage == "terrain.preflight" ? "Check the terrain cook profile and project limits."
                                                                   : "Check the saved terrain source and dependencies, then retry.";
                const auto message = "Terrain [" + asset.ToString() + "] " + advice;
                activity.FailPreparation({.code = error.code, .domain = error.domain, .severity = error.severity, .message = message},
                                         {.timestampUtc = std::chrono::system_clock::now(),
                                          .severity = cancelled ? DiagnosticSeverity::Warning : DiagnosticSeverity::Error,
                                          .result = cancelled ? BuildOutputResult::Cancelled : BuildOutputResult::Failed,
                                          .stage = std::string{stage},
                                          .code = DiagnosticCode{error.code.Value()},
                                          .message = message});
            } catch (...) {
                // Optional diagnostics must not replace the preparation error. The activity still closes on destruction.
            }
        }
    }  // namespace

    /** @copydoc CookAttempt */
    Result<Assets::AssetCookReport> CookAttempt(const TerrainAuthoringCookEnvironment &environment,
                                                const TerrainAuthoringCookRequest &request, const CancellationToken &cancellation) {
        using Return = Result<Assets::AssetCookReport>;
        Assets::AssetCookRequest cook{.sourceRoot = request.sourceRoot,
                                      .cacheFiles = environment.cacheFiles,
                                      .cookedRoot = request.cookedRoot,
                                      .target = request.profile.target,
                                      .limits = request.profile.assets,
                                      .buildOutputStore = environment.buildOutput,
                                      .operationStore = environment.operations,
                                      .publicationFiles = environment.publicationFiles,
                                      .newPublicationOperationId = environment.newPublicationOperationId};
        const char *stage = "terrain.preflight";
        auto admitted = Assets::AssetCookActivity::Begin(cook, cancellation, "Cook terrain", stage);
        if (admitted.HasError())
            return Return::Failure(std::move(admitted).ErrorValue());
        auto activity = std::move(admitted).Value();
        const auto reject = [&](Error error) {
            ReportFailure(activity, request.asset, stage, error);
            return Return::Failure(std::move(error));
        };
        if (cancellation.IsCancellationRequested())
            return reject(MakeError(TerrainAuthoringCookErrors::Cancelled));
        if (!CaptureLimits(request.profile) || !OutputLimits(request.profile))
            return reject(MakeError(Terrain::TerrainSourceErrors::LimitExceeded));
        if (!FitsProjectProfile(request.profile))
            return reject(MakeError(Terrain::TerrainTileCookErrors::InvalidProfile));

        stage = "terrain.capture_sources";
        activity.Update(stage, {}, 0.05F);
        auto lease = environment.mutations->TryAcquire({request.sourceRoot, Editor::ProjectMutationOwner::Asset, "terrain.authoring.cook"});
        if (lease.HasError())
            return reject(std::move(lease).ErrorValue());
        const auto mutationLease = std::move(lease).Value();
        auto catalog = PreparePublication(environment, request, cancellation, cook);
        if (catalog.HasError())
            return reject(std::move(catalog).ErrorValue());
        Assets::AssetCookService service(*environment.jobs, std::move(catalog).Value());
        return service.CookPrepared(cook, std::move(activity));
    }
}  // namespace Horo::Application::TerrainCookDetail
