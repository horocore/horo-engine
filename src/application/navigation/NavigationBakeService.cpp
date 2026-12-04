#include "NavigationBakeInternal.h"
#include "Horo/Foundation/OperationStore.h"

#include <algorithm>
#include <limits>

namespace Horo::Application {
    using namespace Horo::Navigation;
    using namespace NavigationBakeDetail;

    namespace {
        /** @brief Validates injected host composition and canonical-root prerequisites. */
        [[nodiscard]] bool ValidHostConfig(const NavigationBakeServiceConfig &config) {
            return config.definition.IsValid() && !config.artifactType.Value().empty() && config.target.IsValid() && config.builder &&
                   config.files && config.sourceAuthority && config.newOperationId && config.writerWaitTimeout.ToNanoseconds() > 0;
        }

        /** @brief Rejects unusable storage paths before admission or staging. */
        [[nodiscard]] bool ValidStorageConfig(const NavigationBakeServiceConfig &config) {
            return config.cacheFiles != nullptr && !config.targetRoot.empty() && config.targetRoot.is_absolute();
        }

        /** @brief Enforces both portable artifact ceilings and the caller's cook limit. */
        [[nodiscard]] bool ValidCapacityConfig(const NavigationBakeServiceConfig &config) {
            return config.maximumTiles > 0 && config.maximumTiles <= NavMeshArtifactLimits::MaximumTiles &&
                   config.maximumCandidateBytes > 0 && config.maximumCandidateBytes <= config.cookLimits.maximumArtifactBytes &&
                   config.maximumCandidateBytes <= NavMeshArtifactLimits::MaximumOwnedBytes;
        }

        /** @brief Preserves empty authored surfaces without accepting tiles outside the complete catalog. */
        bool ValidAuthoredCatalog(const NavigationBakeRequest &request) {
            const auto &catalog = request.authoredSurfaces;
            return request.authoredLinks.size() <= NavigationLinkValidationLimits::MaximumAuthoredLinks &&
                   std::ranges::adjacent_find(catalog) == catalog.end() && std::ranges::all_of(catalog, [](const auto key) {
                return key.surface.IsValid();
            }) && std::ranges::all_of(request.tiles, [&catalog](const auto &tile) {
                return std::ranges::binary_search(catalog, NavigationBakeSurfaceKey{tile.key.surface, tile.key.scope});
            });
        }

        /** @brief Requires a bounded exact selection while retaining the complete definition input and tile closure. */
        [[nodiscard]] bool ValidRebuildSelection(const NavigationBakeRequest &request) {
            if (!request.rebuildSurfaces)
                return true;
            const auto &surfaces = *request.rebuildSurfaces;
            return !surfaces.empty() && surfaces.size() <= request.authoredSurfaces.size() &&
                   std::ranges::adjacent_find(surfaces) == surfaces.end() && std::ranges::all_of(surfaces, [&request](const auto surface) {
                return std::ranges::binary_search(request.authoredSurfaces, surface);
            });
        }

        /** @brief Requires complete semantic compatibility even when no tile preparation will run. */
        bool ValidCompatibility(const NavigationTileBakeCompatibility &compatibility) noexcept {
            const auto present = [](const Sha256Digest &digest) {
                return std::ranges::any_of(digest.bytes, [](const auto byte) {
                    return byte != 0;
                });
            };
            return present(compatibility.provider) && present(compatibility.schemas) && present(compatibility.settings);
        }

        /** @brief Validates complete sorted tile coverage and immutable capture freshness before admission. */
        [[nodiscard]] Result<void> ValidateRequest(const NavigationBakeRequest &request, const std::size_t maximumTiles) {
            if (!request.input || (request.tiles.empty() != request.input->Partitions().empty()) || request.tiles.size() > maximumTiles ||
                !ValidCompatibility(request.compatibility) || request.execution >= NavigationBakeExecutionMode::Count ||
                !std::ranges::is_sorted(request.tiles, {}, &NavigationBakeTile::key) ||
                std::ranges::adjacent_find(request.tiles, {}, &NavigationBakeTile::key) != request.tiles.end() ||
                !ValidAuthoredCatalog(request) || !ValidRebuildSelection(request))
                return Result<void>::Failure(MakeError(NavigationErrors::BakeInputInvalid));
            if (request.projectProfile && request.projectProfile->Revision() != request.input->Revisions().projectProfile)
                return Result<void>::Failure(MakeError(NavigationErrors::StaleSnapshot));
            if (request.cancellation.IsCancellationRequested())
                return Result<void>::Failure(MakeError(NavigationErrors::BakeInputCancelled));
            if (request.diagnosticSources.size() > NavigationSourceGeometryLimits::MaximumContributions ||
                !std::ranges::all_of(request.diagnosticSources, [&request](const auto &source) {
                return std::ranges::count(request.sources, source.observation) == 1 && source.target.relativePath.size() <= 1024;
            }))
                return Result<void>::Failure(MakeError(NavigationErrors::BakeInputInvalid));
            if (!std::ranges::all_of(request.input->Partitions(), [&request](const auto &partition) {
                return std::ranges::any_of(request.tiles, [&partition](const auto &tile) {
                    return tile.key.scope == partition.scope && tile.key.surface == partition.surface &&
                           tile.key.profile == partition.profile;
                });
            }))
                return Result<void>::Failure(MakeError(NavigationErrors::BakeInputInvalid));
            return request.input->ValidatePublication(request.input->Revisions().requestGeneration, request.input->Revisions(),
                                                      request.sources);
        }

        /** @brief Compares captured project authority without substituting preview settings or defaults. */
        [[nodiscard]] bool SameProjectProfile(const std::optional<Navigation::NavigationProjectProfile> &left,
                                              const std::optional<Navigation::NavigationProjectProfile> &right) {
            if (left.has_value() != right.has_value())
                return false;
            return !left || left->MatchesAuthority(*right);
        }

        /** @brief Separately fences authored catalog changes before coalescing captured work. */
        [[nodiscard]] bool SameAuthoredCatalog(const NavigationBakeRequest &left, const NavigationBakeRequest &right) {
            return left.authoredSurfaces == right.authoredSurfaces && left.authoredLinks == right.authoredLinks;
        }

        /** @brief Joins only identical uncancelled captures with the same complete layout and source observations. */
        [[nodiscard]] bool IdenticalRequest(const std::shared_ptr<Attempt> &existing, const NavigationBakeRequest &request) {
            if (!existing || existing->cancellation->Token().IsCancellationRequested() ||
                existing->request.input->Fingerprint() != request.input->Fingerprint() ||
                existing->request.compatibility != request.compatibility || existing->request.rebuildSurfaces != request.rebuildSurfaces ||
                existing->request.sourceValidation != request.sourceValidation || existing->request.execution != request.execution ||
                !SameAuthoredCatalog(existing->request, request) ||
                !SameProjectProfile(existing->request.projectProfile, request.projectProfile) ||
                existing->request.sources != request.sources || existing->request.diagnosticSources != request.diagnosticSources ||
                existing->request.tiles.size() != request.tiles.size())
                return false;
            return std::ranges::equal(existing->request.tiles, request.tiles, [](const auto &a, const auto &b) {
                return a.key == b.key && a.bounds.minimum == b.bounds.minimum && a.bounds.maximum == b.bounds.maximum &&
                       a.tileSizeMeters == b.tileSizeMeters;
            });
        }

        /** @brief Only an unfinished active operation can own a coalesced request. */
        [[nodiscard]] bool CanJoinActive(const NavigationBakeJobHandle &job, const std::shared_ptr<Attempt> &attempt,
                                         const NavigationBakeRequest &request) {
            const auto snapshot = job.Snapshot();
            return IdenticalRequest(attempt, request) && snapshot && !snapshot->IsTerminal();
        }
    }  // namespace

    /** @copydoc NavigationBakeDetail::CancelPending */
    void NavigationBakeDetail::CancelPending(OperationStore &operations, const std::shared_ptr<Attempt> &attempt) noexcept {
        if (!attempt)
            return;
        attempt->cancellation->RequestCancellation();
        static_cast<void>(operations.Update(attempt->operation, {.state = OperationState::Cancelled,
                                                                 .phase = "superseded",
                                                                 .message = "Navigation bake superseded before execution"}));
        if (attempt->diagnostics)
            attempt->diagnostics->Record({.operation = attempt->operation,
                                          .event = NavigationBakeDiagnosticEvent::Superseded,
                                          .stage = "superseded",
                                          .result = BuildOutputResult::Cancelled,
                                          .message = "Navigation bake superseded before execution"});
    }

    /** @copydoc NavigationBakeService::Create */
    Result<std::unique_ptr<NavigationBakeService>> NavigationBakeService::Create(NavigationBakeServiceConfig config,
                                                                                 OperationStore &operations, JobSystem &jobs) {
        if (jobs.WorkerCount() < 2 || !ValidHostConfig(config) || !ValidStorageConfig(config) || !ValidCapacityConfig(config) ||
            !config.tileLimits.IsValid() || (config.diagnostics && !config.diagnostics->Owns(config.definition)))
            return Result<std::unique_ptr<NavigationBakeService>>::Failure(MakeError(NavigationErrors::BakeInputInvalid));
        std::error_code error;
        if (const auto canonical = std::filesystem::weakly_canonical(config.targetRoot, error);
            error || canonical != config.targetRoot.lexically_normal())
            return Result<std::unique_ptr<NavigationBakeService>>::Failure(MakeError(NavigationErrors::BakeInputInvalid));
        auto state = std::make_shared<ServiceState>();
        state->config = std::move(config);
        return Result<std::unique_ptr<NavigationBakeService>>::Success(
            std::make_unique<NavigationBakeService>(ConstructionKey{}, std::move(state), operations, jobs));
    }

    /** @copydoc NavigationBakeService::NavigationBakeService */
    NavigationBakeService::NavigationBakeService(ConstructionKey, std::shared_ptr<ServiceState> state, OperationStore &operations,
                                                 JobSystem &jobs)
        : state_(std::move(state)), operations_(operations), jobs_(jobs) {}

    /** @copydoc NavigationBakeService::~NavigationBakeService */
    NavigationBakeService::~NavigationBakeService() {
        Close();
    }

    /** @copydoc NavigationBakeService::Submit */
    Result<OperationId> NavigationBakeService::Submit(NavigationBakeRequest request) {
        if (closed_ || nextGeneration_ >= Adopted || request.authoredSurfaces.size() > NavigationBakeInputLimits::MaximumSurfaceBindings ||
            (request.rebuildSurfaces && request.rebuildSurfaces->size() > NavigationBakeInputLimits::MaximumSurfaceBindings))
            return Result<OperationId>::Failure(MakeError(NavigationErrors::BakeInputInvalid));
        std::ranges::sort(request.authoredSurfaces);
        if (request.rebuildSurfaces)
            std::ranges::sort(*request.rebuildSurfaces);
        if (const auto valid = ValidateRequest(request, state_->config.maximumTiles); valid.HasError())
            return Result<OperationId>::Failure(valid.ErrorValue());
        // Admission never waits on a background pointer adoption. Keep this guard until desired-generation mutation.
        auto admittedSource = state_->config.sourceAuthority->TryAcquirePublication(*request.input, request.cancellation);
        if (admittedSource.HasError())
            return Result<OperationId>::Failure(admittedSource.ErrorValue());
        std::optional<NavigationBakeSourceLease> sourceLease{std::move(admittedSource).Value()};
        if (IdenticalRequest(pending_, request))
            return Result<OperationId>::Success(pending_->operation);
        if (CanJoinActive(activeJob_, active_, request))
            return Result<OperationId>::Success(active_->operation);
        auto attempt = std::make_shared<Attempt>();
        attempt->request = std::move(request);
        attempt->cancellation = std::make_shared<CancellationSource>(attempt->request.cancellation);
        const bool validation = attempt->request.execution == NavigationBakeExecutionMode::ValidateOnly;
        const auto id = operations_.Begin({.kind = validation ? OperationKind::Validation : OperationKind::Cook,
                                           .title = validation ? "Validate navigation bake" : "Incremental navigation bake",
                                           .phase = "queued",
                                           .progress = 0.0F,
                                           .cancellable = true,
                                           .requestCancel = [cancel = attempt->cancellation] {
            cancel->RequestCancellation();
        }});
        if (!id.has_value())
            return Result<OperationId>::Failure(MakeError(NavigationErrors::BakeJobAdmissionRejected));
        attempt->generation = nextGeneration_++;
        attempt->operation = *id;
        attempt->diagnostics = state_->config.diagnostics;
        if (attempt->diagnostics)
            attempt->diagnostics->Record({.operation = *id,
                                          .event = NavigationBakeDiagnosticEvent::Queued,
                                          .stage = "queued",
                                          .message = "Navigation bake queued",
                                          .progress = 0.0F});
        state_->desired.store(attempt->generation);
        CancelPending(operations_, pending_);
        if (active_)
            active_->cancellation->RequestCancellation();
        pending_ = std::move(attempt);
        sourceLease.reset();
        Pump();
        return Result<OperationId>::Success(*id);
    }

    /** @copydoc NavigationBakeService::Invalidate */
    void NavigationBakeService::Invalidate() noexcept {
        auto desired = state_->desired.load();
        while ((desired & Adopted) == 0 && !state_->desired.compare_exchange_weak(desired, 0)) {
            // Retry with the observed generation until invalidation succeeds or adoption owns the barrier.
        }
        CancelPending(operations_, pending_);
        pending_.reset();
        if (active_)
            active_->cancellation->RequestCancellation();
    }

    /** @copydoc NavigationBakeService::Pump */
    void NavigationBakeService::Pump() {
        if (closed_)
            return;
        if (activeJob_.IsValid()) {
            if (const auto snapshot = activeJob_.Snapshot(); !snapshot || !snapshot->IsTerminal())
                return;
            activeJob_ = {};
            active_.reset();
        }
        if (!pending_)
            return;
        active_ = std::move(pending_);
        auto submitted = StartNavigationBakeJob(operations_, jobs_, Descriptor(state_, active_));
        if (submitted.HasError()) {
            if (const bool newlyTerminal =
                    operations_.Update(active_->operation,
                                       {.state = OperationState::Failed, .phase = "admission", .error = submitted.ErrorValue()});
                newlyTerminal && active_->diagnostics)
                active_->diagnostics->Record({.operation = active_->operation,
                                              .event = NavigationBakeDiagnosticEvent::StageFailed,
                                              .stage = "admission",
                                              .result = BuildOutputResult::Failed,
                                              .message = "Navigation bake admission failed",
                                              .causeCode = std::string{submitted.ErrorValue().code.Value()}});
            active_.reset();
        } else
            activeJob_ = std::move(submitted).Value();
    }

    /** @copydoc NavigationBakeService::Close */
    void NavigationBakeService::Close() noexcept {
        closed_ = true;
        Invalidate();
    }

    /** @copydoc NavigationBakeService::Published */
    std::shared_ptr<const NavigationBakePublication> NavigationBakeService::Published() const noexcept {
        return state_->publication.Load();
    }
}  // namespace Horo::Application
