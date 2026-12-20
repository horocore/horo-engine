#pragma once

/** @file PageFeedback.h
 * @brief Owner-side selection between delayed page feedback and bounded current hints.
 */

#include "Horo/VirtualTexture/PageDemand.h"

#include <optional>

namespace Horo::VirtualTexture {
    /** @brief Source of demand for the owner. Suspension forbids issuing requests from this decision. */
    enum class FeedbackAction : std::uint8_t {
        Observed,
        Hints,
        Suspend
    };

    /** @brief Limits captured before feedback delivery. Required feedback never silently switches to hints. */
    struct FeedbackPolicy final {
        std::uint64_t maximumAge{};
        std::uint32_t maximumHints{};
        std::uint32_t starvationThreshold{}; /**< Positive number of consecutive incomplete observations. */
        bool required{};
    };

    /** @brief Detached history for one view and texture opening, with saturating consecutive counts. */
    struct FeedbackHistory final {
        PageDemandSource source;
        std::uint32_t gaps{};
        std::uint32_t overflows{};
        std::uint32_t failures{};
    };

    /** @brief Copyable evidence for one decision, valid after both aggregation workspaces are reused. */
    struct FeedbackDiagnostics final {
        PageDemandSummary observed;
        PageDemandSummary hints;
        std::uint64_t age{};              /**< Owner frames since the observation. */
        std::size_t selectedCandidates{}; /**< Eligible for admission, not a count of dispatched reads. */
    };

    /** @brief Borrowed demand remains subject to ordinary owner admission and reservation checks. */
    struct FeedbackDecision final {
        FeedbackAction action{FeedbackAction::Suspend};
        FeedbackHistory history;
        std::span<const PageDemandCandidate> candidates;
        bool late{};
        bool starved{};
        std::size_t droppedHints{}; /**< Hints excluded by the fallback policy cap after aggregation. */
        FeedbackDiagnostics diagnostics{};
    };

    /**
     * @brief Consume a single ordered source observation without waiting for readback.
     * @param provider Active opening, serialized with replacement.
     * @param expected Owner-selected source identity. Represent absent observations as explicit gaps.
     * @param observed Output of AggregatePageDemand for this source.
     * @param hints Canonically ordered optional hints from a separately aggregated current frame in the same view.
     * @param frame Current owner frame, independent of the two evidence timestamps.
     * @param policy Captured age, fallback and sustained gap limits.
     * @param previous Last accepted history. Reset on view, provider, policy or device replacement.
     * @return Borrowed decision and next history, or a typed rejection leaving the prior history intact.
     */
    [[nodiscard]] Result<FeedbackDecision> SelectPageFeedback(const PageProvider &provider, const PageDemandSource &expected,
                                                              const PageDemandBatch &observed, const PageDemandBatch &hints,
                                                              std::uint64_t frame, const FeedbackPolicy &policy,
                                                              const std::optional<FeedbackHistory> &previous = {});
}  // namespace Horo::VirtualTexture
