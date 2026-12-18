#pragma once

/** @file SequenceMedia.h
 * @brief Owner-side adapters for random-access audio and animation playback. */

#include "Horo/Animation/AnimationGraphInstance.h"
#include "Horo/Audio/AudioFrontend.h"
#include "Horo/Cinematic/SequenceAsset.h"

namespace Horo::Cinematic {
    /** @brief Activation-time identity of a prepared media slot. The frame rate is that of the referenced clip. */
    struct SequenceMediaBinding final {
        TrackId track;
        Assets::AssetId asset;
        SequenceFrameRate rate;
    };

    /** @brief Bind an authored key to an admitted audio lane before playback.
     * @param sample Active window with audio settings. @param binding Resolved media identity.
     * @param lane Host-owned audio identity. @param sourceDurationNanoseconds Duration reported by the resident media owner.
     * @return Clip for audio preparation, relative to the window origin, or an identity/readiness error. */
    [[nodiscard]] Result<Audio::AudioCinematicClip> ResolveSequenceAudioClip(const SequenceClipSample &sample,
                                                                             const SequenceMediaBinding &binding,
                                                                             const Audio::AudioCinematicLane &lane,
                                                                             std::uint64_t sourceDurationNanoseconds);

    /** @brief Position an already bound audio lane after its scrub barrier has been acknowledged.
     * @param sample Absolute clip frame. @param binding Resolved media identity. @param frontend Prepared audio owner.
     * @param clip Exact clip used at preparation. @param occurrence Monotonic command identity.
     * @param clock Current device correlation. @return Staging admission or a typed rejection. */
    [[nodiscard]] Result<Audio::AudioCommandAdmission> PrerollSequenceAudio(const SequenceClipSample &sample,
                                                                            const SequenceMediaBinding &binding,
                                                                            Audio::AudioFrontend &frontend,
                                                                            const Audio::AudioCinematicClip &clip, std::uint64_t occurrence,
                                                                            const Audio::AudioClockCorrelationSnapshot &clock);

    /** @brief Seek an existing cinematic action without reissuing gameplay events or interrupting other owners.
     * @param sample Absolute clip frame. @param binding Resolved media identity. @param graph Active graph owner.
     * @param action Acquired timeline handle. @return The original command outcome or binding/time rejection. */
    [[nodiscard]] Animation::GraphActionCommandOutcome SeekSequenceAnimation(const SequenceClipSample &sample,
                                                                             const SequenceMediaBinding &binding,
                                                                             Animation::AnimationGraphInstance &graph,
                                                                             Animation::GraphActionHandle action);
}  // namespace Horo::Cinematic
