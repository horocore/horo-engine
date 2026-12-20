#include "Horo/VirtualTexture/PageDemand.h"

#include <algorithm>
#include <tuple>
#include <utility>

namespace Horo::VirtualTexture {
    namespace {
        /** @brief Frame zero is valid, while all source identities and revisions must be nonzero. */
        bool HasSourceIdentity(const PageDemandSource &source) noexcept {
            return source.descriptorGeneration && source.deviceGeneration && source.view && source.viewGeneration && source.revision;
        }

        /** @brief Only complete, sampled and overflowed observations may carry page evidence. */
        Result<void> ValidateCompleteness(PageDemandCompleteness completeness, bool hasEvidence) {
            using enum PageDemandCompleteness;
            switch (completeness) {
                case Complete:
                case Sampled:
                case Overflowed:
                    return Result<void>::Success();
                case Skipped:
                case BudgetDropped:
                case Cancelled:
                case ReadbackFailed:
                case Discontinuity:
                    if (hasEvidence)
                        return Result<void>::Failure(
                            MakeError(ImportErrors::InvalidSource, "A feedback gap cannot contain page evidence."));
                    break;
                default:
                    return Result<void>::Failure(MakeError(ImportErrors::Unsupported, "Unknown page observation completeness."));
            }
            return Result<void>::Success();
        }

        /** @brief Check all coordinates without reading bytes or reserving a worker, including pages that may later be omitted. */
        Result<void> ValidateSamples(const PageProvider &provider, const PageObservations &observations, const PageDemandLimits &limits,
                                     std::size_t capacity) {
            if (!limits.operation || !limits.maximumResultBytes)
                return Result<void>::Failure(MakeError(ImportErrors::InvalidSource, "Provide page preflight identity and byte limits."));
            const auto samples = observations.samples;
            if (!limits.maximumCandidates || samples.size() > limits.maximumSamples || samples.size() > capacity)
                return Result<void>::Failure(
                    MakeError(ImportErrors::Capacity, "Keep feedback within the reserved sample and candidate limits."));
            for (const auto &sample : samples) {
                if (!sample.frequency)
                    return Result<void>::Failure(MakeError(ImportErrors::InvalidSource, "Page frequency must be positive."));
                auto checked =
                    provider.ValidateRead({observations.source.generation, sample.page, limits.operation, limits.maximumResultBytes});
                if (checked.HasError())
                    return checked;
            }
            return Result<void>::Success();
        }

        /** @brief Match canonical page admission order regardless of sample delivery order. */
        auto Coordinate(const PageDemandCandidate &candidate) noexcept {
            const auto page = candidate.page;
            return std::tuple{page.mip, page.y, page.x};
        }

        /** @brief Compact sorted samples in place. A uint32 sample count times uint32 frequency fits in uint64. */
        std::span<PageDemandCandidate> MergeSamples(std::span<const PageObservation> samples, std::span<PageDemandCandidate> workspace) {
            auto pages = workspace.first(samples.size());
            std::ranges::transform(samples, pages.begin(), [](const PageObservation &sample) {
                return PageDemandCandidate{sample.page, sample.frequency, sample.coverage};
            });
            std::ranges::sort(pages, {}, Coordinate);
            std::size_t count{};
            for (const auto page : pages) {
                if (count && pages[count - 1].page == page.page) {
                    auto &previous = pages[count - 1];
                    previous.frequency += page.frequency;
                    previous.coverage = std::max(previous.coverage, page.coverage);
                } else {
                    pages[count++] = page;
                }
            }
            return pages.first(count);
        }

        /** @brief Retain the most frequent pages, breaking exact ties by canonical coordinate. */
        void RetainFrequent(std::span<PageDemandCandidate> pages, std::size_t limit) {
            std::ranges::partial_sort(pages, pages.begin() + limit, [](const auto &a, const auto &b) {
                return a.frequency != b.frequency ? a.frequency > b.frequency : Coordinate(a) < Coordinate(b);
            });
            std::ranges::sort(pages.first(limit), {}, Coordinate);
        }
    }  // namespace

    /** @copydoc PageDemandBatch::Summary */
    Result<PageDemandSummary> PageDemandBatch::Summary() const {
        const bool hasEvidence = !candidates.empty() || omittedCandidates || coalescedSamples;
        if (auto valid = ValidateCompleteness(completeness, hasEvidence); valid.HasError())
            return Result<PageDemandSummary>::Failure(std::move(valid).ErrorValue());
        return Result<PageDemandSummary>::Success({completeness, candidates.size(), omittedCandidates, coalescedSamples});
    }

    /** @copydoc ValidatePageDemandSource */
    Result<void> ValidatePageDemandSource(const PageProvider &provider, const PageDemandSource &expected, const PageDemandSource &source) {
        if (source.schema != PageDemandSchemaVersion || expected.schema != PageDemandSchemaVersion)
            return Result<void>::Failure(MakeError(ImportErrors::Unsupported, "Use a supported page observation schema."));
        if (!HasSourceIdentity(source))
            return Result<void>::Failure(MakeError(ImportErrors::InvalidSource, "Specify a live view and nonzero source generations."));
        const auto active = provider.Identity();
        if (active == PageGenerationId{})
            return Result<void>::Failure(MakeError(PageReadErrors::Closed));
        if (source != expected || source.generation != active)
            return Result<void>::Failure(MakeError(ImportErrors::Stale, "Discard feedback from a replaced source or frame."));
        return Result<void>::Success();
    }

    /** @copydoc AggregatePageDemand */
    Result<PageDemandBatch> AggregatePageDemand(const PageProvider &provider, const PageDemandSource &expected,
                                                const PageObservations &observations, const PageDemandLimits &limits,
                                                std::span<PageDemandCandidate> workspace) {
        using Return = Result<PageDemandBatch>;
        if (auto valid = ValidatePageDemandSource(provider, expected, observations.source); valid.HasError())
            return Return::Failure(std::move(valid).ErrorValue());
        if (auto valid = ValidateCompleteness(observations.completeness, !observations.samples.empty()); valid.HasError())
            return Return::Failure(std::move(valid).ErrorValue());
        if (limits.requireComplete && observations.completeness != PageDemandCompleteness::Complete)
            return Return::Failure(MakeError(ImportErrors::Capacity, "Required page feedback is incomplete."));
        if (auto valid = ValidateSamples(provider, observations, limits, workspace.size()); valid.HasError())
            return Return::Failure(std::move(valid).ErrorValue());
        const auto pages = MergeSamples(observations.samples, workspace);
        const auto count = std::min<std::size_t>(pages.size(), limits.maximumCandidates);
        if (count < pages.size()) {
            if (limits.requireComplete)
                return Return::Failure(MakeError(ImportErrors::Capacity, "The complete page set exceeds the candidate budget."));
            RetainFrequent(pages, count);
        }
        return Return::Success({observations.source, observations.completeness, pages.first(count), pages.size() - count,
                                observations.samples.size() - pages.size()});
    }
}  // namespace Horo::VirtualTexture
