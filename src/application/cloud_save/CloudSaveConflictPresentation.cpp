#include "Horo/Application/CloudSaveConflictPresentation.h"

#include "Horo/Runtime/Save/SaveErrors.h"

#include <new>
#include <utility>

namespace Horo::Application {
    /** @copydoc CloudSavePanelView::Allows */
    bool CloudSavePanelView::Allows(const CloudSavePanelAction action) const noexcept {
        using enum CloudSavePanelAction;
        switch (action) {
            case Defer:
                return true;
            case Retry:
                return available.retry;
            case KeepBoth:
                return available.keepBoth;
            case KeepLocal:
                return available.keepLocal;
            case KeepRemote:
                return available.keepRemote;
        }
        return false;
    }

    /** @copydoc CloudSaveConflictPresenter::Publish */
    Result<CloudSavePanelSnapshot> CloudSaveConflictPresenter::Publish(const CloudSavePanelStatus status, const CloudSavePanelPolicy policy,
                                                                       const CloudSaveConflictReview *review) {
        using Response = Result<CloudSavePanelSnapshot>;
        using enum CloudSavePanelStatus;
        current_.reset();
        review_.reset();
        if (status > Review || (status == Review) != (review != nullptr))
            return Response::Failure(MakeError(Runtime::SaveErrors::OperationInvalid));
        try {
            CloudSavePanelView view{.status = status};
            if (review) {
                view.comparison = review->Comparison();
                if (view.comparison->relation == Runtime::SaveCloudHeadRelation::SamePublication)
                    return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataStale));
                view.available = policy;
                review_.emplace(*review);
            } else if (status == Offline || status == Quota) {
                view.available.retry = policy.retry;
            }
            current_ = std::make_shared<const CloudSavePanelView>(std::move(view));
            return Response::Success(current_);
        } catch (const std::bad_alloc &) {
            review_.reset();
            return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataAllocationFailed));
        }
    }

    /** @copydoc CloudSaveConflictPresenter::Submit */
    Result<CloudSavePanelDecision> CloudSaveConflictPresenter::Submit(const CloudSavePanelSnapshot &shown,
                                                                      const CloudSavePanelAction action) {
        using Response = Result<CloudSavePanelDecision>;
        using enum CloudSavePanelAction;
        if (!current_ || current_ != shown)
            return Response::Failure(MakeError(Runtime::SaveErrors::CloudMetadataStale));
        if (!current_->Allows(action))
            return Response::Failure(MakeError(Runtime::SaveErrors::OperationInvalid));
        current_.reset();
        auto review = std::exchange(review_, std::nullopt);
        if (action == Defer)
            return Response::Success(CloudSaveDeferred{});
        if (action == Retry)
            return Response::Success(CloudSaveRetry{});
        const auto choice = action == KeepLocal    ? CloudSaveConflictChoice::KeepLocal
                            : action == KeepRemote ? CloudSaveConflictChoice::KeepRemote
                                                   : CloudSaveConflictChoice::KeepBoth;
        return Response::Success(CloudSaveManualConfirmation{std::move(*review), choice});
    }
}  // namespace Horo::Application
