#pragma once

/** @file AudioMusicClock.h
 * @brief Exact control-side mapping of metered musical positions to scheduled sample boundaries.
 */

#include "Horo/Audio/AudioMusicTransition.h"

namespace Horo::Audio {
    inline constexpr std::uint32_t AudioMusicTicksPerQuarter = 960;
    inline constexpr std::size_t MaximumAudioMusicTempos = 256;

    /** @brief Zero-based score position. Beat and tick must lie within the active meter. */
    struct AudioMusicPosition final {
        std::uint32_t bar{};
        std::uint8_t beat{};
        std::uint16_t tick{}; /**< Offset within this beat, in 960ths of a quarter note. */
        auto operator<=>(const AudioMusicPosition &) const = default;
    };

    /** @brief Step change at a beat boundary. Meter changes apply only on the first beat of a bar. */
    struct AudioMusicTempo final {
        AudioMusicPosition position;
        std::uint32_t microsecondsPerQuarter{500'000}; /**< Positive 24-bit tempo. */
        std::uint8_t beatsPerBar{4};                   /**< Positive time signature numerator. */
        std::uint8_t beatUnit{4};                      /**< Power-of-two denominator through 128. */
    };

    /** @brief Immutable transport anchor and borrowed tempo changes, starting at bar zero, beat zero. */
    struct AudioMusicTempoMap final {
        AudioMusicTimeline timeline;
        std::uint64_t originSampleFrame{}; /**< Exact output frame of score position zero. */
        std::span<const AudioMusicTempo> tempos;
    };

    /** @brief One eligible score point, including named markers between beats. */
    struct AudioMusicPoint final {
        AudioMusicPosition position;
        AudioMusicTarget target;
    };

    /** @brief Mapping is transactional. Only Mapped writes any output. */
    enum class AudioMusicClockStatus : std::uint8_t {
        Mapped,
        InvalidClock,
        StaleClock,
        Paused,
        InvalidTempoMap,
        InvalidPosition,
        Capacity,
        Overflow
    };

    /** @brief Map a complete score window to AudioMusicTransitionScheduler boundaries on the control owner.
     * @param map Exact transport timeline with up to MaximumAudioMusicTempos strictly increasing tempo points.
     * @param clock Current observation used for clock identity and pause checks, never as the musical origin.
     * @param points At most MaximumAudioMusicBoundaries nondecreasing score positions. Beats and bars must be aligned.
     * @param output Destination for exactly points.size() boundaries in input order. Extra capacity is untouched.
     * @return Mapped or a typed rejection. No span is retained and no storage is allocated.
     * @details Integer conversion carries fractional samples through every tempo change and floors only the final
     * boundary. A clock discontinuity requires a newly anchored map. Producer/render jitter cannot shift the origin.
     */
    [[nodiscard]] AudioMusicClockStatus MapAudioMusicBoundaries(const AudioMusicTempoMap &map, const AudioSampleClock &clock,
                                                                std::span<const AudioMusicPoint> points,
                                                                std::span<AudioMusicBoundary> output) noexcept;
}  // namespace Horo::Audio
