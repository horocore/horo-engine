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
    }  // namespace

    /** @copydoc DispatchPageRead */
    Result<std::optional<PageReadDispatch>> DispatchPageRead(const PageProvider &provider, const JobSystem &jobs,
                                                             const PageReadAllowance &allowance,
                                                             const std::span<const PendingPageRead> pending) {
        using Return = Result<std::optional<PageReadDispatch>>;
        if (!allowance.ticksPerPriorityStep || !allowance.descriptorGeneration || !allowance.deviceGeneration || !allowance.reservation ||
            !allowance.reservationGeneration)
            return Return::Failure(MakeError(ImportErrors::InvalidSource, "Specify current generations and a positive aging interval."));
        if (!allowance.maximumConsumers || pending.size() > allowance.maximumCandidates)
            return Return::Failure(MakeError(ImportErrors::Capacity, "Keep demand within the granted queue and consumer limits."));

        const auto active = provider.Identity();
        std::optional<std::size_t> best;
        bool deferred = false;
        for (std::size_t i = 0; i < pending.size(); ++i) {
            const auto &entry = pending[i];
            if ((i && Coordinate(pending[i - 1]) >= Coordinate(entry)) || !entry.scope.request.operation || !entry.consumer.id ||
                !entry.scope.request.maximumResultBytes || entry.queuedAt > allowance.tick)
                return Return::Failure(MakeError(ImportErrors::InvalidSource, "Provide one valid request per page in canonical order."));
            if (!MatchesAllowance(entry.scope, active, allowance))
                return Return::Failure(MakeError(ImportErrors::Stale));
            if (entry.consumer.cancellation.IsCancellationRequested())
                continue;
            if (auto valid = provider.ValidateRead(entry.scope.request); valid.HasError())
                return Return::Failure(std::move(valid).ErrorValue());
            if (entry.scope.request.maximumResultBytes > allowance.decodedBytes) {
                deferred = true;
                continue;
            }
            // Equal ranks keep the first canonical coordinate, independent of job completion order.
            if (!best || Rank(entry, allowance) > Rank(pending[*best], allowance))
                best = i;
        }
        if (!best) {
            if (deferred)
                return Return::Failure(MakeError(ImportErrors::Capacity, "Defer until the decoded byte allowance can fit a page."));
            return Return::Success(std::nullopt);
        }
        const auto &entry = pending[*best];
        auto group = PageReadGroup::Begin(provider, jobs, entry.scope, entry.consumer, allowance.maximumConsumers);
        if (group.HasError())
            return Return::Failure(std::move(group).ErrorValue());
        return Return::Success(PageReadDispatch{*best, std::move(group).Value()});
    }
}  // namespace Horo::VirtualTexture
