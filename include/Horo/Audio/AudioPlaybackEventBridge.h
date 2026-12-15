#pragma once

/** @file AudioPlaybackEventBridge.h
 * @brief Control-side scheduling of committed animation and gameplay occurrences.
 */

#include "Horo/Audio/AudioCommandStaging.h"
#include "Horo/Audio/ScheduledAudioCommandBatch.h"

namespace Horo::Audio {
    inline constexpr std::size_t MaximumAudioPlaybackWindows = 16;

    /** @brief Host projection of one animation instance incarnation and original player. */
    struct AudioAnimationPlayer final {
        std::uint64_t runtime{};
        std::uint64_t component{};
        std::uint32_t slot{}; /**< Zero-based animation instance slot. */
        std::uint32_t generation{};
        std::uint32_t player{}; /**< Original player index. Occurrence serials are local to this player. */
        bool operator==(const AudioAnimationPlayer &) const = default;
    };

    /** @brief One stable gameplay producer incarnation, independent of animation. */
    struct AudioGameplayProducer final {
        std::uint64_t id{};
        std::uint64_t generation{};
        bool operator==(const AudioGameplayProducer &) const = default;
    };

    /** @brief Exact scene and application mapping that admitted the producer. */
    struct AudioPlaybackEventSource final {
        AudioCommandScope scope;
        std::variant<AudioAnimationPlayer, AudioGameplayProducer> producer;
        std::uint64_t mappingRevision{};
        bool operator==(const AudioPlaybackEventSource &) const = default;
    };

    /** @brief The producer already resolved direction eligibility and transition policy before commit. */
    enum class AudioNotifyDirection : std::uint8_t {
        Held,
        Forward,
        Reverse
    };

    /** @brief Directed occurrence evidence for an animation marker, including repeated loop crossings. */
    struct AudioNotifyTraversal final {
        Assets::AssetId clip;
        std::uint64_t clipGeneration{};
        std::int64_t loopOrdinal{};
        AudioNotifyDirection direction{};
        bool operator==(const AudioNotifyTraversal &) const = default;
    };

    /** @brief Point starts one voice. End closes only its previously committed Begin. */
    enum class AudioPlaybackEventPhase : std::uint8_t {
        Point,
        Begin,
        End
    };

    /** @brief Owned application projection. Only eligible, committed events may be projected into this contract. */
    struct AudioCommittedPlaybackEvent final {
        AudioPlaybackEventSource source;
        std::uint64_t eventId{}; /**< Clip-local marker or gameplay event type. */
        std::uint64_t serial{};  /**< Strictly increasing producer serial. Gaps never synthesize additional events. */
        std::uint64_t tick{};
        std::uint64_t producerNanoseconds{};
        std::optional<AudioNotifyTraversal> traversal; /**< Present exactly for animation. */
        AudioPlaybackEventPhase phase{};
        std::uint64_t beginSerial{}; /**< Zero for Point, own serial for Begin, delivered Begin serial for End. */
        AudioVoiceHandle voice;      /**< Exact prepared voice, retained by the host through completion. */
        bool operator==(const AudioCommittedPlaybackEvent &) const = default;
    };

    /** @brief Explicit policy for a committed event whose mapped sample has already passed. */
    enum class AudioPlaybackLatePolicy : std::uint8_t {
        Reject,
        NextBuffer
    };

    /** @brief Only Scheduled and ScheduledLate consume the occurrence and caller's retained storage. */
    enum class AudioPlaybackEventStatus : std::uint8_t {
        Scheduled,
        ScheduledLate,
        Duplicate,
        Conflict,
        Invalid,
        Stale,
        Unmapped,
        Late,
        Capacity,
        StagingRejected,
        Closed
    };

    /** @brief Exact admission evidence. The staging sequence identifies the retained batch for acknowledgement. */
    struct AudioPlaybackEventResult final {
        AudioPlaybackEventStatus status{AudioPlaybackEventStatus::Invalid};
        AudioClockMappingStatus mapping{AudioClockMappingStatus::InvalidSnapshot};
        AudioCommandAdmission admission;
    };

    /** @brief One exclusive Audio control lane per producer incarnation and application mapping.
     * @details The host drains committed events in serial order after evaluation. It owns voice admission,
     * storage, callback acknowledgement and lifecycle reconciliation. This lane never evaluates animation,
     * dispatches playback, or registers a producer callback. Never call it on the audio callback.
     */
    class AudioPlaybackEventBridge final {
    public:
        /** @brief Bind immutable producer and sample epochs.
         * @param source Exact producer and scene. @param clock Expected producer correlation.
         * @param staging Control owner's staging object, kept alive and unmoved for this lane.
         * @param late Explicit missed-deadline policy.
         */
        AudioPlaybackEventBridge(const AudioPlaybackEventSource &source, const AudioClockExpectation &clock, AudioCommandStaging &staging,
                                 AudioPlaybackLatePolicy late = AudioPlaybackLatePolicy::Reject) noexcept;
        AudioPlaybackEventBridge(const AudioPlaybackEventBridge &) = delete;
        AudioPlaybackEventBridge &operator=(const AudioPlaybackEventBridge &) = delete;

        /** @brief Schedule one committed occurrence through the ordinary staged batch path.
         * @param event Owned committed projection.
         * @param correlation Current bounded mapping. Running and paused clock observations must not regress,
         * even when a duplicate or retry does not consume an occurrence.
         * @param storage Fresh host-owned command storage. @param retained Exclusive empty slot at storage.
         * @return Typed result. Retry rejected work before later serials. The last accepted serial is idempotent
         * only for the identical event. Earlier serials are stale. A staged batch stays immutable until acknowledgement.
         * @pre The control owner serializes Pump with Schedule. No active batch may alias retained.
         */
        [[nodiscard]] AudioPlaybackEventResult Schedule(const AudioCommittedPlaybackEvent &event,
                                                        const AudioClockCorrelationSnapshot &correlation, const AudioMemoryHandle &storage,
                                                        ScheduledAudioCommandBatch &retained) noexcept;
        /** @brief Revoke this source and stage the ordered scene barrier.
         * @param scope Exact closing scene generation. @return Staging outcome. Retry CriticalRetry until the barrier is staged.
         */
        [[nodiscard]] AudioCommandAdmission Unload(const AudioCommandScope &scope) noexcept;

    private:
        AudioPlaybackEventSource source_;
        AudioClockExpectation clock_;
        AudioCommandStaging &staging_;
        AudioPlaybackLatePolicy late_;
        std::optional<AudioCommittedPlaybackEvent> last_;
        std::uint64_t lastFrame_{};
        std::uint64_t observedFrame_{};
        std::array<AudioCommittedPlaybackEvent, MaximumAudioPlaybackWindows> windows_{};
        bool closed_{};
    };
}  // namespace Horo::Audio
