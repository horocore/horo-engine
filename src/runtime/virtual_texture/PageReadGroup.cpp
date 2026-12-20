#include "Horo/VirtualTexture/PageReadGroup.h"

#include <algorithm>
#include <new>
#include <stdexcept>

namespace Horo::VirtualTexture {
    namespace {
        /** @brief Consumer cancellation never propagates directly to the shared worker. */
        bool Cancelled(const PageConsumer &consumer) noexcept {
            return consumer.cancellation.IsCancellationRequested();
        }

        /** @brief Keeps the delivery phase consistent with the error returned to the owner. */
        PageReadPhase FailurePhase(const Error &error) noexcept {
            if (error.code.Value() == ImportErrors::Stale.code.Value())
                return PageReadPhase::Stale;
            if (error.code.Value() == ExtractionCancelled.code.Value())
                return PageReadPhase::Cancelled;
            return PageReadPhase::Failed;
        }
    }  // namespace

    /** @copydoc DecodedPageDemand::ConsumerId */
    std::optional<std::uint64_t> DecodedPageDemand::ConsumerId(const std::size_t index) const noexcept {
        if (index >= consumers_.size())
            return std::nullopt;
        return consumers_[index].id;
    }

    /** @copydoc DecodedPageDemand::Borrow */
    Result<std::span<const std::byte>> DecodedPageDemand::Borrow(const PageProvider &active, const PageReadScope &current,
                                                                 const PageConsumer &consumer) const & {
        using Return = Result<std::span<const std::byte>>;
        if (scope_ != current || !active.Matches(current.request, page_))
            return Return::Failure(MakeError(ImportErrors::Stale));
        const auto registration = std::ranges::find(consumers_, consumer);
        if (registration == consumers_.end())
            return Return::Failure(MakeError(ImportErrors::Stale, "Use the original page consumer registration."));
        if (Cancelled(*registration))
            return Return::Failure(MakeError(ExtractionCancelled));
        return Return::Success(page_.bytes);
    }

    /** @copydoc PageReadGroup::PageReadGroup */
    PageReadGroup::PageReadGroup(PageReadScope scope, const std::size_t maximumConsumers)
        : scope_(std::move(scope)), maximumConsumers_(maximumConsumers) {
        consumers_.reserve(maximumConsumers);
    }

    /** @copydoc PageReadGroup::Begin */
    Result<std::unique_ptr<PageReadGroup>> PageReadGroup::Begin(const PageProvider &provider, const JobSystem &jobs, PageReadScope scope,
                                                                PageConsumer first, const std::size_t maximumConsumers) try {
        using Return = Result<std::unique_ptr<PageReadGroup>>;
        if (!first.id || !scope.descriptorGeneration || !scope.deviceGeneration || !scope.reservation || !scope.reservationGeneration)
            return Return::Failure(MakeError(ImportErrors::InvalidSource, "Specify a live consumer and complete demand generations."));
        if (Cancelled(first))
            return Return::Failure(MakeError(ExtractionCancelled));
        if (!maximumConsumers)
            return Return::Failure(MakeError(ImportErrors::Capacity, "Reserve at least one page consumer."));

        auto group = std::unique_ptr<PageReadGroup>(new PageReadGroup(std::move(scope), maximumConsumers));
        group->consumers_.push_back(std::move(first));
        auto job = provider.ReadAsync(jobs, group->scope_.request);
        if (job.HasError())
            return Return::Failure(job.ErrorValue());
        group->job_.emplace(std::move(job).Value());
        return Return::Success(std::move(group));
    } catch (const std::bad_alloc &) {  // Use the same capacity error as page allocation.

        return Result<std::unique_ptr<PageReadGroup>>::Failure(MakeError(ImportErrors::Capacity));
    } catch (const std::length_error &) {
        return Result<std::unique_ptr<PageReadGroup>>::Failure(MakeError(ImportErrors::Capacity));
    }

    /** @copydoc PageReadGroup::Join */
    Result<void> PageReadGroup::Join(const PageProvider &active, const PageReadScope &requested, PageConsumer consumer) {
        if (!job_)
            return Result<void>::Failure(MakeError(PageReadErrors::Closed));
        if (requested != scope_ || active.Identity() != scope_.request.generation)
            return Result<void>::Failure(MakeError(ImportErrors::Stale));
        if (!consumer.id)
            return Result<void>::Failure(MakeError(ImportErrors::InvalidSource, "Specify a nonzero page consumer."));
        if (Cancelled(consumer))
            return Result<void>::Failure(MakeError(ExtractionCancelled));
        const auto found = std::ranges::find(consumers_, consumer.id, &PageConsumer::id);
        if (found != consumers_.end()) {
            if (*found != consumer)
                return Result<void>::Failure(MakeError(ImportErrors::Stale, "Do not rebind a page consumer identity."));
            return Result<void>::Success();
        }
        if (consumers_.size() == maximumConsumers_)
            return Result<void>::Failure(MakeError(ImportErrors::Capacity, "The page consumer reservation is full."));
        // A terminal failure still belongs to the original consumers until Poll releases their reservation.
        auto snapshot = job_->Snapshot();
        if (!snapshot)
            return Result<void>::Failure(MakeError(PageReadErrors::Closed));
        if (auto &terminal = snapshot->terminalResult; terminal) {
            if (terminal->state == JobState::Cancelled)
                return Result<void>::Failure(MakeError(ExtractionCancelled));
            if (terminal->error)
                return Result<void>::Failure(std::move(*terminal->error));
        }
        consumers_.push_back(std::move(consumer));
        ++registeredConsumers_;
        return Result<void>::Success();
    }

    /** @copydoc PageReadGroup::Poll */
    Result<std::optional<DecodedPageDemand>> PageReadGroup::Poll(const PageProvider &active, const PageReadScope &current) {
        using Return = Result<std::optional<DecodedPageDemand>>;
        if (!job_)
            return Return::Failure(MakeError(PageReadErrors::Closed));
        if (current != scope_) {
            Finish(PageReadPhase::Stale);
            return Return::Failure(MakeError(ImportErrors::Stale));
        }
        if (std::ranges::all_of(consumers_, Cancelled)) {
            Shutdown();
            return Return::Failure(MakeError(ExtractionCancelled));
        }
        auto result = job_->Poll(active, current.request);
        if (result.HasValue() && !result.Value())
            return Return::Success(std::nullopt);
        if (result.HasError()) {
            Finish(FailurePhase(result.ErrorValue()));
            return Return::Failure(std::move(result).ErrorValue());
        }
        std::erase_if(consumers_, Cancelled);
        if (consumers_.empty()) {
            Finish(PageReadPhase::Cancelled);
            return Return::Failure(MakeError(ExtractionCancelled));
        }
        DecodedPageDemand delivery{scope_, std::move(result).Value().value(), std::move(consumers_)};
        Finish(PageReadPhase::Decoded);
        return Return::Success(std::move(delivery));
    }

    /** @copydoc PageReadGroup::Finish */
    void PageReadGroup::Finish(const PageReadPhase phase) {
        if (!job_)
            return;
        job_.reset();
        consumers_.clear();
        phase_ = phase;
    }

    /** @copydoc PageReadGroup::Shutdown */
    void PageReadGroup::Shutdown() {
        Finish(PageReadPhase::Cancelled);
    }
}  // namespace Horo::VirtualTexture
