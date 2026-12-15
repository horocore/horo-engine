#pragma once

/** @file AudioMiddlewareVoiceBudget.h
 * @brief Combined native and event voice accounting on the exclusive Audio control owner.
 */

#include "Horo/Audio/AudioMiddlewareModel.h"
#include "Horo/Audio/AudioVoiceAdmission.h"

#include <array>

namespace Horo::Audio {
    inline constexpr std::size_t MaximumMiddlewareInstances = 64;

    /** @brief Immutable capacity snapshot supplied to the selected adapter before posting any event. */
    struct AudioMiddlewareVoiceLimits final {
        AudioMiddlewareModel model{};
        AudioRuntimeId runtime;
        std::uint32_t instances{}; /**< One-based adapter instance slots in [1, MaximumMiddlewareInstances]. */
        std::uint32_t physical{};
        std::uint32_t virtualVoices{};

        /** @brief Validate immutable ceilings before activation. @return True for an admitted model and bounded slots. */
        [[nodiscard]] bool IsValid() const noexcept {
            return runtime.IsValid() && model <= AudioMiddlewareModel::BackendReplacement && instances &&
                   instances <= MaximumMiddlewareInstances && physical <= MaximumAudioVoiceSlots && virtualVoices <= MaximumAudioVoiceSlots;
        }
    };

    /** @brief Exact unpublished proxy and conservative simultaneous fan-out bounds from a cooked event binding. */
    struct AudioEventVoiceCost final {
        AudioEventInstanceId instance;
        AudioVoiceHandle proxy;
        AudioPriority priority{};
        std::uint32_t physical{};      /**< Positive physical ceiling for a normal post. */
        std::uint32_t virtualVoices{}; /**< Zero disallows virtual work. */
        bool supportsVirtualStart{};   /**< Capability to advance the complete event without physical voices. */
    };

    /** @brief Adapter facts. Stolen and Tail retain ownership until a zero-count Retired acknowledgement. */
    enum class AudioMiddlewareVoicePhase : std::uint8_t {
        Admitted,
        Playing,
        Virtualized,
        Stolen,
        Tail,
        Rejected,
        Retired
    };

    /** @brief Strictly sequenced counts for one exact event incarnation. Private vendor IDs never leave the adapter. */
    struct AudioMiddlewareVoiceReport final {
        AudioEventInstanceId instance;
        std::uint64_t sequence{}; /**< The maximum value is reserved for Rejected or Retired. */
        AudioMiddlewareVoicePhase phase{};
        AudioPriority priority{};
        std::uint32_t physical{};
        std::uint32_t virtualVoices{};
    };

    /** @brief Only Reserved and ReservedVirtual authorize a bridge post. Replacement delegates admission to the adapter. */
    enum class AudioMiddlewareVoiceStatus : std::uint8_t {
        Invalid,
        Replacement,
        Stale,
        Occupied,
        ProjectionMismatch,
        Rejected,
        StopRequired,
        NativeEligible,
        Reserved,
        ReservedVirtual,
        Reported,
        Released,
        BudgetViolation
    };

    /** @brief Canonical Horo policy decision. StopRequired must be retired and reevaluated before posting. */
    struct AudioMiddlewareVoiceDecision final {
        AudioMiddlewareVoiceStatus status{};
        AudioVoiceAdmissionDecision admission;
    };

    /** @brief Effective reservations and latest adapter usage. Replacement has no Horo proxy reservations. */
    struct AudioMiddlewareVoiceUsage final {
        std::uint32_t active{};
        std::uint32_t reservedPhysical{};
        std::uint32_t reservedVirtual{};
        std::uint32_t reportedPhysical{};
        std::uint32_t reportedVirtual{};
        bool blocked{}; /**< Admission closed following a violation until affected instances retire. */
    };

    /** @brief Generation-bound accounting shared by native and middleware admissions.
     * @details Serialize calls on Audio control. The caller commits each successful proxy into the canonical
     * voice projection before the next decision and retains it through retirement. Never post on a victim
     * selection. Reject or drain vendor work on a violation. This value neither invokes an adapter nor
     * stops a voice. Replacement consumes Limits and reports every decision instead of reserving proxies.
     */
    class AudioMiddlewareVoiceBudget final {
    public:
        /** @brief Bind immutable product limits. @param limits Exact runtime generation and adapter mode. */
        explicit AudioMiddlewareVoiceBudget(const AudioMiddlewareVoiceLimits &limits) noexcept : limits_(limits) {}

        AudioMiddlewareVoiceBudget(const AudioMiddlewareVoiceBudget &) = delete;
        AudioMiddlewareVoiceBudget &operator=(const AudioMiddlewareVoiceBudget &) = delete;

        /** @brief Get the immutable adapter contract. @return Configured limits by value. */
        [[nodiscard]] AudioMiddlewareVoiceLimits Limits() const noexcept {
            return limits_;
        }

        /** @brief Inspect event reservations independently from actual vendor counts. @return Current aggregate evidence. */
        [[nodiscard]] AudioMiddlewareVoiceUsage Usage() const noexcept;

        /** @brief Evaluate native admission while retaining every event's worst-case fan-out.
         * @param request Complete canonical projection including all previously reserved proxies and configured ceilings.
         * @return Canonical eligibility, victim, rejection or replacement delegation.
         */
        [[nodiscard]] AudioMiddlewareVoiceDecision EvaluateNative(const AudioVoiceAdmissionRequest &request) const;

        /** @brief Reserve a proxy and its worst-case fan-out before a post.
         * @param request Same projection as EvaluateNative, excluding the new candidate.
         * @param cost Host-validated fresh registry slot and pinned binding limits.
         * @return Reservation, required stop, or typed rejection. No proxy is reserved on replacement.
         */
        [[nodiscard]] AudioMiddlewareVoiceDecision Reserve(const AudioVoiceAdmissionRequest &request, const AudioEventVoiceCost &cost);

        /** @brief Reconcile adapter acceptance, rejection, virtual work, stealing, tails and final retirement.
         * @param report Exact event generation with a strictly increasing nonzero sequence.
         * @return Reported, Released or typed failure. Only replacement can originate unreserved admissions.
         */
        [[nodiscard]] AudioMiddlewareVoiceStatus Reconcile(const AudioMiddlewareVoiceReport &report) noexcept;

    private:
        struct Entry final {
            AudioEventVoiceCost cost;
            AudioMiddlewareVoiceReport last;
            bool live{};
            bool violation{};
        };

        /** @brief Charge the costs beyond each canonical proxy token. */
        [[nodiscard]] AudioMiddlewareVoiceStatus Project(AudioVoiceAdmissionRequest &request) const noexcept;
        /** @brief Retain a generation tombstone even for a rejected adapter-owned post. */
        [[nodiscard]] AudioMiddlewareVoiceStatus OpenReplacement(Entry &entry, const AudioMiddlewareVoiceReport &report) noexcept;
        /** @brief Apply one acknowledgement to its existing slot, blocking further admissions on excess counts. */
        [[nodiscard]] AudioMiddlewareVoiceStatus Update(Entry &entry, const AudioMiddlewareVoiceReport &report) noexcept;
        const AudioMiddlewareVoiceLimits limits_;
        std::array<Entry, MaximumMiddlewareInstances> entries_{};
    };
}  // namespace Horo::Audio
