#pragma once

/** @file AudioMusicStemGroup.h
 * @brief Sample-aligned playback of equal-duration loop regions on one music timeline.
 */

#include "Horo/Audio/AudioMusicPlaylist.h"

namespace Horo::Audio {
    inline constexpr std::size_t MaximumAudioMusicStems = MaximumScheduledAudioCommands;

    /** @brief One required stereo stream. Each stem may have a different trim offset but must span the same loop length. */
    struct AudioMusicStem final {
        AudioStreamHandle stream;
        std::uint32_t begin{}; /**< First decoded frame in the loop. */
        std::uint32_t end{};   /**< Exclusive decoded end. */
        float gain{1.0F};      /**< Linear gain from zero to unity. Muted physical streams still advance. */
    };

    /** @brief Prepared looping stem group with one logical sample cursor and zero frames of relative drift.
     * @details Control owns creation and detached destruction. It pumps the service, reconciles failed workers
     * with Stop, and retires handles after group release. The sole render owner applies prepared operations
     * at sample boundaries, splitting blocks as needed. No gameplay decisions or decoding run on this path.
     */
    class AudioMusicStemGroup final {
    public:
        /** @brief Pin all streams before requesting any initial positions.
         * @param service Host-owned streaming service. @param timeline Admitted transport and output sample identity.
         * @param stems One to MaximumAudioMusicStems distinct seekable stereo streams at the timeline rate.
         * @return Prepared group or a typed preparation failure. A missing stem rejects the group.
         */
        [[nodiscard]] static Result<AudioMusicStemGroup> Create(std::shared_ptr<AudioStreamingService> service,
                                                                const AudioMusicTimeline &timeline, std::span<const AudioMusicStem> stems);
        /** @brief Release stream pins after callback detachment. */
        ~AudioMusicStemGroup();
        /** @brief Transfer quiescent ownership. @param other Detached group. */
        AudioMusicStemGroup(AudioMusicStemGroup &&other) noexcept;
        AudioMusicStemGroup(const AudioMusicStemGroup &) = delete;
        AudioMusicStemGroup &operator=(const AudioMusicStemGroup &) = delete;
        AudioMusicStemGroup &operator=(AudioMusicStemGroup &&) = delete;

        /** @brief Apply one operation to the entire group at the current block boundary.
         * @param timeline Exact admitted generation. @param operation Start, Pause, Resume, Seek or Stop.
         * @param phase Loop-relative frame for Seek, otherwise zero. Seek preserves the current pause state.
         * @return Busy during an outstanding seek, Stale on generation mismatch, or the operation result.
         */
        [[nodiscard]] AudioMusicPlaybackStatus Apply(const AudioMusicTimeline &timeline, AudioMusicOperation operation,
                                                     std::uint32_t phase = 0) noexcept;
        /** @brief Set one layer's gain and realization state together without moving the group cursor.
         * @param timeline Exact admitted generation. @param stream Original retained handle including generation.
         * @param gain Finite linear gain in [0, 1]. @param virtualized Suspend fills and advance from the group cursor only.
         * @return Busy if prior positioning prevents a mode change. Realization requests the current phase on the worker.
         */
        [[nodiscard]] AudioMusicPlaybackStatus SetStem(const AudioMusicTimeline &timeline, AudioStreamHandle stream, float gain,
                                                       bool virtualized) noexcept;
        /** @brief Sum the common available prefix of all physical streams in stable admission order.
         * @param frames Quantum length in [1, MaximumAudioCallbackFrames].
         * @return Borrowed stereo PCM and logical frame count across passes in section zero. Waiting leaves a silent
         * suffix without consuming any layer beyond the common prefix. An entirely virtual group advances silently.
         */
        [[nodiscard]] AudioMusicRenderResult Render(std::uint32_t frames) noexcept;

    private:
        struct State;
        /** @brief Adopt fully prepared stream pins and scratch. */
        explicit AudioMusicStemGroup(std::unique_ptr<State> state) noexcept;
        std::unique_ptr<State> state_;
    };
}  // namespace Horo::Audio
