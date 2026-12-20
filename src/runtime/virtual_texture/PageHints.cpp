#include "Horo/VirtualTexture/PageHints.h"

#include <algorithm>
#include <tuple>
#include <utility>

namespace Horo::VirtualTexture {
    namespace {
        /** @brief Distinct authorities may use the same local ID without pooling their revisions. */
        auto OwnerKey(const PageHintOwner &owner) noexcept {
            return std::tuple{owner.kind, owner.id};
        }

        /** @brief Check the entire owner receipt, including the frame interval captured at projection. */
        Result<void> ValidateOwner(const PageHintOwner &owner, const PageHintOwner &expected, std::uint64_t frame) {
            if (owner.kind > PageHintKind::Producer)
                return Result<void>::Failure(MakeError(ImportErrors::Unsupported, "Unknown virtual page hint authority."));
            if (!owner.id || !owner.generation || !owner.revision || owner.validThrough < owner.validFrom)
                return Result<void>::Failure(MakeError(ImportErrors::InvalidSource, "Specify a live hint owner and ordered frame window."));
            if (owner != expected || frame < owner.validFrom || frame > owner.validThrough)
                return Result<void>::Failure(MakeError(ImportErrors::Stale, "Refresh replaced or expired page hints."));
            return Result<void>::Success();
        }

        /** @brief Validate each projection before combining any samples, including the last contributor. */
        Result<void> ValidateProjection(const PageHintScope &expected, const PageHints &hint, std::size_t index) {
            if (hint.source != expected.source || hint.originGeneration != expected.originGeneration)
                return Result<void>::Failure(MakeError(ImportErrors::Stale, "Reproject hints for the current view, origin and frame."));
            if (hint.samples.empty() || (index && OwnerKey(expected.owners[index - 1]) >= OwnerKey(expected.owners[index])))
                return Result<void>::Failure(
                    MakeError(ImportErrors::InvalidSource, "Supply one nonempty projection per owner in canonical order."));
            return ValidateOwner(hint.owner, expected.owners[index], expected.source.sourceFrame);
        }

        /** @brief Bound both the contributor walk and the flattened sample extent before copying. */
        Result<void> ValidateHints(const PageHintScope &expected, std::span<const PageHints> hints, std::size_t remaining) {
            if (!expected.originGeneration || expected.owners.size() != hints.size())
                return Result<void>::Failure(MakeError(ImportErrors::InvalidSource, "Match all current page hint owners and origin."));
            if (hints.size() > remaining)
                return Result<void>::Failure(MakeError(ImportErrors::Capacity, "Hint contributors exceed the reserved sample count."));
            for (std::size_t i = 0; i < hints.size(); ++i) {
                if (auto valid = ValidateProjection(expected, hints[i], i); valid.HasError())
                    return valid;
                if (hints[i].samples.size() > remaining)
                    return Result<void>::Failure(MakeError(ImportErrors::Capacity, "Combined page hints exceed the reserved workspace."));
                remaining -= hints[i].samples.size();
            }
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc AggregatePageHints */
    Result<PageHintBatch> AggregatePageHints(const PageProvider &provider, const PageHintScope &expected, std::span<const PageHints> hints,
                                             const PageDemandLimits &limits, std::span<PageObservation> samples,
                                             std::span<PageDemandCandidate> candidates) {
        using Return = Result<PageHintBatch>;
        const auto capacity = std::min<std::size_t>({limits.maximumSamples, samples.size(), candidates.size()});
        if (auto valid = ValidateHints(expected, hints, capacity); valid.HasError())
            return Return::Failure(std::move(valid).ErrorValue());

        std::size_t count{};
        for (const auto &hint : hints) {
            std::ranges::copy(hint.samples, samples.subspan(count).begin());
            count += hint.samples.size();
        }
        const PageObservations combined{expected.source, PageDemandCompleteness::Complete, samples.first(count)};
        auto demand = AggregatePageDemand(provider, expected.source, combined, limits, candidates);
        if (demand.HasError())
            return Return::Failure(std::move(demand).ErrorValue());
        return Return::Success({std::move(demand).Value(), expected.originGeneration, expected.owners});
    }
}  // namespace Horo::VirtualTexture
