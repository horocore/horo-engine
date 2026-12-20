/**
 * @copydoc AssetCookService.h
 */

#include "Horo/Assets/AssetCookService.h"

#include "AssetCookOperationScope.h"
#include "AssetCookPreparation.h"
#include "Horo/Assets/AssetCook.h"
#include "Horo/Assets/AssetCookCache.h"
#include "Horo/Assets/AssetCookOutput.h"
#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Foundation/OperationStore.h"
#include "Horo/Foundation/Sha256.h"

#include <AssetErrors.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace Horo::Assets {
    namespace {
        using Detail::CookOperationScope;
        using Detail::CookSlot;
        using Detail::PrepareCookSlots;
        using Detail::PublishAssetResult;

        /** @brief Applies the same requested envelope and domain validation to both fresh and cached output. */
        Result<void> ValidateCachedSlot(const AssetCookRequest &request, const CookerCatalogSnapshot &catalog, const CookSlot &slot,
                                        std::span<const std::uint8_t> bytes);

        /** @brief Validates byte drift under the host's project authority before a generation can be selected. */
        Result<void> ValidatePinnedInputs(const AssetCookRequest &request, const CancellationToken &cancellation) {
            if (cancellation.IsCancellationRequested())
                return Result<void>::Failure(MakeError(CookErrors::Cancelled));
            if (request.pinnedInputs) {
                if (auto unchanged = request.pinnedInputs->VerifyUnchanged(cancellation); unchanged.HasError())
                    return unchanged;
            }
            return request.validateHostInputs ? request.validateHostInputs() : Result<void>::Success();
        }

        /** @brief Holds the common native writer through recovery, complete inventory replacement and success adoption. */
        Result<AssetCookGeneration> PublishOwnedGeneration(const AssetCookRequest &request,
                                                           const std::span<const AssetCookManifestEntry> entries,
                                                           const std::span<const std::vector<std::uint8_t>> payloads,
                                                           const CancellationToken &cancellation, CookOperationScope &operation,
                                                           std::string successMessage) {
            if (cancellation.IsCancellationRequested())
                return Result<AssetCookGeneration>::Failure(MakeError(CookErrors::Cancelled));
            auto lock = request.publicationFiles->TryAcquireExclusive(request.cookedRoot / ".cook-writer.lock", "asset cook publication");
            if (lock.HasError())
                return Result<AssetCookGeneration>::Failure(lock.ErrorValue());
            const AssetCookPublicationPolicy policy{.files = request.publicationFiles.get(), .beforeCommit = [&request, &cancellation] {
                return ValidatePinnedInputs(request, cancellation);
            }, .afterCommit = [&operation](const AssetCookGeneration &) noexcept {
                operation.RecordCommitted();
            }, .newOperationId = request.newPublicationOperationId, .writerLease = &lock.Value()};
            constexpr std::size_t maximumGenerationBytes = 1024U * 1024U * 1024U;
            const std::size_t maximumRecoveryBytes =
                request.limits.maximumArtifactBytes > maximumGenerationBytes / request.limits.maximumAssets
                    ? maximumGenerationBytes
                    : request.limits.maximumArtifactBytes * request.limits.maximumAssets;
            if (auto recovered = RecoverCookPublication(request.cookedRoot, request.target, maximumRecoveryBytes, request.limits, policy);
                recovered.HasError())
                return Result<AssetCookGeneration>::Failure(recovered.ErrorValue());
            if (cancellation.IsCancellationRequested())
                return Result<AssetCookGeneration>::Failure(MakeError(CookErrors::Cancelled));
            auto published = PublishCookGeneration(request.cookedRoot, request.target, entries, payloads, request.limits, policy);
            if (published.HasError())
                return published;
            operation.Succeed(std::move(successMessage));
            return published;
        }

        /** @brief Publishes the canonical empty manifest through the same transaction as a nonempty full cook. */
        Result<AssetCookReport> HandleEmptyCookSnapshot(const AssetCookRequest &request, const CancellationToken &cancellation,
                                                        CookOperationScope &operation) {
            auto generation = PublishOwnedGeneration(request, {}, {}, cancellation, operation, "Cooked 0 assets");
            if (generation.HasError()) {
                operation.RecordError(generation.ErrorValue());
                return Result<AssetCookReport>::Failure(generation.ErrorValue());
            }
            return Result<AssetCookReport>::Success(AssetCookReport{.generation = std::move(generation).Value()});
        }

        Result<void> CookAndEncodeSlot(const CookerCatalogSnapshot &catalog, CookSlot &slot, const AssetCookRequest &request,
                                       const CancellationToken &cancellation) {
            const auto &target = request.target;
            const auto *strategy = catalog.Find(slot.record.type, target);

            if (!strategy)
                return Result<void>::Failure(Error{CookErrors::CookerMissing.code});

            const CookSourceView sourceView{
                .id = slot.record.id,
                .type = slot.record.type,
                .target = target,
                .sourceDigest = slot.sourceDigest,
                .bytes = slot.sourceBytes,
                .sourceContext = slot.record.sourcePath.String(),
            };

            auto cookResult = strategy->Cook(sourceView, cancellation);
            if (cookResult.HasError())
                return Result<void>::Failure(cookResult.ErrorValue());

            auto sink = std::move(cookResult).Value();
            if (request.keyProjection) {
                const auto *selection = request.keyProjection->Find(slot.record.id);
                if (!selection || sink.dependencies.size() > request.limits.maximumAssets ||
                    std::ranges::any_of(sink.dependencies, [&](const AssetId dependency) {
                    return !std::ranges::binary_search(selection->inputs, dependency);
                }))
                    return Result<void>::Failure(
                        MakeError(CookErrors::MalformedArtifact, "Cooker output exceeded its declared input closure."));
            }

            const AssetCookArtifact artifact{
                .id = sourceView.id,
                .type = sourceView.type,
                .target = sourceView.target,
                .cacheKeyDigest = slot.cacheKey.digest,
                .sourceDigest = sourceView.sourceDigest,
                .payloadDigest = ComputeSha256(std::as_bytes(std::span{sink.payload})),
                .payload = std::move(sink.payload),
            };

            auto encodeResult = EncodeCookedArtifact(artifact, request.limits);
            if (encodeResult.HasError())
                return Result<void>::Failure(encodeResult.ErrorValue());

            slot.cookedArtifact = std::move(encodeResult).Value();
            return ValidateCachedSlot(request, catalog, slot, slot.cookedArtifact);
        }

        /** @brief Retains typed source failures and keeps provider exception text out of both job and build output. */
        Result<void> ExecuteCookWork(CookSlot &slot, const CookerCatalogSnapshot &catalog, const AssetCookRequest &request,
                                     const CancellationToken &jobCancellation) {
            if (jobCancellation.IsCancellationRequested()) {
                slot.cookError = MakeError(CookErrors::Cancelled);
                return JobCancelled(*slot.cookError);
            }
            try {
                Result<void> cooked = CookAndEncodeSlot(catalog, slot, request, jobCancellation);
                if (cooked.HasError())
                    slot.cookError = cooked.ErrorValue();
                if (cooked.HasError() &&
                    (IsJobCancelled(cooked.ErrorValue()) ||
                     (cooked.ErrorValue().code.Value() == CookErrors::Cancelled.code.Value() && jobCancellation.IsCancellationRequested())))
                    return JobCancelled(cooked.ErrorValue());
                return cooked;
            } catch (...) {
                slot.cookError = MakeError(CookErrors::CookerFailed);
                return Result<void>::Failure(*slot.cookError);
            }
        }

        /** @brief Borrows one slot/catalog until the caller joins all submitted work. */
        JobFunction MakeCookWork(CookSlot &slot, const CookerCatalogSnapshot &catalog, const AssetCookRequest &request) {
            return [&slot, &catalog, &request](const CancellationToken &jobCancellation) {
                return ExecuteCookWork(slot, catalog, request, jobCancellation);
            };
        }

        /** @brief Projects owned domain findings and one asset failure without parsing human text. */
        void PublishAssetFailure(const AssetCookRequest &request, const AssetRecord &record, const CookOperationScope &operation,
                                 const std::string_view stage, const Error &error) {
            const bool cancelled = IsJobCancelled(error) || error.code.Value() == CookErrors::Cancelled.code.Value() ||
                                   ErrorChainContains(error, FileStorageErrors::Cancelled.domain, FileStorageErrors::Cancelled.code);
            for (const Diagnostic &finding : error.diagnostics) {
                operation.Publish(BuildOutputRecord{
                    .timestampUtc = std::chrono::system_clock::now(),
                    .severity = finding.severity,
                    .stage = std::string{stage},
                    .code = finding.code,
                    .message = finding.message,
                    .source = DiagnosticSourceLocation{.absolutePath =
                                                           (request.sourceRoot / record.sourcePath.String()).lexically_normal().string(),
                                                       .line = finding.location.line,
                                                       .column = finding.location.column},
                });
            }
            PublishAssetResult(request, record, operation,
                               {
                                   .severity = cancelled ? DiagnosticSeverity::Warning
                                                         : DiagnosticSeverityForError(error.severity).value_or(DiagnosticSeverity::Error),
                                   .result = cancelled ? BuildOutputResult::Cancelled : BuildOutputResult::Failed,
                                   .stage = std::string(stage),
                                   .code = DiagnosticCode{error.code.Value()},
                                   .message = error.message,
                               });
        }

        /** @brief Publishes failures for callbacks that ran and siblings cancelled before execution. */
        void PublishCookFailures(const AssetCookRequest &request, std::span<CookSlot> slots, const CookOperationScope &operation,
                                 const bool groupFailed) {
            for (CookSlot &slot : slots) {
                if (!slot.cacheHit && groupFailed && !slot.cookError.has_value() && slot.cookedArtifact.empty())
                    slot.cookError = MakeError(CookErrors::Cancelled);
                if (slot.cookError.has_value())
                    PublishAssetFailure(request, slot.record, operation, "cook", *slot.cookError);
            }
        }

        /** @brief Runs uncached cook slots as a fail-fast group while preserving cancellation causes. */
        Result<void> CookUncachedSlots(JobSystem &jobs, const CookerCatalogSnapshot &catalog, const AssetCookRequest &request,
                                       std::span<CookSlot> slots, const CancellationToken &cancellation,
                                       const CookOperationScope &operation) {
            TaskGroup group(jobs, TaskGroupFailurePolicy::FailFast, cancellation);
            std::optional<Error> admissionError;
            for (CookSlot &slot : slots) {
                if (slot.cacheHit)
                    continue;
                if (auto spawned = group.Spawn({}, MakeCookWork(slot, catalog, request)); spawned.HasError()) {
                    slot.cookError = IsJobCancelled(spawned.ErrorValue()) ? MakeError(CookErrors::Cancelled) : spawned.ErrorValue();
                    admissionError = spawned.ErrorValue();
                    group.RequestCancel();
                    break;
                }
            }
            Result<void> joined = group.Join();
            if (admissionError.has_value() && (!joined.HasError() || IsJobCancelled(joined.ErrorValue())))
                joined = Result<void>::Failure(*admissionError);
            PublishCookFailures(request, slots, operation, joined.HasError());
            return joined;
        }

        Result<AssetCookReport> PublishCookedSlots(const AssetCookRequest &request, const AssetCookCache &cache,

                                                   std::vector<CookSlot> &slots, const std::size_t cacheHits,
                                                   const CancellationToken &cancellation, CookOperationScope &operation) {
            operation.Update("publish", "Publishing cooked generation", 0.8F);
            std::vector<AssetCookManifestEntry> manifestEntries;
            std::vector<std::vector<std::uint8_t>> manifestPayloads;

            for (auto &slot : slots) {
                if (auto stored = cache.Store(slot.cacheKey, slot.cookedArtifact, cancellation); stored.HasError()) {
                    PublishAssetFailure(request, slot.record, operation, "cache_store", stored.ErrorValue());
                    return Result<AssetCookReport>::Failure(std::move(stored).ErrorValue());
                }
                if (!slot.cacheHit && request.buildOutputStore != nullptr) {
                    PublishAssetResult(request, slot.record, operation,
                                       {.severity = DiagnosticSeverity::Note,
                                        .result = BuildOutputResult::Succeeded,
                                        .stage = "cook",
                                        .code = DiagnosticCode{"asset.cook.asset_cooked"}});
                }

                auto artifactHash = ComputeSha256(std::as_bytes(std::span{slot.cookedArtifact}));
                manifestEntries.push_back(AssetCookManifestEntry{
                    .assetId = slot.record.id,
                    .assetType = slot.record.type,
                    .artifactFile = slot.record.id.ToString() + ".cooked",
                    .artifactHash = artifactHash,
                });
                manifestPayloads.push_back(std::move(slot.cookedArtifact));
            }

            if (cancellation.IsCancellationRequested())
                return Result<AssetCookReport>::Failure(Error{CookErrors::Cancelled.code});

            const std::size_t cookedCount = slots.size() - cacheHits;
            auto pubResult = PublishOwnedGeneration(request, manifestEntries, manifestPayloads, cancellation, operation,
                                                    std::format("{} cooked, {} cached", cookedCount, cacheHits));
            if (pubResult.HasError())
                return Result<AssetCookReport>::Failure(pubResult.ErrorValue());

            return Result<AssetCookReport>::Success(AssetCookReport{
                .generation = std::move(pubResult).Value(),
                .totalAssets = slots.size(),
                .cookedAssets = cookedCount,
                .cacheHits = cacheHits,
            });
        }

        /** @brief A cache hit is usable only for this exact source, type, target and producer key. */
        [[nodiscard]] bool MatchesSlot(const AssetCookArtifact &artifact, const CookSlot &slot, const AssetCookRequest &request) {
            return artifact.id == slot.record.id && artifact.type == slot.record.type && artifact.target == request.target &&
                   artifact.sourceDigest == slot.sourceDigest && artifact.cacheKeyDigest == slot.cacheKey.digest;
        }

        /** @brief Verifies exact generic and domain identity before an existing cache entry can be admitted. */
        Result<void> ValidateCachedSlot(const AssetCookRequest &request, const CookerCatalogSnapshot &catalog, const CookSlot &slot,
                                        const std::span<const std::uint8_t> bytes) {
            auto decoded = DecodeCookedArtifact(bytes, request.limits);
            if (decoded.HasError())
                return Result<void>::Failure(decoded.ErrorValue());
            const auto &artifact = decoded.Value();
            if (!MatchesSlot(artifact, slot, request))
                return Result<void>::Failure(MakeError(CookErrors::MalformedArtifact));
            const auto *strategy = catalog.Find(slot.record.type, request.target);
            if (strategy == nullptr)
                return Result<void>::Failure(MakeError(CookErrors::CookerMissing));
            const CookSourceView sourceView{
                .id = slot.record.id,
                .type = slot.record.type,
                .target = request.target,
                .sourceDigest = slot.sourceDigest,
                .bytes = slot.sourceBytes,
                .sourceContext = slot.record.sourcePath.String(),
            };
            // Cache hits validate on the control thread, outside the cook worker's exception boundary.
            try {
                return strategy->ValidateCookedPayload(sourceView, artifact.payload);
            } catch (...) {
                return Result<void>::Failure(MakeError(CookErrors::CookerFailed));
            }
        }

        Result<std::size_t> ResolveCacheHits(const AssetCookRequest &request, const CookerCatalogSnapshot &catalog,
                                             const AssetCookCache &cache, std::span<CookSlot> slots, const CancellationToken &cancellation,
                                             CookOperationScope &operation) {
            operation.Update("cache_check", "Checking artifact cache", 0.2F);
            std::size_t cacheHits = 0;
            for (auto &slot : slots) {
                const auto fail = [&](const Error &error) {
                    PublishAssetFailure(request, slot.record, operation, "cache_check", error);
                    return Result<std::size_t>::Failure(error);
                };
                auto cacheResult = cache.Load(slot.cacheKey, cancellation);
                if (cacheResult.HasError())
                    return fail(cacheResult.ErrorValue());

                if (auto cached = std::move(cacheResult).Value(); cached.has_value()) {
                    if (auto validated = ValidateCachedSlot(request, catalog, slot, *cached); validated.HasError())
                        return fail(validated.ErrorValue());
                    slot.cacheHit = true;
                    slot.cookedArtifact = std::move(*cached);
                    ++cacheHits;
                    if (request.buildOutputStore != nullptr) {
                        operation.Publish(BuildOutputRecord{
                            .timestampUtc = std::chrono::system_clock::now(),
                            .result = BuildOutputResult::Cached,
                            .stage = "cache_check",
                            .code = DiagnosticCode{"asset.cook.cache_hit"},
                            .message = slot.record.sourcePath.String(),
                            .source =
                                DiagnosticSourceLocation{
                                    .absolutePath = (request.sourceRoot / slot.record.sourcePath.String()).lexically_normal().string()},
                        });
                    }
                }
            }
            return Result<std::size_t>::Success(cacheHits);
        }

        /** @brief Allocates the optional build-output identity before admitting an operation row. */
        [[nodiscard]] Result<std::optional<BuildOutputSessionId>> BeginOutputSession(BuildOutputStore *output) {
            if (output == nullptr)
                return Result<std::optional<BuildOutputSessionId>>::Success(std::nullopt);
            std::optional<BuildOutputSessionId> sessionId = output->BeginSession();
            if (!sessionId.has_value())
                return Result<std::optional<BuildOutputSessionId>>::Failure(MakeError(CookErrors::OutputIdentityExhausted));
            return Result<std::optional<BuildOutputSessionId>>::Success(std::move(sessionId));
        }

        /** @brief Requires an explicit bounded publication composition before cooking can perform any writes. */
        [[nodiscard]] bool HasValidCookComposition(const AssetCookRequest &request, const bool hasCatalog) noexcept {
            return hasCatalog && request.cacheFiles && request.publicationFiles && request.newPublicationOperationId &&
                   !request.cookedRoot.empty() && request.cookedRoot.is_absolute() && request.limits.maximumAssets > 0U &&
                   request.limits.maximumArtifactBytes > 0U;
        }

        /** @brief Admits the optional authoritative cook row only after its output identity was allocated. */
        [[nodiscard]] Result<std::optional<OperationId>> BeginCookOperation(const AssetCookRequest &request, std::string title,
                                                                            std::string phase,
                                                                            std::optional<std::size_t> recordCount = std::nullopt) {
            if (request.operationStore == nullptr)
                return Result<std::optional<OperationId>>::Success(std::nullopt);
            auto operation = request.operationStore->Begin(
                OperationDescriptor{.kind = OperationKind::Cook,
                                    .title = std::move(title),
                                    .phase = std::move(phase),
                                    .message = recordCount ? std::format("{} assets", *recordCount) : std::string{},
                                    .progress = 0.0F,
                                    .cancellable = static_cast<bool>(request.requestCancel),
                                    .requestCancel = request.requestCancel});
            if (!operation.has_value())
                return Result<std::optional<OperationId>>::Failure(MakeError(CookErrors::OperationAdmissionFailed));
            return Result<std::optional<OperationId>>::Success(operation);
        }

        /** @brief Joins one candidate phase without cache writes or generation publication. */
        Result<std::vector<CookSlot>> PrepareCandidateGroup(JobSystem &jobs, const CookerCatalogSnapshot &catalog,
                                                            const AssetCookRequest &request, const std::span<const AssetRecord> records,
                                                            const CancellationToken &cancellation, CookOperationScope &operation,
                                                            const std::span<const AssetCookDependencyIdentity> dependencies = {}) {
            auto prepared = PrepareCookSlots(request, catalog, records, operation, dependencies);
            if (prepared.HasError())
                return prepared;
            auto slots = std::move(prepared).Value();
            const AssetCookCache cache{*request.cacheFiles, request.limits};
            auto hits = ResolveCacheHits(request, catalog, cache, slots, cancellation, operation);
            if (hits.HasError())
                return Result<std::vector<CookSlot>>::Failure(hits.ErrorValue());
            if (hits.Value() < slots.size()) {
                if (auto cooked = CookUncachedSlots(jobs, catalog, request, slots, cancellation, operation); cooked.HasError())
                    return Result<std::vector<CookSlot>>::Failure(cooked.ErrorValue());
            }
            return Result<std::vector<CookSlot>>::Success(std::move(slots));
        }

        /** @brief Owns the exact disjoint registry partition before any candidate work is scheduled. */
        struct DependentRecordGroups final {
            std::vector<AssetRecord> resources;
            std::vector<AssetRecord> remaining;
        };

        /** @brief Admits unique explicitly selected resources, rejecting unknown IDs and unpinned or oversized candidates. */
        Result<DependentRecordGroups> PartitionDependentRecords(const AssetCookRequest &request) {
            const auto &phase = *request.dependentPhase;
            const auto records = request.registry.Records();
            if (!request.pinnedInputs || !phase.makeCatalog || phase.resourceIds.size() > request.limits.maximumAssets ||
                records.size() > request.limits.maximumAssets)
                return Result<DependentRecordGroups>::Failure(MakeError(CookErrors::MalformedArtifact));
            auto ids = phase.resourceIds;
            std::ranges::sort(ids);
            if (std::ranges::adjacent_find(ids) != ids.end())
                return Result<DependentRecordGroups>::Failure(MakeError(CookErrors::MalformedArtifact));
            DependentRecordGroups groups;
            for (const auto &record : records) {
                if (std::ranges::binary_search(ids, record.id))
                    groups.resources.push_back(record);
                else
                    groups.remaining.push_back(record);
            }
            if (groups.resources.size() != ids.size())
                return Result<DependentRecordGroups>::Failure(MakeError(CookErrors::MalformedArtifact));
            return Result<DependentRecordGroups>::Success(std::move(groups));
        }

        /** @brief Completes a dependent phase against exact first-phase bytes, then publishes both phases once. */
        Result<AssetCookReport> CookDependentRecords(JobSystem &jobs, const CookerCatalogSnapshot &catalog, const AssetCookRequest &request,
                                                     const CancellationToken &cancellation, CookOperationScope &operation) {
            auto groups = PartitionDependentRecords(request);
            if (groups.HasError())
                return Result<AssetCookReport>::Failure(groups.ErrorValue());
            auto first = PrepareCandidateGroup(jobs, catalog, request, groups.Value().resources, cancellation, operation);
            if (first.HasError())
                return Result<AssetCookReport>::Failure(first.ErrorValue());
            if (auto current = ValidatePinnedInputs(request, cancellation); current.HasError())
                return Result<AssetCookReport>::Failure(current.ErrorValue());
            std::vector<AssetCookDependencyIdentity> dependencies;
            std::vector<AssetCookCandidateArtifactView> views;
            for (const auto &slot : first.Value()) {
                dependencies.emplace_back(slot.record.id, slot.record.type, ComputeSha256(std::as_bytes(std::span{slot.cookedArtifact})));
                views.emplace_back(dependencies.back(), slot.cookedArtifact);
            }
            auto dependentCatalog = request.dependentPhase->makeCatalog(views, cancellation);
            if (dependentCatalog.HasError())
                return Result<AssetCookReport>::Failure(dependentCatalog.ErrorValue());
            if (!dependentCatalog.Value())
                return Result<AssetCookReport>::Failure(MakeError(CookErrors::CookerMissing));
            if (auto current = ValidatePinnedInputs(request, cancellation); current.HasError())
                return Result<AssetCookReport>::Failure(current.ErrorValue());
            auto second = PrepareCandidateGroup(jobs, *dependentCatalog.Value(), request, groups.Value().remaining, cancellation, operation,
                                                dependencies);
            if (second.HasError())
                return Result<AssetCookReport>::Failure(second.ErrorValue());
            auto slots = std::move(first).Value();
            auto dependentSlots = std::move(second).Value();
            for (auto &slot : dependentSlots)
                slots.push_back(std::move(slot));
            std::ranges::sort(slots, {}, [](const CookSlot &slot) {
                return slot.record.id;
            });
            const auto hits = static_cast<std::size_t>(std::ranges::count(slots, true, &CookSlot::cacheHit));
            return PublishCookedSlots(request, AssetCookCache{*request.cacheFiles, request.limits}, slots, hits, cancellation, operation);
        }

        /** @brief Executes the admitted immutable registry closure and preserves typed stage outcomes until publication. */
        [[nodiscard]] Result<AssetCookReport> CookRegistryRecords(JobSystem &jobs, const CookerCatalogSnapshot &catalog,
                                                                  const AssetCookRequest &request,
                                                                  const std::span<const AssetRecord> records,
                                                                  const CancellationToken &cancellation, CookOperationScope &operation) {
            if (records.empty())
                return HandleEmptyCookSnapshot(request, cancellation, operation);
            if (records.size() > request.limits.maximumAssets) {
                operation.RecordOutcome(false);
                return Result<AssetCookReport>::Failure(Error{CookErrors::TooLarge.code});
            }
            AssetCookCache cache(*request.cacheFiles, request.limits);
            auto slotsResult = PrepareCookSlots(request, catalog, records, operation);
            if (slotsResult.HasError()) {
                operation.RecordError(slotsResult.ErrorValue());
                return Result<AssetCookReport>::Failure(slotsResult.ErrorValue());
            }
            auto slots = std::move(slotsResult).Value();
            auto cacheHitsResult = ResolveCacheHits(request, catalog, cache, slots, cancellation, operation);
            if (cacheHitsResult.HasError()) {
                operation.RecordError(cacheHitsResult.ErrorValue());
                return Result<AssetCookReport>::Failure(cacheHitsResult.ErrorValue());
            }
            const std::size_t cacheHits = cacheHitsResult.Value();
            if (cacheHits < slots.size()) {
                operation.Update("cook", std::format("Cooking {} assets", slots.size() - cacheHits), 0.4F);
                if (const auto cooked = CookUncachedSlots(jobs, catalog, request, slots, cancellation, operation); cooked.HasError()) {
                    const bool cancelled = IsJobCancelled(cooked.ErrorValue());
                    Error error = cancelled ? WithCause(MakeError(CookErrors::Cancelled), cooked.ErrorValue()) : cooked.ErrorValue();
                    operation.RecordOutcome(cancelled);
                    return Result<AssetCookReport>::Failure(std::move(error));
                }
            }
            Result<AssetCookReport> published = PublishCookedSlots(request, cache, slots, cacheHits, cancellation, operation);
            if (published.HasError())
                operation.RecordError(published.ErrorValue());
            return published;
        }

        /** @brief Performs side-effect-free request admission shared by direct and prepared cooks. */
        [[nodiscard]] Result<void> ValidateCookRequest(const AssetCookRequest &request, const bool hasCatalog,
                                                       const CancellationToken &cancellation) {
            if (cancellation.IsCancellationRequested())
                return Result<void>::Failure(Error{CookErrors::Cancelled.code});
            if (!HasValidCookComposition(request, hasCatalog))
                return Result<void>::Failure(Error{CookErrors::MalformedArtifact.code});
            return ValidatePinnedInputs(request, cancellation);
        }

        /** @brief Executes the real cook pipeline once after request validation and operation admission. */
        [[nodiscard]] Result<AssetCookReport> RunCook(JobSystem &jobs, const CookerCatalogSnapshot &catalog,
                                                      const AssetCookRequest &request, const CancellationToken &cancellation,
                                                      CookOperationScope &operation) {
            const auto records = request.registry.Records();
            if (request.buildOutputStore != nullptr) {
                operation.Publish(BuildOutputRecord{
                    .timestampUtc = std::chrono::system_clock::now(),
                    .stage = "prepare",
                    .code = DiagnosticCode{"asset.cook.started"},
                    .message = std::format("Cooking {} assets", records.size()),
                });
            }
            auto result = request.dependentPhase ? CookDependentRecords(jobs, catalog, request, cancellation, operation)
                                                 : CookRegistryRecords(jobs, catalog, request, records, cancellation, operation);
            if (result.HasError())
                operation.RecordError(result.ErrorValue());
            return result;
        }
    }  // namespace

    /** @copydoc AssetCookActivity::AssetCookActivity */
    AssetCookActivity::AssetCookActivity(std::unique_ptr<Detail::CookOperationScope> scope) noexcept : scope_(std::move(scope)) {}

    /** @copydoc AssetCookActivity::AssetCookActivity */
    AssetCookActivity::AssetCookActivity(AssetCookActivity &&other) noexcept = default;

    /** @copydoc AssetCookActivity::~AssetCookActivity */
    AssetCookActivity::~AssetCookActivity() = default;

    /** @copydoc AssetCookActivity::Begin */
    Result<AssetCookActivity> AssetCookActivity::Begin(const AssetCookRequest &request, const CancellationToken &cancellation,
                                                       std::string title, std::string phase) {
        auto scope = std::make_unique<CookOperationScope>(request.operationStore, request.buildOutputStore, cancellation, request.progress);
        auto session = BeginOutputSession(request.buildOutputStore);
        if (session.HasError())
            return Result<AssetCookActivity>::Failure(session.ErrorValue());
        auto id = BeginCookOperation(request, std::move(title), phase);
        if (id.HasError())
            return Result<AssetCookActivity>::Failure(id.ErrorValue());
        scope->SetIdentities(session.Value().value_or(BuildOutputSessionId{}), id.Value(), phase);
        return Result<AssetCookActivity>::Success(AssetCookActivity{std::move(scope)});
    }

    /** @copydoc AssetCookActivity::Update */
    void AssetCookActivity::Update(std::string phase, std::string message, const float progress) {
        if (scope_)
            scope_->Update(std::move(phase), std::move(message), progress);
    }

    /** @copydoc AssetCookActivity::FailPreparation */
    void AssetCookActivity::FailPreparation(Error error, BuildOutputRecord record) noexcept {
        if (scope_)
            scope_->FailPreparation(std::move(error), std::move(record));
    }

    /** @copydoc AssetCookService::AssetCookService */
    AssetCookService::AssetCookService(JobSystem &jobs, std::shared_ptr<const CookerCatalogSnapshot> catalog)
        : jobs_(jobs), catalog_(std::move(catalog)) {}

    /** @copydoc AssetCookService::Cook */
    Result<AssetCookReport> AssetCookService::Cook(const AssetCookRequest &request, const CancellationToken &cancellation) {
        if (auto validated = ValidateCookRequest(request, static_cast<bool>(catalog_), cancellation); validated.HasError())
            return Result<AssetCookReport>::Failure(validated.ErrorValue());
        auto session = BeginOutputSession(request.buildOutputStore);
        if (session.HasError())
            return Result<AssetCookReport>::Failure(session.ErrorValue());
        auto operationId = BeginCookOperation(request, "Cook assets", "prepare", request.registry.Records().size());
        if (operationId.HasError())
            return Result<AssetCookReport>::Failure(operationId.ErrorValue());
        CookOperationScope operation{request.operationStore, request.buildOutputStore, cancellation, request.progress};
        operation.SetIdentities(session.Value().value_or(BuildOutputSessionId{}), operationId.Value(), "prepare");
        return RunCook(jobs_, *catalog_, request, cancellation, operation);
    }

    /** @copydoc AssetCookService::CookPrepared */
    Result<AssetCookReport> AssetCookService::CookPrepared(const AssetCookRequest &request, AssetCookActivity activity) {
        auto scope = std::move(activity.scope_);
        if (!scope || !scope->CanCook(request.operationStore, request.buildOutputStore))
            return Result<AssetCookReport>::Failure(MakeError(CookErrors::OperationAdmissionFailed));
        const auto &cancellation = scope->Cancellation();
        if (auto validated = ValidateCookRequest(request, static_cast<bool>(catalog_), cancellation); validated.HasError()) {
            scope->RecordError(validated.ErrorValue());
            return Result<AssetCookReport>::Failure(validated.ErrorValue());
        }
        scope->Update("prepare", "Cooking assets", 0.15F);
        return RunCook(jobs_, *catalog_, request, cancellation, *scope);
    }

}  // namespace Horo::Assets
