#pragma once

/** @file PageHints.h
 * @brief Owner-lane adapters for immutable, already projected virtual page hints.
 */

#include "Horo/VirtualTexture/PageDemand.h"

namespace Horo::VirtualTexture {
    /** @brief Projection authority. Only the authority interprets native camera, LOD or producer state. */
    enum class PageHintKind : std::uint8_t {
        Camera,
        Lod,
        PredictedPath,
        WorldStreaming,
        Producer
    };

    /** @brief One admitted contributor and its inclusive validity window on the view frame clock. */
    struct PageHintOwner final {
        PageHintKind kind{};
        std::uint64_t id{};
        std::uint64_t generation{};
        std::uint64_t revision{};
        std::uint64_t validFrom{};
        std::uint64_t validThrough{};
        bool operator==(const PageHintOwner &) const = default;
    };

    /** @brief Current owner snapshot. The immutable contributor list is strictly ordered by (kind, id). */
    struct PageHintScope final {
        PageDemandSource source;
        std::uint64_t originGeneration{};
        std::span<const PageHintOwner> owners;
    };

    /** @brief One complete projection for the specified frame. Gaps and delayed feedback travel separately. */
    struct PageHints final {
        PageDemandSource source;
        std::uint64_t originGeneration{};
        PageHintOwner owner;
        std::span<const PageObservation> samples;
    };

    /** @brief Optional evidence for SelectPageFeedback with the exact admitted origin and contributing owners. */
    struct PageHintBatch final {
        PageDemandBatch demand;
        std::uint64_t originGeneration{};
        std::span<const PageHintOwner> owners;
    };

    /**
     * @brief Normalize current hints into canonical page candidates without acquiring reads, pins or priority.
     * @param provider Active opening, serialized with replacement.
     * @param expected Owner snapshot with nonzero origin, owner IDs, generations and revisions.
     * @param hints One nonempty projection per listed owner in the same order. No owners means no hints.
     * @param limits Shared sample, candidate and preflight limits across all projections.
     * @param samples Exclusive temporary storage for one observation per input sample.
     * @param candidates Separate exclusive candidate storage of the same minimum extent.
     * @return Demand borrowing candidates until reuse and provenance borrowing expected.owners until replacement.
     *         Inputs may not alias scratch. Scratch is unspecified on failure. Revalidate scopes before reuse.
     */
    [[nodiscard]] Result<PageHintBatch> AggregatePageHints(const PageProvider &provider, const PageHintScope &expected,
                                                           std::span<const PageHints> hints, const PageDemandLimits &limits,
                                                           std::span<PageObservation> samples, std::span<PageDemandCandidate> candidates);
}  // namespace Horo::VirtualTexture
