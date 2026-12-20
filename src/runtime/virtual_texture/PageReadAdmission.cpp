#include "Horo/VirtualTexture/PageReadAdmission.h"

#include <algorithm>
#include <limits>
#include <tuple>

namespace Horo::VirtualTexture {
    namespace {
        auto Coordinate(const PendingPageRead &entry) noexcept {
            const auto page = entry.scope.request.page;
            return std::tuple{page.mip, page.y, page.x};
        }

        bool MatchesAllowance(const PageReadScope &scope, const PageGenerationId &active, const PageReadAllowance &allowance) noexcept {
            return scope.request.generation == active && scope.descriptorGeneration == allowance.descriptorGeneration &&
                   scope.deviceGeneration == allowance.deviceGeneration && scope.reservation == allowance.reservation &&
                   scope.reservationGeneration == allowance.reservationGeneration;
        }

        auto Rank(const PendingPageRead &entry, const PageReadAllowance &allowance) noexcept {
            const auto age = allowance.tick - entry.queuedAt;
            const auto steps = age / allowance.ticksPerPriorityStep;
            const auto remaining = std::numeric_limits<std::uint8_t>::max() - entry.priority;
            const auto priority = entry.priority + std::min<std::uint64_t>(steps, remaining);
            return std::tuple{entry.required, priority, age};
        }

        /** @brief Check policy and queue bounds before accessing the active provider. */
        Result<void> ValidateAllowance(const PageReadAllowance &allowance, std::size_t candidates) {
            if (!allowance.ticksPerPriorityStep || !allowance.descriptorGeneration || !allowance.deviceGeneration ||
                !allowance.reservation || !allowance.reservationGeneration)
                return Result<void>::Failure(
                    MakeError(ImportErrors::InvalidSource, "Specify current generations and a positive aging interval."));
            if (!allowance.maximumConsumers || candidates > allowance.maximumCandidates)
                return Result<void>::Failure(
                    MakeError(ImportErrors::Capacity, "Keep demand within the granted queue and consumer limits."));
            return Result<void>::Success();
        }

        /** @brief Require canonical ordering and current ownership even for cancelled consumers. */
        Result<void> ValidateCandidate(std::span<const PendingPageRead> pending, std::size_t index, const PageGenerationId &active,
                                       const PageReadAllowance &allowance) {
            const auto &entry = pending[index];
            if ((index && Coordinate(pending[index - 1]) >= Coordinate(entry)) || !entry.scope.request.operation || !entry.consumer.id ||
                !entry.scope.request.maximumResultBytes || entry.queuedAt > allowance.tick)
                return Result<void>::Failure(
                    MakeError(ImportErrors::InvalidSource, "Provide one valid request per page in canonical order."));
            if (!MatchesAllowance(entry.scope, active, allowance))
                return Result<void>::Failure(MakeError(ImportErrors::Stale));
            return Result<void>::Success();
        }

        /** @brief Preflight every live read before dispatch, including those deferred by the byte allowance. */
        Result<std::optional<std::size_t>> SelectCandidate(const PageProvider &provider, const PageReadAllowance &allowance,
                                                           std::span<const PendingPageRead> pending) {
            using Selection = Result<std::optional<std::size_t>>;
            const auto active = provider.Identity();
            std::optional<std::size_t> best;
            bool deferred = false;
            for (std::size_t i = 0; i < pending.size(); ++i) {
                const auto &entry = pending[i];
                if (auto valid = ValidateCandidate(pending, i, active, allowance); valid.HasError())
                    return Selection::Failure(std::move(valid).ErrorValue());
                if (entry.consumer.cancellation.IsCancellationRequested())
                    continue;
                if (auto valid = provider.ValidateRead(entry.scope.request); valid.HasError())
                    return Selection::Failure(std::move(valid).ErrorValue());
                if (entry.scope.request.maximumResultBytes > allowance.decodedBytes) {
                    deferred = true;
                    continue;
                }
                // Equal ranks keep the first canonical coordinate, independent of job completion order.
                if (!best || Rank(entry, allowance) > Rank(pending[*best], allowance))
                    best = i;
            }
            if (!best && deferred)
                return Selection::Failure(MakeError(ImportErrors::Capacity, "Defer until the decoded byte allowance can fit a page."));
            return Selection::Success(best);
        }
    }  // namespace

    /** @copydoc DispatchPageRead */
    Result<std::optional<PageReadDispatch>> DispatchPageRead(const PageProvider &provider, const JobSystem &jobs,
                                                             const PageReadAllowance &allowance,
                                                             const std::span<const PendingPageRead> pending) {
        using Return = Result<std::optional<PageReadDispatch>>;
        if (auto valid = ValidateAllowance(allowance, pending.size()); valid.HasError())
            return Return::Failure(std::move(valid).ErrorValue());
        auto selected = SelectCandidate(provider, allowance, pending);
        if (selected.HasError())
            return Return::Failure(std::move(selected).ErrorValue());
        const auto best = selected.Value();
        if (!best)
            return Return::Success(std::nullopt);
        const auto &entry = pending[*best];
        auto group = PageReadGroup::Begin(provider, jobs, entry.scope, entry.consumer, allowance.maximumConsumers);
        if (group.HasError())
            return Return::Failure(std::move(group).ErrorValue());
        return Return::Success(PageReadDispatch{*best, std::move(group).Value()});
    }
}  // namespace Horo::VirtualTexture
