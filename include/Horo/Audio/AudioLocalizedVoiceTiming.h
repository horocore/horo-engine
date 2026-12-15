#pragma once

/** @file AudioLocalizedVoiceTiming.h
 * @brief Bounded handoff from resolved dialogue playback to existing semantic cues.
 */

#include "Horo/Audio/AudioDialogue.h"

#include <array>
#include <span>

namespace Horo::Audio {
    /** @brief One host-assigned cue correlated with actual start or a numbered phoneme occurrence. */
    struct AudioLocalizedCueMarker final {
        Accessibility::CaptionCueId cue; /**< Identity already delivered by the semantic producer. */
        std::uint32_t phonemeSequence{}; /**< Zero means actual start. Positive values match the pinned voice timing track. */
        bool captionTiming{true};        /**< Emit an observation for an existing subtitle or caption. */
        std::uint32_t visualCue{};       /**< Optional nonzero visual cue identity owned by the host. */
    };

    /** @brief Localization supplies the selected asset and pinned catalog revisions before Audio admission. */
    struct AudioResolvedTimingTrack final {
        Assets::AssetId asset;
        std::uint64_t localeRevision{};
        std::uint64_t contentRevision{};
        std::span<const AudioLocalizedCueMarker> markers; /**< Ordered by phoneme sequence, then cue ID. */
    };

    /** @brief Numeric host hook. Presentation and visual accessibility policy remain outside Audio. */
    struct AudioVisualCueTiming final {
        Accessibility::CaptionCueId cue;
        std::uint32_t visualCue{};
        std::uint64_t observedTick{};
    };

    /** @brief Only Observed yields timing evidence. Closed retires any unobserved markers. */
    enum class AudioLocalizedTimingStatus : std::uint8_t {
        Prepared,
        Observed,
        Closed,
        Invalid,
        Stale,
        Capacity
    };

    /** @brief Owned control-side observations. No device timestamps, asset pointers or text reach the presenter. */
    struct AudioLocalizedCueBatch final {
        AudioLocalizedTimingStatus status{AudioLocalizedTimingStatus::Invalid};
        std::array<Accessibility::CaptionTimingObservation, Accessibility::MaximumCaptionCues> captions{};
        std::array<AudioVisualCueTiming, Accessibility::MaximumCaptionCues> visuals{};
        std::size_t captionCount{};
        std::size_t visualCount{};
        std::size_t missed{}; /**< Markers skipped by the observed playback sequence, never backdated. */
    };

    /** @brief Single control owner for the lifetime of one localized voice generation.
     * @details Semantic captions are delivered separately and remain eligible even without audio.
     * This adapter neither produces caption content nor infers timing from silence or elapsed device time.
     */
    class AudioLocalizedVoiceTiming final {
    public:
        AudioLocalizedVoiceTiming() = default;
        AudioLocalizedVoiceTiming(const AudioLocalizedVoiceTiming &) = delete;
        AudioLocalizedVoiceTiming &operator=(const AudioLocalizedVoiceTiming &) = delete;

        /** @brief Bind and copy one validated marker track. A failed initial bind may be retried.
         * @param context Session and admitted clock. @param line Exact resolved dialogue voice.
         * @param track Matching asset and revisions with at most MaximumCaptionCues unique cue IDs.
         * @return Prepared or explicit rejection. A live or retired voice cannot be retargeted.
         */
        [[nodiscard]] AudioLocalizedTimingStatus Prepare(const AudioDialogueContext &context, const AudioDialogueLine &line,
                                                         const AudioResolvedTimingTrack &track) noexcept;
        /** @brief Project one confirmed dialogue observation onto its host-supplied simulation tick.
         * @param event Exact evidence from AudioDialogueLane. @param observedTick Host-correlated simulation tick.
         * @return Stable, bounded caption and visual observations. Replays and stale clocks consume no markers.
         */
        [[nodiscard]] AudioLocalizedCueBatch Observe(const AudioDialogueTiming &event, std::uint64_t observedTick) noexcept;

    private:
        AudioDialogueContext context_;
        AudioDialogueLine line_;
        std::array<AudioLocalizedCueMarker, Accessibility::MaximumCaptionCues> markers_{};
        std::size_t count_{};
        std::size_t next_{};
        AudioMonotonicTimestamp lastObservation_{}; /**< The first accepted boundary pins the clock domain. */
        std::uint64_t lastFrame_{};
        std::uint64_t lastTick_{};
        std::uint32_t lastPhoneme_{};
        AudioLocalizedTimingStatus state_{AudioLocalizedTimingStatus::Invalid};
    };
}  // namespace Horo::Audio
