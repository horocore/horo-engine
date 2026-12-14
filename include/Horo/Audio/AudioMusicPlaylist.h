#pragma once

/** @file AudioMusicPlaylist.h
 * @brief Prepared, sample-exact playlist playback over retained stereo stream ports.
 */

#include "Horo/Audio/AudioMusicTransition.h"
#include "Horo/Audio/AudioPlanarBlock.h"
#include "Horo/Audio/AudioStreamingService.h"

namespace Horo::Audio {
    inline constexpr std::size_t MaximumAudioMusicSections = 64;

    /** @brief Ordered playback sections. Only loop sections may repeat. */
    enum class AudioMusicSectionKind : std::uint8_t {
        Intro,
        Loop,
        Outro
    };

    /** @brief One distinct seekable stream with an explicit half-open decoded frame interval. */
    struct AudioMusicSection final {
        AudioStreamHandle stream;
        AudioMusicSectionKind kind{};
        std::uint32_t begin{};           /**< First audible frame after encoder delay or authored trim. */
        std::uint32_t end{};             /**< Exclusive audible end before padding. */
        std::uint32_t passes{1};         /**< Finite playback count including the initial traversal. */
        std::uint32_t crossfadeFrames{}; /**< Outgoing linear overlap with the following section, zero for exact concatenation. */
    };

    /** @brief Exclusive transport state. Finished, Stopped and Cancelled retain their final position. */
    enum class AudioMusicPlaybackState : std::uint8_t {
        Ready,
        Playing,
        Paused,
        Finished,
        Stopped,
        Cancelled
    };

    /** @brief Position of the next output frame in the current section, counting every loop traversal. */
    struct AudioMusicCursor final {
        std::uint32_t section{};
        std::uint64_t frame{};
        bool operator==(const AudioMusicCursor &) const = default;
    };

    /** @brief Operations applied by the processing owner at an admitted sample boundary. */
    enum class AudioMusicOperation : std::uint8_t {
        Start,
        Pause,
        Resume,
        Seek,
        Stop
    };

    /** @brief Fixed callback outcome. Waiting holds the cursor and pads the unproduced suffix with silence. */
    enum class AudioMusicPlaybackStatus : std::uint8_t {
        Ok,
        Invalid,
        Stale,
        Busy,
        Waiting,
        Cancelled
    };

    /** @brief Borrowed stereo samples and transport evidence after this render quantum. */
    struct AudioMusicRenderResult final {
        AudioPlanarBlockView output; /**< Valid until the next render or detached destruction. */
        AudioMusicPlaybackStatus status{AudioMusicPlaybackStatus::Invalid};
        AudioMusicPlaybackState state{};
        AudioMusicCursor cursor;
        std::uint32_t produced{};
        bool terminal{}; /**< True exactly once on the first successful render observing a terminal transport. */
    };

    /** @brief One prepared playlist, exclusively owned by control or by the callback.
     * @details Control owns creation, moves and destruction after callback detachment. The host pumps
     * the service, reconciles worker failures with Stop, and retires stream handles after destruction.
     * Apply and Render neither allocate nor decode. The owner splits blocks at scheduled control points.
     */
    class AudioMusicPlaylist final {
    public:
        /** @brief Retain distinct stereo package streams and request worker positioning before playback.
         * @param service Host-owned streaming service retained through the lifetime of every port.
         * @param timeline Admitted clock and definition generation. Source rates must match its output rate.
         * @param sections One to MaximumAudioMusicSections ordered regions, with no three-way overlap.
         * @return Prepared playlist or a typed preparation error. Caller retains ownership of stream retirement.
         */
        [[nodiscard]] static Result<AudioMusicPlaylist> Create(std::shared_ptr<AudioStreamingService> service,
                                                               const AudioMusicTimeline &timeline,
                                                               std::span<const AudioMusicSection> sections);
        /** @brief Release retained ports after callback detachment. */
        ~AudioMusicPlaylist();
        /** @brief Transfer quiescent ownership. @param other Detached source. */
        AudioMusicPlaylist(AudioMusicPlaylist &&other) noexcept;
        AudioMusicPlaylist(const AudioMusicPlaylist &) = delete;
        AudioMusicPlaylist &operator=(const AudioMusicPlaylist &) = delete;
        AudioMusicPlaylist &operator=(AudioMusicPlaylist &&) = delete;

        /** @brief Apply one generation-scoped operation. A seek preserves the current pause state.
         * @param timeline Exact admitted transport and sample epoch. @param operation Requested lifecycle change.
         * @param target Zero-based section and logical frame for Seek, otherwise zero. Seeking into an outgoing
         * overlap positions both streams. Busy means a worker has not acknowledged an earlier position yet.
         * @return Fixed outcome. Service cancellation terminates the whole transport.
         */
        [[nodiscard]] AudioMusicPlaybackStatus Apply(const AudioMusicTimeline &timeline, AudioMusicOperation operation,
                                                     AudioMusicCursor target = {}) noexcept;
        /** @brief Render a bounded stereo block without consuming either side of an unprepared overlap.
         * @param frames Positive requested length through MaximumAudioCallbackFrames.
         * @return Borrowed block and current state. Invalid frame counts leave all playback state unchanged.
         */
        [[nodiscard]] AudioMusicRenderResult Render(std::uint32_t frames) noexcept;

    private:
        struct State;
        /** @brief Adopt complete control-owned preparation. */
        explicit AudioMusicPlaylist(std::unique_ptr<State> state) noexcept;
        std::unique_ptr<State> state_;
    };
}  // namespace Horo::Audio
