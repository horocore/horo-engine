#pragma once

/** @file PagePriority.h
 * @brief Deterministic owner-side scoring for one observed virtual page.
 */

#include "Horo/VirtualTexture/PageDemand.h"
#include "Horo/VirtualTexture/PageReadAdmission.h"

namespace Horo::VirtualTexture {
    /** @brief Version one scores quantized inputs in priority points, never in units of capacity. */
    struct PagePriorityPolicy final {
        std::uint32_t version{1};
        std::int16_t bias{};              /**< Signed adjustment from -255 to 255. */
        std::uint8_t hysteresis{};        /**< Retain the previous priority inside this inclusive band. */
        std::uint8_t prefetchThreshold{}; /**< Minimum score for optional lookahead. */
        std::uint64_t maximumAge{};       /**< Maximum observation age in owner frames, inclusive. */
    };

    /** @brief Explainable inputs and bounded result. No demand, pin or reservation is acquired. */
    struct PagePriority final {
        std::uint8_t coveragePoints{};
        std::uint8_t frequencyPoints{};
        std::uint8_t mipPoints{};
        std::uint8_t motionPoints{};
        std::uint8_t priority{};
        bool retained{};
        bool mayPrefetch{}; /**< Only this optional page, subject to normal admission and host budget. */
    };

    /**
     * @brief Score a pending read against one candidate from AggregatePageDemand.
     * @param provider Current provider, serialized with replacement.
     * @param expected Owner-selected source including the exact observed frame and view.
     * @param batch Live aggregated evidence for that source.
     * @param index Index of the matching page in the canonical candidate span.
     * @param pending Existing demand. Its current priority supplies the hysteresis baseline.
     * @param frame Current owner frame, in the same epoch as sourceFrame.
     * @param motion Quantized confidence from a captured view, from 0 to 255.
     * @param policy Versioned settings for this decision.
     * @return Score for the caller to apply only to the same entry, or a typed rejection.
     */
    [[nodiscard]] Result<PagePriority> ScorePageDemand(const PageProvider &provider, const PageDemandSource &expected,
                                                       const PageDemandBatch &batch, std::size_t index, const PendingPageRead &pending,
                                                       std::uint64_t frame, std::uint8_t motion, const PagePriorityPolicy &policy);
}  // namespace Horo::VirtualTexture
