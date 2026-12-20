/**
 * @file
 * @brief Projects committed cook outcomes while containing optional history notification failures.
 */

#include "AssetCookOperationScope.h"

#include "Horo/Foundation/ImmutableFileStorage.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Foundation/OperationStore.h"

#include <AssetErrors.h>
#include <algorithm>
#include <chrono>
#include <exception>
#include <string_view>
#include <utility>

namespace Horo::Assets::Detail {

    /** @copydoc CookOperationScope::CookOperationScope */
    CookOperationScope::CookOperationScope(OperationStore *store, BuildOutputStore *output, const CancellationToken &cancellation,
                                           const AssetCookProgressSink observer)
        : store_(store), output_(output), cancellation_(cancellation), observer_(observer) {}

    /** @copydoc CookOperationScope::~CookOperationScope */
    CookOperationScope::~CookOperationScope() noexcept {
        try {
            FinalizeProjection();
        } catch (const std::exception &) {
            // Optional notification failure cannot change disk commit truth or escape operation cleanup.
            return;
        } catch (...) {
            // Foreign history sinks can throw nonstandard exceptions; retain the same cleanup guarantee.
            return;
        }
    }

    /** @copydoc CookOperationScope::SetIdentities */
    void CookOperationScope::SetIdentities(const BuildOutputSessionId sessionId, const std::optional<OperationId> id,
                                           const std::string_view phase) noexcept {
        sessionId_ = sessionId;
        id_ = id;
        NotifyProgress(phase);
    }

    /** @copydoc CookOperationScope::CanCook */
    bool CookOperationScope::CanCook(OperationStore *store, BuildOutputStore *output) const noexcept {
        return !completed_ && store_ == store && output_ == output;
    }

    /** @copydoc CookOperationScope::Cancellation */
    const CancellationToken &CookOperationScope::Cancellation() const noexcept {
        return cancellation_;
    }

    /** @copydoc CookOperationScope::FailPreparation */
    void CookOperationScope::FailPreparation(Error error, BuildOutputRecord record) noexcept {
        if (completed_)
            return;
        completed_ = true;
        const bool cancelled = record.result == BuildOutputResult::Cancelled;
        record.result = cancelled ? BuildOutputResult::Cancelled : BuildOutputResult::Failed;
        try {
            Publish(record);
        } catch (...) {
            // The optional output sink cannot suppress the terminal operation state.
        }
        try {
            if (id_)
                static_cast<void>(store_->Update(*id_, {.state = cancelled ? OperationState::Cancelled : OperationState::Failed,
                                                        .phase = std::move(record.stage),
                                                        .message = error.message,
                                                        .error = std::move(error)}));
        } catch (...) {
            // The host still returns the authoritative preparation failure.
        }
    }

    /** @copydoc CookOperationScope::RecordOutcome */
    void CookOperationScope::RecordOutcome(const bool cancelled) {
        cancelledResult_ = cancelled;
    }

    /** @copydoc CookOperationScope::RecordCommitted */
    void CookOperationScope::RecordCommitted() noexcept {
        committed_ = true;
    }

    /** @copydoc IsCookCancellation */
    bool IsCookCancellation(const Error &error) noexcept {
        const auto &cancelled = CookErrors::Cancelled;
        return error.code.Value() == cancelled.code.Value() &&
               (error.domain.Value().empty() || error.domain.Value() == cancelled.domain.Value());
    }

    /** @copydoc IsCancelledCookOutcome */
    bool IsCancelledCookOutcome(const Error &error) noexcept {
        return IsCookCancellation(error) || IsJobCancelled(error) ||
               ErrorChainContains(error, FileStorageErrors::Cancelled.domain, FileStorageErrors::Cancelled.code);
    }

    /** @copydoc CookOperationScope::RecordError */
    void CookOperationScope::RecordError(const Error &error) {
        cancelledResult_ = IsCancelledCookOutcome(error);
    }

    void CookOperationScope::NotifyProgress(const std::string_view phase) const noexcept {
        if (id_ && observer_.report)
            observer_.report(observer_.context, *id_, phase, progress_);
    }

    /** @copydoc CookOperationScope::Update */
    void CookOperationScope::Update(std::string phase, std::string message, const float progress) {
        if (completed_)
            return;
        progress_ = std::max(progress_, progress);
        NotifyProgress(phase);
        if (store_ != nullptr && id_.has_value())
            static_cast<void>(store_->Update(*id_, OperationUpdate{.state = OperationState::Running,
                                                                   .phase = std::move(phase),
                                                                   .message = std::move(message),
                                                                   .progress = progress_}));
    }

    /** @copydoc CookOperationScope::Succeed */
    void CookOperationScope::Succeed(std::string message) noexcept {
        try {
            Publish(BuildOutputRecord{.timestampUtc = std::chrono::system_clock::now(),
                                      .result = BuildOutputResult::Succeeded,
                                      .stage = "complete",
                                      .code = DiagnosticCode{"asset.cook.succeeded"},
                                      .message = message});
        } catch (const std::exception &) {
            // Optional output allocation failure must not suppress the authoritative success projection.
            CompleteProjection(std::move(message));
            return;
        } catch (...) {
            // Foreign notification failures cannot reverse a committed generation.
            CompleteProjection(std::move(message));
            return;
        }
        CompleteProjection(std::move(message));
    }

    /** @copydoc CookOperationScope::CompleteProjection */
    void CookOperationScope::CompleteProjection(std::string message) noexcept {
        completed_ = true;
        try {
            if (store_ != nullptr && id_.has_value())
                static_cast<void>(store_->Update(*id_, OperationUpdate{.state = OperationState::Succeeded,
                                                                       .phase = "complete",
                                                                       .message = std::move(message),
                                                                       .progress = 1.0F}));
        } catch (const std::exception &) {
            // Terminal history sinks are optional; disk commit remains the cook result's authority.
            return;
        } catch (...) {
            // Nonstandard sink exceptions receive the same terminal truth guarantee.
            return;
        }
    }

    /** @copydoc CookOperationScope::Publish */
    void CookOperationScope::Publish(BuildOutputRecord record) const {
        if (output_ == nullptr || !sessionId_.IsValid())
            return;
        record.sessionId = sessionId_;
        record.operationId = id_;
        output_->Append(std::move(record));
    }

    /** @copydoc CookOperationScope::FinalizeProjection */
    void CookOperationScope::FinalizeProjection() {
        if (completed_ || (!id_ && !sessionId_.IsValid()))
            return;
        if (committed_) {
            Succeed("Cooked generation committed");
            return;
        }
        PublishUncommittedOutcome();
    }

    /** @copydoc CookOperationScope::PublishUncommittedOutcome */
    void CookOperationScope::PublishUncommittedOutcome() {
        const bool cancelled = cancelledResult_.value_or(cancellation_.IsCancellationRequested());
        Publish(BuildOutputRecord{.timestampUtc = std::chrono::system_clock::now(),
                                  .severity = cancelled ? DiagnosticSeverity::Warning : DiagnosticSeverity::Error,
                                  .result = cancelled ? BuildOutputResult::Cancelled : BuildOutputResult::Failed,
                                  .stage = "cook",
                                  .code = DiagnosticCode{cancelled ? "asset.cook.cancelled" : "asset.cook.failed"},
                                  .message = cancelled ? "Cook cancelled" : "Cook failed"});
        if (store_ != nullptr && id_.has_value())
            static_cast<void>(store_->Update(*id_, OperationUpdate{.state = cancelled ? OperationState::Cancelled : OperationState::Failed,
                                                                   .phase = "cook",
                                                                   .message = cancelled ? "Cook cancelled" : "Cook failed"}));
    }

}  // namespace Horo::Assets::Detail
