#pragma once

/** @file AudioOutputPolicy.h
 * @brief Control-thread admission and clock diagnostics for game and preview devices.
 */

#include "Horo/Audio/AudioBackendCapabilities.h"
#include "Horo/Audio/AudioClock.h"
#include "Horo/Audio/AudioDeviceNegotiation.h"

#include <optional>

namespace Horo::Audio {
    /** @brief Aggregate means one explicitly identified backend-managed endpoint. */
    enum class AudioOutputMode : std::uint8_t {
        GameOnly,
        GameAndPreview,
        NativeAggregate,
        MirrorGame
    };
    /** @brief Independent destinations. Neither route receives the other's samples. */
    enum class AudioOutputRole : std::uint8_t {
        Game,
        Preview
    };
    /** @brief Fallback never substitutes a device, aliases another route or changes the game selection. */
    enum class AudioPreviewFallback : std::uint8_t {
        Reject,
        DisableUnsupportedPreview
    };

    /** @brief Immutable evidence borrowed during admission of one logical runtime. */
    struct AudioOutputCandidate final {
        const AudioBackendProbe &probe;
        const AudioDeviceSnapshot &discovery;
        const AudioDeviceFormatRequest &request;
        const AudioNegotiatedDeviceFormat &format;
        AudioDeviceEpoch epoch;
        AudioClockExpectation clock;
        /** Host-resolved, nonzero process-local endpoint identity across runtimes and backend aliases. */
        std::uint64_t endpoint{};
        bool nativeAggregate{}; /**< Host confirmed this selected endpoint is itself a native aggregate. */
    };

    /** @brief Minimum output signal cost, excluding DSP state, conversion scratch and backend queues. */
    struct AudioOutputCost final {
        std::uint64_t callbackBytes{};    /**< One float processing block per active route. */
        std::uint64_t samplesPerSecond{}; /**< Nominal processing frames per second times channels. */
    };

    /** @brief Explicit resource ceilings and support for this exact concurrent endpoint pair. */
    struct AudioOutputPolicy final {
        AudioOutputMode mode{AudioOutputMode::GameOnly};
        AudioOutputCost limits;
        AudioCapabilitySupport concurrent{AudioCapabilitySupport::Unknown};
        AudioPreviewFallback fallback{AudioPreviewFallback::Reject};
    };

    /** @brief Only Accepted and PreviewDisabled carry routes. */
    enum class AudioOutputStatus : std::uint8_t {
        InvalidRequest,
        InvalidGame,
        InvalidPreview,
        DuplicateEndpoint,
        UnsupportedConcurrent,
        UnsupportedAggregate,
        UnsupportedMirror,
        BudgetExceeded,
        PreviewDisabled,
        Accepted
    };

    /** @brief One logical destination and its independent sample clock. */
    struct AudioOutputRoute final {
        AudioDeviceEpoch epoch;
        AudioClockExpectation clock;
        std::uint32_t sampleRate{};
    };

    /** @brief A rejected plan publishes no partial route. */
    struct AudioOutputPlan final {
        AudioOutputStatus status{AudioOutputStatus::InvalidRequest};
        AudioOutputCost cost;
        std::optional<AudioOutputRoute> game;
        std::optional<AudioOutputRoute> preview;

        /** @brief Gate a destination at dispatch. @param role Source role. @param current Current destination epoch.
         * @return True only for the corresponding admitted destination.
         */
        [[nodiscard]] bool RoutesTo(AudioOutputRole role, const AudioDeviceEpoch &current) const noexcept;
    };

    /** @brief Validate both candidates before publishing any route. No devices are opened here.
     * @param policy Host mode, cost ceilings and explicit concurrency evidence.
     * @param game Required game endpoint. @param preview Separate preview endpoint for GameAndPreview.
     * @return Complete plan, explicit degradation or typed rejection.
     */
    [[nodiscard]] AudioOutputPlan PlanAudioOutputs(const AudioOutputPolicy &policy, const AudioOutputCandidate &game,
                                                   const AudioOutputCandidate *preview = nullptr) noexcept;

    /** @brief Two observations of one output. Producer anchors define the comparison interval. */
    struct AudioOutputClockWindow final {
        AudioClockCorrelationSnapshot first;
        AudioClockCorrelationSnapshot last;
    };

    /** @brief Estimate the preview clock's lead over game in nominal audio seconds per producer second, scaled by 1e6.
     * @param plan Admitted independent pair. @param game Game clock observations. @param preview Preview observations.
     * @return Signed parts per million or no estimate for stale, paused, discontinuous or incomparable intervals.
     * This diagnostics-only value neither establishes synchronization nor adjusts playback.
     */
    [[nodiscard]] std::optional<double> EstimateAudioOutputDriftPpm(const AudioOutputPlan &plan, const AudioOutputClockWindow &game,
                                                                    const AudioOutputClockWindow &preview) noexcept;
}  // namespace Horo::Audio
