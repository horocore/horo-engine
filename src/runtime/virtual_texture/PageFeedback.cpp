#include "Horo/VirtualTexture/PageFeedback.h"

#include <algorithm>
#include <limits>

namespace Horo::VirtualTexture {
    namespace {
        /** @brief Match all captured identities except the frame itself. */
        bool SameStream(PageDemandSource source, const PageDemandSource &expected) noexcept {
            source.sourceFrame = expected.sourceFrame;
            return source == expected;
        }

        /** @brief Count consecutive events without wrapping back to a healthy state. */
        std::uint32_t Count(std::uint32_t previous, bool event) noexcept {
            if (!event)
                return 0;
            return previous == std::numeric_limits<std::uint32_t>::max() ? previous : previous + 1;
        }

        /** @brief Every accepted update advances exactly one owner-selected observation, never callback order. */
        bool InOrder(const PageDemandSource &expected, const PageDemandSource &current,
                     const std::optional<FeedbackHistory> &previous) noexcept {
            if (!SameStream(current, expected) || current.sourceFrame < expected.sourceFrame)
                return false;
            return !previous || (SameStream(previous->source, expected) && previous->source.sourceFrame < expected.sourceFrame);
        }

        /** @brief Keep the reasons for pressure distinct even when fallback hides the visible gap. */
        FeedbackHistory Advance(const PageDemandBatch &observed, bool gap, const FeedbackHistory &prior) noexcept {
            const bool overflow = observed.omittedCandidates || observed.completeness == PageDemandCompleteness::Overflowed;
            return {observed.source, Count(prior.gaps, gap), Count(prior.overflows, overflow),
                    Count(prior.failures, observed.completeness == PageDemandCompleteness::ReadbackFailed)};
        }
    }  // namespace

    /** @copydoc SelectPageFeedback */
    Result<FeedbackDecision> SelectPageFeedback(const PageProvider &provider, const PageDemandSource &expected,
                                                const PageDemandBatch &observed, const PageDemandBatch &hints, std::uint64_t frame,
                                                const FeedbackPolicy &policy, const std::optional<FeedbackHistory> &previous) {
        using Return = Result<FeedbackDecision>;
        if (!policy.starvationThreshold)
            return Return::Failure(MakeError(ImportErrors::InvalidSource, "Specify a positive feedback starvation threshold."));
        if (auto valid = ValidatePageDemandSource(provider, expected, observed.source); valid.HasError())
            return Return::Failure(valid.ErrorValue());
        if (frame != hints.source.sourceFrame || !InOrder(expected, hints.source, previous))
            return Return::Failure(MakeError(ImportErrors::Stale, "Use current hints and consume each source frame once."));
        FeedbackDecision decision;
        decision.late = frame - expected.sourceFrame > policy.maximumAge;
        const bool gap = decision.late || observed.omittedCandidates || observed.completeness != PageDemandCompleteness::Complete;
        decision.history = Advance(observed, gap, previous.value_or(FeedbackHistory{}));
        decision.starved = decision.history.gaps >= policy.starvationThreshold;
        if (!gap) {
            decision.action = FeedbackAction::Observed;
            decision.candidates = observed.candidates;
        } else if (!policy.required) {
            decision.action = FeedbackAction::Hints;
            decision.candidates = hints.candidates.first(std::min<std::size_t>(policy.maximumHints, hints.candidates.size()));
            decision.droppedHints = hints.candidates.size() - decision.candidates.size();
        }
        return Return::Success(decision);
    }
}  // namespace Horo::VirtualTexture
