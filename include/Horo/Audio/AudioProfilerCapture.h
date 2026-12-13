#pragma once

/** @file AudioProfilerCapture.h
 * @brief Control-side correlation of retained callback facts to engine and sample time.
 */

#include "Horo/Audio/AudioCallbackEvents.h"
#include "Horo/Audio/AudioClock.h"

namespace Horo::Audio {
    /** @brief Exact identities and worst-case clock offset error for one capture interval. */
    struct AudioProfilerAnchor final {
        AudioDeviceEpoch device;
        AudioClockExpectation expected;
        AudioClockCorrelationSnapshot correlation;
        std::uint64_t uncertaintyNanoseconds{}; /**< Includes offset measurement and drift over the complete valid interval. */
    };

    /** @brief Owned numeric evidence. The reported cursor and clock-derived range stay independent during an underrun. */
    struct AudioProfilerPoint final {
        AudioCallbackEvent event;
        AudioClockExpectation identity;
        AudioMonotonicTimestamp engineTime;
        std::uint64_t uncertaintyNanoseconds{};
        std::uint64_t earliestFrame{};
        std::uint64_t latestFrame{};
    };

    /** @brief Correlate a callback fact after control has consumed it, without changing event delivery or lifecycle.
     * @param anchor Immutable paired monotonic timestamps, advancing at one nanosecond per tick in each domain.
     * @param event Fact drained from the exact callback epoch and sample generation that supplied the anchor.
     * @return Empty for stale, invalid, paused, overflowing or partly out-of-range observations.
     * @note Use a fresh anchor after discontinuity. Never relabel queued facts with a replacement clock.
     */
    [[nodiscard]] std::optional<AudioProfilerPoint> CaptureAudioProfilerPoint(const AudioProfilerAnchor &anchor,
                                                                               const AudioCallbackEvent &event) noexcept;
}  // namespace Horo::Audio
