#include "Horo/WorldStreaming/StreamingCellAssetRequest.h"

#include "Horo/Assets/AssetProvider.h"
#include "Horo/Assets/AssetRegistrySnapshot.h"
#include "Horo/WorldStreaming/WorldStreamingErrors.h"
#include "WorldStreamingInternal.h"

#include <algorithm>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <utility>

namespace Horo::WorldStreaming {
    namespace {
        [[nodiscard]] bool IsKnown(const StreamingCellAssetRequestLifecycle value) noexcept {
            return value < StreamingCellAssetRequestLifecycle::Count;
        }

        [[nodiscard]] const WorldPartitionCellDescriptor *FindCell(const CookedWorldIndexManifest &manifest, const StreamingCellId &cell) {
            const auto cells = manifest.Descriptor().Cells();
            const auto found = std::ranges::lower_bound(cells, cell, StreamingCellCanonicalLess{}, &WorldPartitionCellDescriptor::id);
            return found != cells.end() && found->id == cell ? std::to_address(found) : nullptr;
        }

        [[nodiscard]] std::optional<std::size_t> FindManifestCellIndex(const CookedWorldIndexManifest &manifest,
                                                                       const StreamingCellId &cell) {
            const auto cells = manifest.Cells();
            const auto found = std::ranges::lower_bound(cells, cell, StreamingCellCanonicalLess{}, &CookedWorldCellManifestEntry::cell);
            if (found == cells.end() || found->cell != cell)
                return std::nullopt;
            return static_cast<std::size_t>(found - cells.begin());
        }

        [[nodiscard]] bool Matches(const CookedWorldCellManifestEntry &manifest,
                                   const StreamingCellCandidateManifestRecord &candidate) noexcept {
            return manifest.cell == candidate.cell && manifest.uncompressedSize == candidate.uncompressedSize &&
                   manifest.compressedSize == candidate.compressedSize && manifest.payloadCrc32 == candidate.payloadCrc32 &&
                   manifest.artifactHash == candidate.artifactHash;
        }

        [[nodiscard]] bool IsTerminal(const Assets::AssetLoadState state) noexcept {
            using enum Assets::AssetLoadState;
            return state == Succeeded || state == Failed || state == Cancelled;
        }

        /** @brief Compares exact candidate publication facts before any child read is admitted. */
        [[nodiscard]] bool MatchesCandidatePublication(const CookedWorldIndexManifest &manifest, const StreamingCellCandidate &candidate,
                                                       const StreamingCellId cell) {
            const auto manifestCell = FindManifestCellIndex(manifest, cell);
            const auto *descriptorCell = FindCell(manifest, cell);
            return manifestCell && descriptorCell && Matches(manifest.Cells()[*manifestCell], candidate.ManifestEntry()) &&
                   descriptorCell->package.chunkAsset == candidate.ChunkAsset() &&
                   std::ranges::equal(manifest.HardDependencies(*manifestCell), candidate.HardDependencies());
        }

        /** @brief Summarizes child terminal facts without changing cancellation or ownership state. */
        struct ChildLoadSummary final {
            bool loading{};
            bool failed{};
            bool cancelled{};
        };

        [[nodiscard]] ChildLoadSummary SummarizeChildren(const std::span<const Assets::AssetLoadHandle> handles) {
            ChildLoadSummary summary;
            for (const auto &handle : handles) {
                const auto state = handle.State();
                summary.loading = summary.loading || !IsTerminal(state);
                summary.failed = summary.failed || state == Assets::AssetLoadState::Failed;
                summary.cancelled = summary.cancelled || state == Assets::AssetLoadState::Cancelled;
            }
            return summary;
        }

        /** @brief Reserves the entire output before consuming a child so allocation failure remains retryable. */
        [[nodiscard]] bool ReserveResults(StreamingCellAssetBatch &batch, std::size_t count) {
            if (count > batch.assets.max_size())
                return false;
            try {
                batch.assets.reserve(count);
                return true;
            } catch (const std::bad_alloc &) {
                return false;
            }
        }

        /** @brief Releases all service-retained payloads, preserving the first failure ahead of sibling cancellations. */
        [[nodiscard]] std::optional<Error> DrainChildren(std::vector<Assets::AssetLoadHandle> children,
                                                         const StreamingCellAssetRequestState terminal, StreamingCellAssetBatch *batch) {
            std::optional<Error> error;
            for (auto &child : children) {
                auto loaded = child.TakeResult();
                if (loaded.HasError()) {
                    if (!error && (terminal != StreamingCellAssetRequestState::Failed || child.State() == Assets::AssetLoadState::Failed))
                        error = std::move(loaded).ErrorValue();
                } else if (batch) {
                    auto value = std::move(loaded).Value();
                    batch->assets.emplace_back(value.id, std::move(value.bytes));
                }
            }
            return error;
        }

        /** @brief Resolve a drained request once, giving child failures precedence over cancellation and stale authority. */
        [[nodiscard]] Result<StreamingCellAssetBatch> FinishBatch(StreamingCellAssetBatch batch,
                                                                  const StreamingCellAssetRequestState terminal, const bool current,
                                                                  std::optional<Error> error) {
            if (error)
                return Result<StreamingCellAssetBatch>::Failure(std::move(*error));
            if (terminal == StreamingCellAssetRequestState::Cancelled)
                return Internal::Failure<StreamingCellAssetBatch>(WorldStreamingErrors::CellAssetRequestCancelled);
            if (!current)
                return Internal::Failure<StreamingCellAssetBatch>(WorldStreamingErrors::CellAssetRequestStale);
            return Result<StreamingCellAssetBatch>::Success(std::move(batch));
        }

        [[nodiscard]] Result<void> ValidateAdmissionContext(const CookedWorldIndexManifest &manifest,
                                                            const StreamingCellCandidate &candidate,
                                                            const StreamingCellAssetRequestContext &context) {
            if (!IsKnown(context.lifecycle) || !context.request.IsValid() || !context.operation.IsValid() || context.maximumRequests == 0)
                return Internal::Failure<void>(WorldStreamingErrors::CellAssetRequestInvalid);
            if (context.lifecycle != StreamingCellAssetRequestLifecycle::Active)
                return Internal::Failure<void>(WorldStreamingErrors::CellAssetRequestLifecycleUnavailable);
            if (context.operation != candidate.Operation() || context.operation.fence.partition != manifest.Descriptor().Partition())
                return Internal::Failure<void>(WorldStreamingErrors::CellAssetRequestStale);
            if (!MatchesCandidatePublication(manifest, candidate, context.operation.fence.cell))
                return Internal::Failure<void>(WorldStreamingErrors::CellAssetRequestStale);
            if (candidate.HardDependencies().size() >= context.maximumRequests)
                return Internal::Failure<void>(WorldStreamingErrors::CellAssetRequestCapacityExceeded);
            return Result<void>::Success();
        }

        [[nodiscard]] Result<std::vector<Assets::AssetId>> ResolveRequestAssets(const CookedWorldIndexManifest &manifest,
                                                                                const StreamingCellCandidate &candidate,
                                                                                const Assets::AssetRegistrySnapshot &registry) {
            std::vector<Assets::AssetId> assets;
            assets.reserve(candidate.HardDependencies().size() + 1U);
            assets.push_back(candidate.ChunkAsset());
            for (const auto &dependency : candidate.HardDependencies()) {
                const auto *cell = FindCell(manifest, dependency);
                if (!cell)
                    return Internal::Failure<std::vector<Assets::AssetId>>(WorldStreamingErrors::CellAssetRequestUnavailable);
                assets.push_back(cell->package.chunkAsset);
            }
            for (const auto &asset : assets)
                if (!registry.Find(asset))
                    return Internal::Failure<std::vector<Assets::AssetId>>(WorldStreamingErrors::CellAssetRequestUnavailable);
            return Result<std::vector<Assets::AssetId>>::Success(std::move(assets));
        }
    }  // namespace

    struct StreamingCellAssetRequest::StateData final {
        StreamingCellAssetRequestId request;
        StreamingCellOperationHandle operation;
        Assets::AssetRegistrySnapshot registry;
        CancellationSource cancellation;
        std::vector<Assets::AssetLoadHandle> handles;
        mutable std::mutex mutex;
        bool cancellationRequested{};
        std::optional<StreamingCellAssetRequestState> consumedState;

        /** @brief Drains a terminal tree exactly once while the controller holds the request mutex. */
        [[nodiscard]] Result<StreamingCellAssetBatch> Consume(bool current);

        [[nodiscard]] StreamingCellAssetRequestState RefreshState() {
            using enum StreamingCellAssetRequestState;
            if (consumedState)
                return *consumedState;
            const auto summary = SummarizeChildren(handles);
            if (summary.loading) {
                if ((summary.failed || summary.cancelled) && !cancellationRequested)
                    CancelChildren();
                return cancellationRequested ? Cancelling : Loading;
            }
            if (summary.failed)
                return Failed;
            if (summary.cancelled || cancellationRequested)
                return Cancelled;
            return Ready;
        }

        void CancelChildren() {
            cancellationRequested = true;
            cancellation.RequestCancellation();
            for (auto &handle : handles)
                static_cast<void>(handle.RequestCancel());
        }

        void CancelRoot() noexcept {
            cancellationRequested = true;
            cancellation.RequestCancellation();
        }
    };

    StreamingCellAssetRequest::StreamingCellAssetRequest(std::shared_ptr<StateData> state) noexcept : state_(std::move(state)) {}

    /** @copydoc StreamingCellAssetRequest::~StreamingCellAssetRequest */
    StreamingCellAssetRequest::~StreamingCellAssetRequest() {
        if (state_)
            state_->CancelRoot();
    }

    /** @copydoc StreamingCellAssetRequest::operator= */
    StreamingCellAssetRequest &StreamingCellAssetRequest::operator=(StreamingCellAssetRequest &&other) noexcept {
        if (this == &other)
            return *this;
        if (state_)
            state_->CancelRoot();
        state_ = std::move(other.state_);
        return *this;
    }

    /** @copydoc StreamingCellAssetRequest::State */
    StreamingCellAssetRequestState StreamingCellAssetRequest::State() const {
        if (!state_)
            return StreamingCellAssetRequestState::Failed;
        std::scoped_lock lock{state_->mutex};
        return state_->RefreshState();
    }

    /** @copydoc StreamingCellAssetRequest::RequestCancel */
    Result<void> StreamingCellAssetRequest::RequestCancel() {
        if (!state_)
            return Internal::Failure<void>(WorldStreamingErrors::CellAssetRequestLifecycleUnavailable);
        std::scoped_lock lock{state_->mutex};
        if (state_->consumedState)
            return Internal::Failure<void>(WorldStreamingErrors::CellAssetRequestConsumed);
        state_->CancelChildren();
        return Result<void>::Success();
    }

    /** @copydoc StreamingCellAssetRequest::TakeResult */
    Result<StreamingCellAssetBatch> StreamingCellAssetRequest::TakeResult() {
        if (!state_)
            return Internal::Failure<StreamingCellAssetBatch>(WorldStreamingErrors::CellAssetRequestLifecycleUnavailable);
        std::scoped_lock lock{state_->mutex};
        return state_->Consume(true);
    }

    /** @copydoc StreamingCellAssetRequest::TakeCurrentResult */
    Result<StreamingCellAssetBatch> StreamingCellAssetRequest::TakeCurrentResult(const StreamingCellAssetRequestId request,
                                                                                 const StreamingCellOperation &operation,
                                                                                 const Assets::AssetRegistrySnapshot &registry) {
        if (!state_)
            return Internal::Failure<StreamingCellAssetBatch>(WorldStreamingErrors::CellAssetRequestLifecycleUnavailable);
        if (!request.IsValid() || registry.Revision().value == 0)
            return Internal::Failure<StreamingCellAssetBatch>(WorldStreamingErrors::CellAssetRequestInvalid);
        std::scoped_lock lock{state_->mutex};
        // Revision counters restart for a replacement registry. Both snapshots pin their nonempty record storage during comparison.
        const bool current =
            request == state_->request && operation.Handle() == state_->operation && operation.Kind() == StreamingCellOperationKind::Load &&
            operation.State() == StreamingCellOperationState::Preparing && registry.Revision() == state_->registry.Revision() &&
            registry.Records().data() == state_->registry.Records().data();
        return state_->Consume(current);
    }

    /** @copydoc StreamingCellAssetRequest::StateData::Consume */
    Result<StreamingCellAssetBatch> StreamingCellAssetRequest::StateData::Consume(const bool current) {
        using enum StreamingCellAssetRequestState;
        if (consumedState)
            return Internal::Failure<StreamingCellAssetBatch>(WorldStreamingErrors::CellAssetRequestConsumed);
        const auto terminal = RefreshState();
        if (terminal == Loading || terminal == Cancelling)
            return Internal::Failure<StreamingCellAssetBatch>(WorldStreamingErrors::CellAssetRequestNotReady);
        StreamingCellAssetBatch batch{request, operation, registry.Revision(), {}};
        const bool collect = current && terminal == Ready;
        if (collect && !ReserveResults(batch, handles.size()))
            return Internal::Failure<StreamingCellAssetBatch>(WorldStreamingErrors::CellAssetRequestCapacityExceeded);
        consumedState = terminal;
        registry = {};
        auto error = DrainChildren(std::move(handles), terminal, collect ? &batch : nullptr);
        return FinishBatch(std::move(batch), terminal, current, std::move(error));
    }

    /** @copydoc RequestStreamingCellAssets */
    Result<StreamingCellAssetRequest> RequestStreamingCellAssets(Assets::AssetLoadService &service,
                                                                 const Assets::AssetRegistrySnapshot &registry,
                                                                 const CookedWorldIndexManifest &manifest,
                                                                 const StreamingCellCandidate &candidate,
                                                                 const StreamingCellAssetRequestContext &context) {
        if (const auto valid = ValidateAdmissionContext(manifest, candidate, context); valid.HasError())
            return Result<StreamingCellAssetRequest>::Failure(valid.ErrorValue());
        auto resolvedAssets = ResolveRequestAssets(manifest, candidate, registry);
        if (resolvedAssets.HasError())
            return Result<StreamingCellAssetRequest>::Failure(resolvedAssets.ErrorValue());

        auto state = std::make_shared<StreamingCellAssetRequest::StateData>();
        state->request = context.request;
        state->operation = context.operation;
        state->registry = registry;
        state->handles.reserve(resolvedAssets.Value().size());

        const auto cancellation = state->cancellation.Token();
        for (const auto &asset : resolvedAssets.Value()) {
            auto submitted = service.LoadAsync(registry, asset, cancellation);
            if (submitted.HasError()) {
                state->CancelChildren();
                return Result<StreamingCellAssetRequest>::Failure(submitted.ErrorValue());
            }
            state->handles.push_back(std::move(submitted).Value());
        }
        return Result<StreamingCellAssetRequest>::Success(StreamingCellAssetRequest{std::move(state)});
    }

    /** @copydoc RequestStreamingCellAssets */
    Result<StreamingCellAssetRequest> RequestStreamingCellAssets(Assets::AssetLoadService &service,
                                                                 const Assets::AssetRegistrySnapshot &registry,
                                                                 const CookedWorldIndexManifest &manifest,
                                                                 const StreamingCellCandidate &candidate,
                                                                 const StreamingCellAssetRequestContext &context,
                                                                 const WorldPackageCellAdmission &content) {
        const auto &assignment = content.assignment;
        if (const auto valid = ValidateAdmissionContext(manifest, candidate, context); valid.HasError())
            return Result<StreamingCellAssetRequest>::Failure(valid.ErrorValue());
        if (assignment.Partition() != context.operation.fence.partition || assignment.Binding().epoch != context.operation.fence.epoch)
            return Internal::Failure<StreamingCellAssetRequest>(WorldStreamingErrors::PackageChunkStale);
        if (const auto valid = assignment.ValidateCell(manifest, context.operation.fence.cell); valid.HasError())
            return Result<StreamingCellAssetRequest>::Failure(valid.ErrorValue());
        const auto evaluated = EvaluateWorldCellContent(assignment, content.availability, context.operation.fence.cell, content.context);
        if (evaluated.HasError())
            return Result<StreamingCellAssetRequest>::Failure(evaluated.ErrorValue());
        if (!evaluated.Value().IsAvailable())
            return Internal::Failure<StreamingCellAssetRequest>(WorldStreamingErrors::PackageChunkContentMissing);
        return RequestStreamingCellAssets(service, registry, manifest, candidate, context);
    }
}  // namespace Horo::WorldStreaming
