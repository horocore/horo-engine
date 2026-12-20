#include "Horo/VirtualTexture/PagePriority.h"

#include <algorithm>
#include <bit>
#include <cstdlib>

namespace Horo::VirtualTexture {
    namespace {
        /** @brief Check the view separately from the page read's runtime generations. */
        bool Current(const PageDemandSource &source, const PageReadScope &scope, std::uint64_t frame, std::uint64_t maximumAge) noexcept {
            return source.generation == scope.request.generation && source.descriptorGeneration == scope.descriptorGeneration &&
                   source.deviceGeneration == scope.deviceGeneration && source.sourceFrame <= frame &&
                   frame - source.sourceFrame <= maximumAge;
        }

        /** @brief Match detached observations to the active read before interpreting any candidate. */
        Result<void> ValidatePriorityInputs(const PageProvider &provider, const PageDemandSource &expected, const PageDemandBatch &batch,
                                            const PendingPageRead &pending, std::uint64_t frame, const PagePriorityPolicy &policy) {
            using Return = Result<void>;
            if (policy.version != 1 || policy.bias < -255 || policy.bias > 255)
                return Return::Failure(
                    MakeError(ImportErrors::InvalidSource, "Specify version one priority settings and a valid observation scope."));
            if (auto check = ValidatePageDemandSource(provider, expected, batch.source); check.HasError())
                return Return::Failure(check.ErrorValue());
            if (!Current(expected, pending.scope, frame, policy.maximumAge))
                return Return::Failure(MakeError(ImportErrors::Stale));
            if (!pending.scope.reservation || !pending.scope.reservationGeneration || !pending.consumer.id)
                return Return::Failure(MakeError(ImportErrors::InvalidSource, "Specify a bound reservation and page consumer."));
            if (const auto summary = batch.Summary(); summary.HasError())
                return Return::Failure(summary.ErrorValue());
            return Return::Success();
        }

        /** @brief Each term saturates independently so repeated samples cannot drown out all other signals. */
        PagePriority Score(const PageDemandCandidate &candidate, const PendingPageRead &pending, std::uint8_t motion,
                           const PagePriorityPolicy &policy) noexcept {
            PagePriority score;
            score.coveragePoints = static_cast<std::uint8_t>(candidate.coverage / 2);
            score.frequencyPoints = static_cast<std::uint8_t>(std::bit_width(candidate.frequency) - 1);
            score.mipPoints = static_cast<std::uint8_t>(std::min(candidate.page.mip, 31U));
            score.motionPoints = static_cast<std::uint8_t>(motion / 8);
            const int raw = score.coveragePoints + score.frequencyPoints + score.mipPoints + score.motionPoints + policy.bias;
            const int bounded = std::clamp(raw, 0, 255);
            score.retained = std::abs(bounded - pending.priority) <= policy.hysteresis;
            score.priority = score.retained ? pending.priority : static_cast<std::uint8_t>(bounded);
            score.mayPrefetch = !pending.required && score.priority >= policy.prefetchThreshold;
            return score;
        }
    }  // namespace

    /** @copydoc ScorePageDemand */
    Result<PagePriority> ScorePageDemand(const PageProvider &provider, const PageDemandSource &expected, const PageDemandBatch &batch,
                                         std::size_t index, const PendingPageRead &pending, std::uint64_t frame, std::uint8_t motion,
                                         const PagePriorityPolicy &policy) {
        using Return = Result<PagePriority>;
        if (const auto valid = ValidatePriorityInputs(provider, expected, batch, pending, frame, policy); valid.HasError())
            return Return::Failure(valid.ErrorValue());
        if (index >= batch.candidates.size())
            return Return::Failure(MakeError(ImportErrors::Capacity, "Select a retained page candidate."));
        const auto &candidate = batch.candidates[index];
        if (!candidate.frequency || candidate.page != pending.scope.request.page)
            return Return::Failure(MakeError(ImportErrors::InvalidSource, "Match a positive observation to the pending page."));
        if (pending.consumer.cancellation.IsCancellationRequested())
            return Return::Failure(MakeError(ExtractionCancelled));
        if (auto validated = provider.ValidateRead(pending.scope.request); validated.HasError())
            return Return::Failure(validated.ErrorValue());
        return Return::Success(Score(candidate, pending, motion, policy));
    }
}  // namespace Horo::VirtualTexture
