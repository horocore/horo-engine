#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Runtime/Ui/UiErrors.h"
#include "UiAssetDependencyInternal.h"
#include "UiAssetLoadingInternals.h"

#include <algorithm>
#include <array>
#include <new>
#include <thread>
#include <utility>

namespace Horo::Runtime::Ui {
    namespace {
        template <typename T> [[nodiscard]] Result<T> Failure(const ErrorCodeDescriptor &descriptor) {
            return Result<T>::Failure(MakeError(descriptor));
        }
    }  // namespace

    /** @copydoc UiRuntimeAssetLoadResult::CreateInstance */
    Result<UiRuntimeInstance> UiRuntimeAssetLoadResult::CreateInstance(const RuntimeUiInstanceId instance) && {
        return UiRuntimeInstance::Create(std::move(document), instance, std::move(assets));
    }

    /** @copydoc ResolveUiLocalizedAssets */
    Result<void> ResolveUiLocalizedAssets(const UiRuntimeInstance &instance, const UiLocaleFallbackChain &chain,
                                          const std::span<std::optional<Assets::AssetId>> selections) {
        if (instance.State() != UiRuntimeInstanceState::Prepared && instance.State() != UiRuntimeInstanceState::Active)
            return Failure<void>(UiErrors::InstanceStateInvalid);
        if (chain.Locales().empty())
            return Failure<void>(UiErrors::LocaleFallbackChainInvalid);
        const auto bindings = instance.LocalizedAssets();
        if (selections.size() != bindings.size())
            return Failure<void>(UiErrors::CapacityExceeded);

        // Only stage pointers during this owner-thread call. No lease escapes and no output changes on failure.
        std::array<const UiRuntimeAsset *, MaximumUiDocumentLocalizedAssets> staged{};
        for (std::size_t index = 0; index < bindings.size(); ++index) {
            auto &asset = staged[index];
            const auto selected = Internal::SelectLocalizedAsset(bindings[index], chain.Locales(), [&](const Assets::AssetId id) {
                asset = instance.FindAsset(id);
                return asset != nullptr;
            });
            if (selected.HasError())
                return Result<void>::Failure(selected.ErrorValue());
        }
        for (std::size_t index = 0; index < bindings.size(); ++index)
            selections[index] = staged[index] ? std::optional{staged[index]->dependency.asset} : std::nullopt;
        return Result<void>::Success();
    }

    /** @copydoc UiRuntimeAssetLoadHandle::State */
    UiRuntimeAssetLoadState UiRuntimeAssetLoadHandle::State() const noexcept {
        return request_ ? request_->state.load() : UiRuntimeAssetLoadState::Failed;
    }

    /** @copydoc UiRuntimeAssetLoadHandle::HasCurrentPublication */
    bool UiRuntimeAssetLoadHandle::HasCurrentPublication() const noexcept {
        if (State() != UiRuntimeAssetLoadState::Succeeded)
            return false;
        const auto owner = request_->owner.lock();
        return owner && owner->accepting && request_->snapshot.SharesPublication(owner->registry.Snapshot());
    }

    /** @copydoc UiRuntimeAssetLoadHandle::RequestCancel */
    Result<void> UiRuntimeAssetLoadHandle::RequestCancel() {
        if (!request_)
            return Failure<void>(UiErrors::AssetLoadShutdown);
        std::scoped_lock lock{request_->mutex};
        if (UiAssetLoadingDetail::IsTerminal(request_->state.load()))
            return Result<void>::Success();
        UiAssetLoadingDetail::CancelHandles(*request_);
        UiAssetLoadingDetail::CompleteFailure(*request_, MakeError(UiErrors::AssetLoadCancelled), true);
        return Result<void>::Success();
    }

    /** @copydoc UiRuntimeAssetLoadHandle::Wait */
    Result<void> UiRuntimeAssetLoadHandle::Wait() const {
        if (!request_)
            return Failure<void>(UiErrors::AssetLoadShutdown);
        const auto owner = request_->owner.lock();
        if (!owner)
            return UiAssetLoadingDetail::IsTerminal(request_->state.load()) ? Result<void>::Success()
                                                                            : Failure<void>(UiErrors::AssetLoadShutdown);
        while (!UiAssetLoadingDetail::IsTerminal(request_->state.load())) {
            UiAssetLoadingDetail::AdvanceRequest(request_, *owner);
            if (UiAssetLoadingDetail::IsTerminal(request_->state.load()))
                break;
            std::shared_ptr<Assets::AssetLoadHandle> waitFor;
            {
                std::scoped_lock lock{request_->mutex};
                if (request_->rootLoad)
                    waitFor = request_->rootLoad;
                else
                    for (auto &entry : request_->dependencies)
                        if (entry.load) {
                            waitFor = entry.load;
                            break;
                        }
            }
            if (waitFor) {
                if (const Result<void> waited = waitFor->Wait(); waited.HasError()) {
                    std::scoped_lock lock{request_->mutex};
                    if (!UiAssetLoadingDetail::IsTerminal(request_->state.load()))
                        UiAssetLoadingDetail::CompleteFailure(*request_, UiAssetLoadingDetail::TranslateLoadError(waited.ErrorValue()));
                    return waited;
                }
            } else {
                std::this_thread::yield();
            }
        }
        UiAssetLoadingDetail::DrainRequest(request_);
        return Result<void>::Success();
    }

    /** @copydoc UiRuntimeAssetLoadHandle::TakeResult */
    Result<UiRuntimeAssetLoadResult> UiRuntimeAssetLoadHandle::TakeResult() {
        if (!request_)
            return Failure<UiRuntimeAssetLoadResult>(UiErrors::AssetLoadShutdown);
        if (const auto owner = request_->owner.lock())
            UiAssetLoadingDetail::AdvanceRequest(request_, *owner);
        std::scoped_lock lock{request_->mutex};
        if (!UiAssetLoadingDetail::IsTerminal(request_->state.load()))
            return Failure<UiRuntimeAssetLoadResult>(UiErrors::AssetLoadNotReady);
        if (request_->consumed)
            return Failure<UiRuntimeAssetLoadResult>(UiErrors::AssetLoadConsumed);
        request_->consumed = true;
        if (!request_->result)
            return Failure<UiRuntimeAssetLoadResult>(
                request_->state.load() == UiRuntimeAssetLoadState::Failed ? UiErrors::AssetBudgetExceeded : UiErrors::AssetLoadCancelled);
        return std::move(*request_->result);
    }

    /** @copydoc UiRuntimeAssetLoadService::UiRuntimeAssetLoadService */
    UiRuntimeAssetLoadService::UiRuntimeAssetLoadService(Assets::AssetRegistry &registry, Assets::AssetLoadService &loads,
                                                         const UiRuntimeAssetLoadLimits limits)
        : state_(std::make_shared<State>(registry, loads, limits)) {}

    UiRuntimeAssetLoadService::~UiRuntimeAssetLoadService() {
        Shutdown();
        state_.reset();
    }

    /** @copydoc UiRuntimeAssetLoadService::LoadAsync */
    Result<UiRuntimeAssetLoadHandle> UiRuntimeAssetLoadService::LoadAsync(UiRuntimeAssetLoadRequest request,
                                                                          const CancellationToken &parentCancellation) {
        if (!state_)
            return Failure<UiRuntimeAssetLoadHandle>(UiErrors::AssetLoadShutdown);
        return LoadAsync(state_->registry.Snapshot(), std::move(request), parentCancellation);
    }

    /** @copydoc UiRuntimeAssetLoadService::LoadAsync */
    Result<UiRuntimeAssetLoadHandle> UiRuntimeAssetLoadService::LoadAsync(const Assets::AssetRegistrySnapshot &snapshot,
                                                                          UiRuntimeAssetLoadRequest request,
                                                                          const CancellationToken &parentCancellation) {
        if (!state_ || !state_->limits.IsValid())
            return Failure<UiRuntimeAssetLoadHandle>(UiErrors::AssetBudgetExceeded);
        if (parentCancellation.IsCancellationRequested())
            return Failure<UiRuntimeAssetLoadHandle>(UiErrors::AssetLoadCancelled);
        if (const auto valid = ValidateUiCanvasAssetReference(request.canvas); valid.HasError())
            return Result<UiRuntimeAssetLoadHandle>::Failure(valid.ErrorValue());
        if (request.target && !request.target->IsValid())
            return Failure<UiRuntimeAssetLoadHandle>(UiErrors::AssetTargetMismatch);
        if (!snapshot.SharesPublication(state_->registry.Snapshot()))
            return Failure<UiRuntimeAssetLoadHandle>(UiErrors::AssetRegistryStale);
        const auto *record = snapshot.Find(request.canvas.asset);
        if (record == nullptr)
            return Failure<UiRuntimeAssetLoadHandle>(UiErrors::AssetMissing);
        if (request.expectedAssetType.Value().empty())
            request.expectedAssetType = record->type;
        if (record->type != request.expectedAssetType)
            return Failure<UiRuntimeAssetLoadHandle>(UiErrors::AssetTypeMismatch);

        std::scoped_lock lock{state_->mutex};
        if (!state_->accepting)
            return Failure<UiRuntimeAssetLoadHandle>(UiErrors::AssetLoadShutdown);
        std::erase_if(state_->requests, UiAssetLoadingDetail::CanRetire);
        if (state_->requests.size() >= state_->limits.maximumOutstanding)
            return Failure<UiRuntimeAssetLoadHandle>(UiErrors::AssetLoadQueueFull);
        auto submitted = state_->loads.LoadAsync(snapshot, request.canvas.asset, parentCancellation);
        if (submitted.HasError())
            return Result<UiRuntimeAssetLoadHandle>::Failure(UiAssetLoadingDetail::TranslateLoadError(submitted.ErrorValue()));

        Assets::AssetLoadHandle rootLoad = std::move(submitted).Value();
        std::shared_ptr<UiRuntimeAssetLoadHandle::Request> operation;
        try {
            operation = std::make_shared<UiRuntimeAssetLoadHandle::Request>();
            operation->owner = state_;
            operation->request = std::move(request);
            operation->snapshot = snapshot;
            operation->parentCancellation = parentCancellation;
            operation->rootLoad = std::make_shared<Assets::AssetLoadHandle>(std::move(rootLoad));
            operation->activeLoads = 1;
            operation->state.store(UiRuntimeAssetLoadState::LoadingDocument);
            state_->requests.push_back(operation);
            return Result<UiRuntimeAssetLoadHandle>::Success(UiRuntimeAssetLoadHandle{std::move(operation)});
        } catch (const std::bad_alloc &) {
            if (operation)
                UiAssetLoadingDetail::CancelHandles(*operation);
            static_cast<void>(rootLoad.RequestCancel());
            return Failure<UiRuntimeAssetLoadHandle>(UiErrors::AssetBudgetExceeded);
        }
    }

    /** @copydoc UiRuntimeAssetLoadService::Advance */
    Result<void> UiRuntimeAssetLoadService::Advance() {
        if (!state_)
            return Result<void>::Success();
        std::vector<std::shared_ptr<UiRuntimeAssetLoadHandle::Request>> requests;
        try {
            std::scoped_lock lock{state_->mutex};
            requests = state_->requests;
        } catch (const std::bad_alloc &) {
            return Failure<void>(UiErrors::AssetBudgetExceeded);
        }
        for (const auto &request : requests)
            UiAssetLoadingDetail::AdvanceRequest(request, *state_);
        {
            std::scoped_lock lock{state_->mutex};
            std::erase_if(state_->requests, UiAssetLoadingDetail::CanRetire);
        }
        return Result<void>::Success();
    }

    /** @copydoc UiRuntimeAssetLoadService::Shutdown */
    void UiRuntimeAssetLoadService::Shutdown() noexcept {
        if (!state_)
            return;
        std::scoped_lock serviceLock{state_->mutex};
        if (!state_->accepting && state_->requests.empty())
            return;
        state_->accepting = false;
        for (const auto &request : state_->requests) {
            std::scoped_lock lock{request->mutex};
            if (!UiAssetLoadingDetail::IsTerminal(request->state.load())) {
                UiAssetLoadingDetail::CancelHandles(*request);
                UiAssetLoadingDetail::CompleteFailure(*request, MakeError(UiErrors::AssetLoadCancelled), true);
            }
        }
        for (const auto &request : state_->requests)
            UiAssetLoadingDetail::DrainRequest(request);
        state_->requests.clear();
    }
}  // namespace Horo::Runtime::Ui
