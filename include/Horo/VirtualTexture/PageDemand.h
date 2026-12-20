#pragma once

/** @file PageDemand.h
 * @brief CPU aggregation of immutable virtual page observations before read admission.
 */

#include "Horo/VirtualTexture/PageProvider.h"

#include <cstdint>
#include <span>

namespace Horo::VirtualTexture {
    inline constexpr std::uint32_t PageDemandSchemaVersion = 1;

    /** @brief Exact identity of one delayed observation. Reuse never extends provider lifetime. */
    struct PageDemandSource final {
        PageGenerationId generation;
        std::uint64_t descriptorGeneration{};
        std::uint64_t deviceGeneration{};
        std::uint64_t view{};
        std::uint64_t viewGeneration{};
        std::uint64_t sourceFrame{};
        std::uint64_t revision{};
        std::uint32_t schema{PageDemandSchemaVersion};
        bool operator==(const PageDemandSource &) const = default;
    };

    /**
     * @brief Revalidate detached observations before reuse at a serialized owner safe point.
     * @param provider Current provider opening.
     * @param expected Owner-selected view, frame and generation identities.
     * @param source Source attached to the borrowed evidence.
     * @return Success only for an exact live match.
     */
    [[nodiscard]] Result<void> ValidatePageDemandSource(const PageProvider &provider, const PageDemandSource &expected,
                                                        const PageDemandSource &source);

    /** @brief Source loss is independent of any additional candidate truncation. */
    enum class PageDemandCompleteness : std::uint8_t {
        Complete,
        Sampled,
        Overflowed,
        Skipped,
        BudgetDropped,
        Cancelled,
        ReadbackFailed,
        Discontinuity
    };

    /** @brief Positive occurrence count and quantized coverage for one observed coordinate. */
    struct PageObservation final {
        PageCoordinate page;
        std::uint32_t frequency{1};
        std::uint8_t coverage{};
    };

    /** @brief One immutable view and frame borrowed only during aggregation. */
    struct PageObservations final {
        PageDemandSource source;
        PageDemandCompleteness completeness{};
        std::span<const PageObservation> samples;
    };

    /** @brief Host limits and operation identity for provider preflight, without acquiring any read slot. */
    struct PageDemandLimits final {
        std::uint32_t maximumSamples{};
        std::uint32_t maximumCandidates{};
        std::uint64_t operation{};
        std::size_t maximumResultBytes{};
        bool requireComplete{};
    };

    /** @brief One page with the exact total frequency and peak coverage for this source. */
    struct PageDemandCandidate final {
        PageCoordinate page;
        std::uint64_t frequency{};
        std::uint8_t coverage{};
        bool operator==(const PageDemandCandidate &) const = default;
    };

    /** @brief Detached aggregate counts. No sample storage or source identities are retained. */
    struct PageDemandSummary final {
        PageDemandCompleteness completeness{};
        std::size_t retainedCandidates{};
        std::size_t omittedCandidates{};
        std::size_t coalescedSamples{};
    };

    /** @brief Detached provenance and canonical (mip, y, x) evidence borrowed from the caller's workspace. */
    struct PageDemandBatch final {
        PageDemandSource source;
        PageDemandCompleteness completeness{};
        std::span<const PageDemandCandidate> candidates;
        std::size_t omittedCandidates{}; /**< Unique pages lost locally in addition to source loss. */
        std::size_t coalescedSamples{};  /**< Duplicate sample rows merged before truncation, independent of frequency. */

        /** @brief Check the completeness reason against the reported evidence without accessing candidate storage. */
        [[nodiscard]] Result<PageDemandSummary> Summary() const;
    };

    /**
     * @brief Reduce one observation to evidence only, without queuing reads or promoting criticality.
     * @param provider Active opening for validating virtual coordinates.
     * @param expected Current owner-issued observation identity. Generations, view and revision must be nonzero.
     * @param observations Immutable samples from that exact source and frame.
     * @param limits Host budget. Required feedback rejects incomplete sources and truncation.
     * @param workspace Exclusive scratch with at least one slot per sample. Contents unspecified on failure.
     * @return Borrowed prefix valid until workspace reuse. Optional overflow retains highest frequency,
     *         then earliest canonical coordinates. A nonzero omitted count always indicates local overflow.
     */
    [[nodiscard]] Result<PageDemandBatch> AggregatePageDemand(const PageProvider &provider, const PageDemandSource &expected,
                                                              const PageObservations &observations, const PageDemandLimits &limits,
                                                              std::span<PageDemandCandidate> workspace);
}  // namespace Horo::VirtualTexture
