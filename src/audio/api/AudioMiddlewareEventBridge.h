#pragma once

/** @file AudioMiddlewareEventBridge.h
 * @brief Private control adapter for stable event operations and voice retirement.
 */

#include "Horo/Audio/AudioFrontendFrame.h"

namespace Horo::Audio::Internal {
    /** @brief One cooked event, its private token, Horo stem destination and conservative child cost. */
    struct MiddlewareEventBinding final {
        StableEventId event;
        std::uint32_t token{};
        AudioBusId bus;
        std::uint32_t physical{};
        std::uint32_t virtualVoices{};
        bool virtualStart{};
        bool operator==(const MiddlewareEventBinding &) const noexcept = default;
    };

    /** @brief Event-scoped private parameter token and inclusive bounds of exactly one schema type. */
    struct MiddlewareParameterBinding final {
        StableEventId event;
        StableParameterId parameter;
        std::uint32_t token{};
        AudioParameterValue minimum;
        AudioParameterValue maximum;
        bool operator==(const MiddlewareParameterBinding &) const noexcept = default;
    };

    inline constexpr std::size_t MaximumMiddlewareEvents = 64;
    inline constexpr std::size_t MaximumMiddlewareParameters = 256;

    /** @brief Already cooked and host-verified candidate. The bridge copies both registries on activation. */
    struct MiddlewareBridgeConfig final {
        AudioSceneContextHandle scene;
        AudioDeviceEpoch epoch;
        std::uint64_t contentGeneration{};
        std::span<const MiddlewareEventBinding> events;
        std::span<const MiddlewareParameterBinding> parameters;
    };

    /** @brief Check the bounded cooked registry independently of device and scene activation.
     * @param config Borrowed event and parameter tables. @return True only for a complete unambiguous schema.
     */
    [[nodiscard]] bool ValidateMiddlewareRegistry(const MiddlewareBridgeConfig &config) noexcept;

    /** @brief Fully resolved private control submission. No authoring text or SDK handles cross the Horo frame boundary. */
    struct MiddlewareDispatch final {
        AudioFrontendFrame frame;
        std::uint32_t eventToken{};
        std::uint32_t parameterToken{};
        bool virtualStart{};
    };

    /** @brief Non-reentrant internal Horo adapter, never a package ABI. Control retains all bank and code leases. */
    class MiddlewareEventAdapter {
    public:
        virtual ~MiddlewareEventAdapter() = default;
        /** @brief Verify the complete mapping and acknowledged output. @param config Borrowed candidate.
         * @return True only for ready bank, stem and device generations. No publication here.
         */
        [[nodiscard]] virtual bool Ready(const MiddlewareBridgeConfig &config) const noexcept = 0;
        /** @brief Accept or reject one copied operation synchronously. @param operation Borrowed resolved request.
         * @return False guarantees no work or retained instance for this request.
         */
        [[nodiscard]] virtual bool Submit(const MiddlewareDispatch &operation) noexcept = 0;
    };

    /** @brief Typed control outcomes. A queued stop or cancel does not release the reservation. */
    enum class MiddlewareEventStatus : std::uint8_t {
        InvalidFrame,
        InvalidRegistry,
        Busy,
        NotReady,
        Stale,
        MissingEvent,
        MissingParameter,
        OutOfRange,
        BudgetRejected,
        AdapterRejected,
        Activated,
        Queued,
        Playing,
        Virtualized,
        Tail,
        Stolen,
        Completed,
        Stopped,
        Cancelled,
        Failed
    };

    /** @brief Correlate request acceptance and later observations to the original post. */
    struct MiddlewareEventOutcome final {
        MiddlewareEventStatus status{};
        std::uint64_t postRequest{};
        AudioMiddlewareVoiceDecision budget{};
        std::uint64_t requestId{}; /**< Submitted operation ID, including pre-dispatch failures. Zero for observations. */
    };

    /** @brief Single control owner. Budget and adapter must outlive the bridge and all event retirement reports. */
    class AudioMiddlewareEventBridge final {
    public:
        /** @brief Bind host-owned dependencies. @param budget Shared native/event policy. @param adapter Trusted adapter. */
        AudioMiddlewareEventBridge(AudioMiddlewareVoiceBudget &budget, MiddlewareEventAdapter &adapter) noexcept;
        AudioMiddlewareEventBridge(const AudioMiddlewareEventBridge &) = delete;
        AudioMiddlewareEventBridge &operator=(const AudioMiddlewareEventBridge &) = delete;

        /** @brief Publish a complete mapping only while idle. @param config Candidate registry and acknowledged epoch.
         * @return Typed result. Rejections preserve the last accepted generation.
         */
        [[nodiscard]] MiddlewareEventStatus Activate(const MiddlewareBridgeConfig &config) noexcept;
        /** @brief Resolve one operation on control. @param frame Complete normalized work.
         * @param now Current sample cursor. @param admission Required live native projection for Post.
         * @return Submission outcome. Successful posts reserve tokens until explicit retirement.
         */
        [[nodiscard]] MiddlewareEventOutcome Submit(const AudioFrontendFrame &frame, std::uint64_t now,
                                                    const AudioVoiceAdmissionRequest *admission = nullptr);
        /** @brief Apply one adapter report. The internal admission acknowledgement consumes report sequence one.
         * @param report Exact generation and ordered actual counts. @param sampleFrame Observation in the active epoch.
         * @param failed True only for failed terminal retirement.
         * @return Typed phase or terminal result, including the original post correlation.
         */
        [[nodiscard]] MiddlewareEventOutcome Observe(const AudioMiddlewareVoiceReport &report, std::uint64_t sampleFrame,
                                                     bool failed = false) noexcept;

    private:
        struct Instance final {
            AudioFrontendFrame post;
            std::uint64_t lastCommand{};
            std::uint64_t lastObservation{};
            MiddlewareEventStatus phase{};
            bool stopping{};
            bool cancelling{};
            bool stolen{};
        };

        [[nodiscard]] MiddlewareEventOutcome Dispatch(const AudioFrontendFrame &frame, std::uint64_t now,
                                                      const AudioVoiceAdmissionRequest *admission);
        [[nodiscard]] MiddlewareEventOutcome Post(const MiddlewareEventBinding &event, const AudioFrontendFrame &frame,
                                                  const AudioVoiceAdmissionRequest &request, std::uint64_t submittedAt);
        AudioMiddlewareVoiceBudget &budget_;
        MiddlewareEventAdapter &adapter_;
        std::array<MiddlewareEventBinding, MaximumMiddlewareEvents> events_{};
        std::array<MiddlewareParameterBinding, MaximumMiddlewareParameters> parameters_{};
        MiddlewareBridgeConfig active_;
        std::array<Instance, MaximumMiddlewareInstances> instances_{};
        std::uint64_t lastRequest_{};
    };
}  // namespace Horo::Audio::Internal
