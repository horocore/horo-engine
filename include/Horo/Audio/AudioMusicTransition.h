#pragma once

/** @file AudioMusicTransition.h
 * @brief Control-owned quantization of prepared music segments into exact sample batches.
 */

#include "Horo/Audio/ScheduledAudioCommandBatch.h"

#include <span>

namespace Horo::Audio {
    struct AudioTransportTag;
    /** @brief One admitted music transport generation. */
    using AudioTransportId = AudioHandle<AudioTransportTag>;
    inline constexpr std::size_t MaximumAudioMusicBoundaries = 1024;

    /** @brief A sample window belongs to exactly one prepared transport, definition and output clock. */
    struct AudioMusicTimeline final {
        AudioTransportId transport;
        std::uint64_t definitionRevision{};
        AudioCommandScope scope;
        std::uint64_t clockGeneration{};
        std::uint64_t discontinuityRevision{};
        std::uint32_t sampleRate{};
        bool operator==(const AudioMusicTimeline &) const = default;

        /** @brief Check the shared timeline contract. @return True for a coherent scope, clock and transport generation. */
        [[nodiscard]] bool IsValid() const noexcept {
            return transport.IsValid() && transport.owner == scope.owner && scope.scene.IsValid() && scope.scene.owner == scope.owner &&
                   definitionRevision != 0 && scope.epoch != 0 && clockGeneration != 0 && discontinuityRevision != 0 && sampleRate != 0 &&
                   sampleRate <= MaximumAudioSampleRate;
        }
    };

    /** @brief Exact occurrence identity for retry and cancellation across discontinuities. */
    struct AudioMusicTransitionId final {
        AudioMusicTimeline timeline;
        std::uint64_t sequence{}; /**< Strictly increasing, nonzero per timeline. */
    };

    /** @brief Author-approved points for entering one prepared segment. */
    enum class AudioMusicQuantization : std::uint8_t {
        Beat,
        Bar,
        Marker
    };
    /** @brief Segment selected by the orchestrator, never inferred from gameplay. */
    enum class AudioMusicSegment : std::uint8_t {
        Intro,
        Exit,
        Transition
    };
    /** @brief A missed point either rejects or advances to the next matching point with sufficient lead. */
    enum class AudioMusicFallback : std::uint8_t {
        Reject,
        NextBoundary
    };

    /** @brief Coincident beats, bars and markers can admit different segments. */
    struct AudioMusicTarget final {
        AudioMusicQuantization quantization{};
        AudioMusicSegment segment{};
        std::uint64_t marker{}; /**< Nonzero exactly for Marker. */
        bool operator==(const AudioMusicTarget &) const = default;
    };

    /** @brief One already mapped, eligible point in the transport's current sample window. */
    struct AudioMusicBoundary final {
        std::uint64_t sampleFrame{};
        AudioMusicTarget target;
    };

    /** @brief Producer choice and media lead requirement, in output sample frames. */
    struct AudioMusicTransitionRequest final {
        AudioMusicTransitionId id;
        AudioMusicTarget target;
        std::uint64_t fromFrame{};      /**< Inclusive lower bound before accounting for lateness. */
        std::uint64_t prefetchFrames{}; /**< Minimum time from admission to the resolved boundary. */
        AudioMusicFallback fallback{};
    };

    /** @brief Only Scheduled and the two Deferred outcomes reserve a new transition. */
    enum class AudioMusicTransitionStatus : std::uint8_t {
        Scheduled,
        DeferredLate,
        DeferredPrefetch,
        Invalid,
        Stale,
        Paused,
        Busy,
        Duplicate,
        NoBoundary,
        Late,
        InsufficientPrefetch,
        Cancelled,
        HandedOff
    };

    /** @brief The chosen sample is immutable until cancellation or handoff. */
    struct AudioMusicTransitionResult final {
        AudioMusicTransitionStatus status{AudioMusicTransitionStatus::Invalid};
        std::uint64_t sampleFrame{}; /**< Assigned only for a newly reserved transition. */
    };

    /** @brief Single control-owner lane with one pending transition and bounded replay protection.
     * @details Create a fresh lane after transport, definition or clock changes. The owner pins media
     * and supplies validated sample windows from this timeline. No input span survives Schedule.
     * Handoff transfers the complete batch to host-owned storage for ordinary FIFO publication,
     * retry and acknowledgement. Cancellation after transfer belongs to the transport owner.
     */
    class AudioMusicTransitionScheduler final {
    public:
        /** @brief Bind one immutable transport epoch. @param timeline Admitted definition and sample identity. */
        explicit AudioMusicTransitionScheduler(const AudioMusicTimeline &timeline) noexcept : timeline_(timeline) {}

        AudioMusicTransitionScheduler(const AudioMusicTransitionScheduler &) = delete;
        AudioMusicTransitionScheduler &operator=(const AudioMusicTransitionScheduler &) = delete;

        /** @brief Resolve one exact boundary and retain a normalized batch without allocation.
         * @param clock Current output observation. @param request Exact generation, target and policy.
         * @param boundaries Complete nondecreasing window including the originally requested point.
         * @param commands Ordered voice starts, stops or gain changes prepared for this segment.
         * @return Reservation or explicit rejection. Failures never consume a sequence or replace pending work.
         */
        [[nodiscard]] AudioMusicTransitionResult Schedule(const AudioSampleClock &clock, const AudioMusicTransitionRequest &request,
                                                          std::span<const AudioMusicBoundary> boundaries,
                                                          std::span<const AudioCommand> commands) noexcept;
        /** @brief Cancel the exact pending occurrence. @param id Original identity.
         * @return Cancelled, prior terminal disposition or Stale. Cannot revoke a handed-off batch.
         */
        [[nodiscard]] AudioMusicTransitionStatus Cancel(const AudioMusicTransitionId &id) noexcept;
        /** @brief Transfer once to the owner's reserved transport storage.
         * @param id Pending occurrence. @param clock Current observation. @param output Assigned only on success.
         * @return HandedOff or rejection. Late work remains cancellable and never silently retargets.
         */
        [[nodiscard]] AudioMusicTransitionStatus Handoff(const AudioMusicTransitionId &id, const AudioSampleClock &clock,
                                                         ScheduledAudioCommandBatch &output) noexcept;

    private:
        AudioMusicTimeline timeline_;
        ScheduledAudioCommandBatch pending_;
        std::uint64_t sequence_{};
        std::uint64_t lastFrame_{};
        AudioMusicTransitionStatus state_{AudioMusicTransitionStatus::Stale};
    };
}  // namespace Horo::Audio
