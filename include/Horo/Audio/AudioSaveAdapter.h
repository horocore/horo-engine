#pragma once

/** @file AudioSaveAdapter.h
 * @brief Owner-lane binding between semantic audio state and Runtime Save.
 */
#include "Horo/Audio/AudioSaveState.h"
#include "Horo/Runtime/Save/SaveCaptureSnapshot.h"

#include <functional>
#include <memory>
#include <span>

namespace Horo::Audio {
    /** @brief The audio owner supplies its own observed world fence at the capture barrier. */
    struct AudioSaveSnapshot final {
        Runtime::CanonicalCaptureEpoch epoch;
        std::uint64_t sceneIncarnation{};
        std::uint64_t sceneRevision{};
        AudioSaveState state;
    };

    /** @brief Called synchronously on the registering control thread, never on a device callback. */
    using AudioSaveSource = std::function<Result<AudioSaveSnapshot>()>;

    /** @brief Optional participant and the matching adapter to register as one binding. */
    struct AudioSaveParticipant final {
        Runtime::CanonicalStateParticipantDescriptor descriptor;
        std::shared_ptr<const Runtime::ICanonicalStateAdapter> adapter;
    };

    /** @brief Bind one semantic audio owner to one copied record.
     * @param participant Stable participant identity. @param record Exclusive record identity.
     * @param source Host-owned safe point observation. @return Validated binding or typed rejection.
     */
    [[nodiscard]] Result<AudioSaveParticipant> BindAudioSaveCapture(Runtime::SaveParticipantId participant, Runtime::SaveRecordId record,
                                                                    AudioSaveSource source);

    /** @brief Decode the complete logical record without accessing playback, media or devices.
     * @param bytes One detached participant payload. @return Valid semantic state or a typed rejection.
     */
    [[nodiscard]] Result<AudioSaveState> DecodeAudioSaveRecord(std::span<const std::byte> bytes);

    enum class MissingAudioPolicy : std::uint8_t {
        Reject,
        SkipUnavailable
    };
    enum class AudioRestoreOutput : std::uint8_t {
        Deferred,
        Available
    };

    /** @brief After world restoration, resolve the exact emitter, asset, mixer and narrative revisions
     * against a single pinned generation. Music resolution may admit an explicit checkpoint migration.
     */
    class IAudioSaveContent {
    public:
        virtual ~IAudioSaveContent() = default;
        [[nodiscard]] virtual bool Available(const SavedAudioAmbience &ambience) const noexcept = 0;
        [[nodiscard]] virtual bool Available(const SavedMixerSnapshot &snapshot) const noexcept = 0;
        [[nodiscard]] virtual bool Available(const SavedDialogueCue &cue) const noexcept = 0;
        [[nodiscard]] virtual bool Available(const AdaptiveMusicCheckpoint &music) const noexcept = 0;
    };

    /** @brief The host retains the complete logical state separately from this device-specific playback attempt. */
    struct AudioPlaybackPlan final {
        std::optional<AudioSaveState> playback; /**< Empty when no device is available. */
        std::size_t skipped{};                  /**< Unavailable entries omitted under the explicit content policy. */
    };

    /** @brief Resolve a fresh playback plan without submitting commands or altering the logical state.
     * @param logical Validated save data. @param output Deferred for headless or unavailable devices.
     * @param policy Missing resource behavior. @param content Required after entity and device readiness.
     * @return Filtered input to AudioRestoreSession::Prepare, deferred output, or a typed rejection.
     */
    [[nodiscard]] Result<AudioPlaybackPlan> PrepareAudioPlayback(const AudioSaveState &logical, AudioRestoreOutput output,
                                                                 MissingAudioPolicy policy, const IAudioSaveContent *content);
}  // namespace Horo::Audio
