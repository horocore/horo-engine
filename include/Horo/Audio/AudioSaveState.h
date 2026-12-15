#pragma once

/** @file AudioSaveState.h
 * @brief Semantic save participant values and readiness-gated restoration on the Audio frontend.
 */

#include "Horo/Audio/AdaptiveMusicCheckpoint.h"
#include "Horo/Audio/AudioFrontend.h"

namespace Horo::Audio {
    inline constexpr std::uint32_t AudioSaveVersion = 1;
    inline constexpr std::size_t MaximumSavedAmbiences = 32;
    inline constexpr std::size_t MaximumSavedMixerSnapshots = 16;

    struct AudioAmbienceTag;
    using AudioAmbienceId = AudioStableIdentity<AudioAmbienceTag>;

    /** @brief A persistent emitter restarts its authored loop on a newly prepared lane. */
    struct SavedAudioAmbience final {
        AudioAmbienceId emitter;
        AudioSoundId sound;
        std::uint64_t contentRevision{};
        bool operator==(const SavedAudioAmbience &) const = default;
    };

    /** @brief Stable preset reference in application order. The mixer owner resolves the current bindings. */
    struct SavedMixerSnapshot final {
        Assets::AssetId preset;
        Assets::AssetId mixer;
        std::uint64_t revision{};
        std::int32_t priority{};
        bool operator==(const SavedMixerSnapshot &) const = default;
    };

    /** @brief Request narrative reevaluation at a semantic cue. The narrative owner resolves the current localized line. */
    struct SavedDialogueCue final {
        AudioEventId cue;
        std::uint64_t revision{};
        bool operator==(const SavedDialogueCue &) const = default;
    };

    /** @brief Version-one save-barrier payload. Archive named fields and counted prefixes only.
     * @details Absent dialogue means skip. Ordinary one-shots, live voice and bus handles, device clocks,
     * queues, PCM and DSP state have no representation. User volume, accessibility, locale and device
     * preferences remain in the current account or project configuration.
     */
    struct AudioSaveState final {
        std::uint32_t version{AudioSaveVersion};
        std::optional<AdaptiveMusicCheckpoint> music;
        std::optional<SavedDialogueCue> dialogue;
        std::uint32_t ambienceCount{};
        std::array<SavedAudioAmbience, MaximumSavedAmbiences> ambience{};
        std::uint32_t snapshotCount{};
        std::array<SavedMixerSnapshot, MaximumSavedMixerSnapshots> snapshots{};
    };

    /** @brief New, control-owned music resolution. No pointer is retained by Prepare. */
    struct AudioRestoreMusic final {
        const AdaptiveMusicDefinition &definition;
        AdaptiveMusicRestoreContext context;
    };

    /** @brief Host acknowledgement of positioning a newly prepared transport at the resolved semantic cursor. */
    struct AudioPositionedMusic final {
        AudioMusicTimeline timeline;
        AdaptiveMusicBinding binding;
        std::uint64_t loopOrdinal{};
        std::uint32_t frame{};
    };

    /** @brief Current application evidence supplied after mixer acknowledgement and any required music seek. */
    struct AudioRestoreReadiness final {
        std::span<const SavedMixerSnapshot> applied;
        std::optional<AudioPositionedMusic> positioned;
        AudioDeviceEpoch device; /**< Output incarnation for these acknowledgements and any ambience start. */
    };

    /** @brief Host-resolved, pinned looping sound and fresh registry observation for one frontend lane. */
    struct AudioAmbienceBinding final {
        SavedAudioAmbience resolved;
        AudioVoiceSnapshot voice;
    };

    /** @brief Submission is only queue admission. The host drains ordinary frontend operation receipts. */
    enum class AudioRestoreStatus : std::uint8_t {
        Invalid,
        UnsupportedVersion,
        Capacity,
        MusicRejected,
        Prepared,
        Waiting,
        Incompatible,
        Ready,
        Rejected,
        Submitted,
        Duplicate
    };

    /** @brief Ordinary frontend admission evidence or a rejection without a new command. */
    struct AudioRestoreSubmission final {
        AudioRestoreStatus status{};
        AudioCommandAdmission admission;
    };

    /** @brief Validate a safe-point snapshot before archiving or resolving resources.
     * @param state Counted semantic values supplied by the owning domains.
     * @return Ready or a structural rejection. Asset compatibility is checked during restore.
     */
    [[nodiscard]] AudioRestoreStatus ValidateAudioSaveState(const AudioSaveState &state) noexcept;

    /** @brief One control-owned attempt per load. No side effects occur before SubmitAmbience.
     * The owner resolves assets, restores snapshot presets and positions the music transport before
     * publishing playback. Preserve the previous runtime on preparation failure.
     */
    class AudioRestoreSession final {
    public:
        AudioRestoreSession() = default;
        AudioRestoreSession(const AudioRestoreSession &) = delete;
        AudioRestoreSession &operator=(const AudioRestoreSession &) = delete;

        /** @brief Validate and detach the complete participant state, including explicit music migration.
         * @param state Loaded semantic payload. @param music Current resolution, required exactly when music is present.
         * @return Prepared once, Duplicate for reuse, or typed failure. Failed attempts retain no state.
         */
        [[nodiscard]] AudioRestoreStatus Prepare(const AudioSaveState &state, const AudioRestoreMusic *music = nullptr) noexcept;

        /** @brief Obtain the resolved music seek/start plan. @return Empty when music was absent or preparation failed. */
        [[nodiscard]] const std::optional<AdaptiveMusicResume> &Music() const noexcept {
            return music_;
        }

        /** @brief Obtain the optional cue for the narrative owner. @return Empty for the default skip policy. */
        [[nodiscard]] std::optional<SavedDialogueCue> Dialogue() const noexcept {
            return state_.dialogue;
        }

        /** @brief Check the current restore barrier even for saves without ambience.
         * @param evidence Applied preset identities in saved order and exact positioned music if present.
         * @return Ready, Waiting for missing acknowledgements, or a stale/incompatible response.
         */
        [[nodiscard]] AudioRestoreStatus Check(const AudioRestoreReadiness &evidence) const noexcept;

        /** @brief Start one persistent emitter through ordinary transport after the restore barrier.
         * @param frontend Exclusively prepared lane. @param binding Newly resolved media and live voice facts.
         * @param evidence Current host acknowledgements. @return Submission status and exact receipt identity.
         * @pre The control owner keeps resources pinned and observes the current registry before submitting.
         * Retry rejected admissions only. After acceptance drain frontend results and reconcile failure on the host.
         */
        [[nodiscard]] AudioRestoreSubmission SubmitAmbience(AudioFrontend &frontend, const AudioAmbienceBinding &binding,
                                                            const AudioRestoreReadiness &evidence);

    private:
        bool prepared_{};
        AudioSaveState state_;
        std::optional<AdaptiveMusicResume> music_;
        std::array<AudioVoiceHandle, MaximumSavedAmbiences> submitted_{};
    };
}  // namespace Horo::Audio
