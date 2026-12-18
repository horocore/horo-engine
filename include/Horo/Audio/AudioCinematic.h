#pragma once

/** @file AudioCinematic.h
 * @brief Resolved cinematic intent and bounded Audio-owned time conversion for a single prepared lane.
 */

#include "Horo/Audio/AudioClock.h"
#include "Horo/Audio/AudioVoiceControls.h"

namespace Horo::Audio {
    /** @brief The application resolves dialogue locale and stem selection before preparing the lane. */
    enum class AudioCinematicKind : std::uint8_t {
        Cue,
        Dialogue,
        Stem
    };

    /** @brief Host-owned sequence player incarnation and exact resolved cue revision retained by Audio. */
    struct AudioCinematicLane final {
        std::uint64_t session{};
        std::uint64_t player{};
        std::uint64_t track{};
        std::uint64_t cue{};
        std::uint64_t revision{};
        AudioCinematicKind kind{AudioCinematicKind::Cue};
        bool operator==(const AudioCinematicLane &) const = default;
    };

    /** @brief Prepared clip key. Timeline position is independent from the monotonic device correlation. */
    struct AudioCinematicClip final {
        AudioCinematicLane lane;
        std::uint64_t key{};
        std::uint64_t startNanoseconds{};
        std::uint64_t durationNanoseconds{}; /**< Source duration before pitch scaling. */
        float gain{1.0F};
        float pitch{1.0F};
        bool loop{};
        bool operator==(const AudioCinematicClip &) const = default;
    };

    /** @brief Seek and scrub are cancellation barriers. Preroll positions held media before an explicit play. */
    enum class AudioCinematicIntent : std::uint8_t {
        Play,
        Pause,
        Seek,
        Scrub,
        Preroll,
        Loop,
        Cut
    };

    /** @brief One ordered application-adapter request. No sample positions, native objects or voice identities. */
    struct AudioCinematicRequest final {
        AudioCinematicLane lane;
        std::uint64_t key{};
        std::uint64_t generation{}; /**< Producer generation and cancellation token. */
        std::uint64_t occurrence{}; /**< Strictly increasing within a producer generation, including equal-time keys. */
        AudioCinematicIntent intent{AudioCinematicIntent::Play};
        std::uint64_t sequenceNanoseconds{};
        std::uint64_t positionNanoseconds{}; /**< Media offset for preroll or inclusive loop start. */
        std::uint64_t loopEndNanoseconds{};  /**< Exclusive end. Zero with zero start disables looping. */
    };

    /** @brief Immutable-by-value handoff to an Audio-owned offline plan, independent of device and voice handles. */
    struct AudioCinematicEvent final {
        AudioCinematicRequest request;
        AudioClockExpectation clock;
        std::uint64_t sampleFrame{};
        std::uint32_t sourceFrame{};
        AudioVoiceLoop loop;
    };
}  // namespace Horo::Audio
