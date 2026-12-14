#pragma once

/** @file AudioAccessibilityMix.h
 * @brief Audio-side mix preparation and optional start observations for important cues.
 */

#include "Horo/Accessibility/CaptionTransport.h"
#include "Horo/Audio/AudioClock.h"
#include "Horo/Audio/MixerSnapshot.h"
#include "Horo/Audio/SpeakerLayoutConverter.h"

#include <optional>

namespace Horo::Audio {
    /** @brief Dynamic range applied by a dedicated linked compressor on the host's master bus. */
    enum class AudioDynamicRange : std::uint8_t {
        Full,    /**< Unity ratio. */
        Reduced, /**< 2:1 above 0.5. */
        Night    /**< 4:1 above 0.25. */
    };

    /** @brief Explicit host routing. Bus IDs are semantic bindings independent of localized display names. */
    struct AudioAccessibilityRouting final {
        Assets::AssetId mixer;
        AudioBusId music;
        AudioBusId effects;
        AudioBusId dialogue;
        AudioBusId master;
        AudioEffectId compressor; /**< Empty when no dedicated dynamic range insert is available. */
    };

    /** @brief Audio controls supplied by the host. Linear fader values are bounded to [0,1]. */
    struct AudioAccessibilityMix final {
        float music{1.0F};
        float effects{1.0F};
        float dialogue{1.0F};
        AudioDynamicRange range{AudioDynamicRange::Full};
        bool dialogueClarity{}; /**< Halve competing music and effects without boosting dialogue or overriding mute. */
        bool monoOutput{};
    };

    /** @brief Detached mix intent. Resolve the snapshot against live bindings before publishing either change. */
    struct PreparedAccessibilityMix final {
        MixerSnapshotAsset snapshot;
        std::optional<SpeakerLayoutConverter> mono; /**< Host applies this after Master into a disjoint mono block. */
    };

    /** @brief Build one complete mix request off callback, with no mutation of the running graph.
     * @param routing Three independent role buses, master bus and optional dedicated compressor.
     * @param mix Absolute user-selected audio controls.
     * @param format Current processing format. Mono conversion requires a supported speaker layout.
     * @return Snapshot for PrepareMixerSnapshot and optional output matrix, or typed failure.
     * @throws std::bad_alloc If preparing the output matrix cannot allocate its retained layout.
     */
    [[nodiscard]] Result<PreparedAccessibilityMix> PrepareAccessibilityMix(const AudioAccessibilityRouting &routing,
                                                                           const AudioAccessibilityMix &mix,
                                                                           const AudioProcessingFormat &format);

    /** @brief Fixed-size start evidence for an independently delivered semantic cue. */
    struct AudioCueStart final {
        Accessibility::CaptionCueId cue;
        AudioSampleClock clock;
    };

    /** @brief Preserve an existing cue identity at its observed audio start. No caption is created or gated.
     * @param cue Session and sequence from the semantic producer.
     * @param session Current semantic session.
     * @param clock First audible sample clock. The host owns projection to simulation ticks.
     * @return A numeric observation, or empty for a stale cue or invalid clock.
     */
    [[nodiscard]] std::optional<AudioCueStart> ObserveAudioCueStart(Accessibility::CaptionCueId cue, std::uint64_t session,
                                                                    const AudioSampleClock &clock) noexcept;
}  // namespace Horo::Audio
