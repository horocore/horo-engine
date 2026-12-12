#pragma once

/** @file AudioFrontendFrame.h
 * @brief One normalized Horo middleware operation in the current output sample domain.
 */

#include "Horo/Audio/AudioMiddlewareVoiceBudget.h"
#include "Horo/Audio/AudioSpatialModel.h"

#include <optional>
#include <variant>

namespace Horo::Audio {
    /** @brief Distinct lifecycle operations. Cancellation aborts a pending post without a fade. */
    enum class AudioFrontendOperation : std::uint8_t { Post, UpdateSpatial, SetParameter, Stop, Cancel };

    /** @brief Stable parameter schema alternatives. No strings or adapter-specific values. */
    using AudioParameterValue = std::variant<float, std::int32_t, bool>;

    /** @brief One copied source or listener pose with its exact scene identity. */
    struct AudioFrontendPose final {
        AudioSpatialIdentity identity;
        AudioSpatialPose pose;
    };

    /** @brief Immutable single-operation handoff. Every operation carries the complete binding and owner identity. */
    struct AudioFrontendFrame final {
        std::uint32_t version{1};
        AudioFrontendOperation operation{AudioFrontendOperation::Post};
        AudioSceneContextHandle scene;
        AudioDeviceEpoch epoch;
        std::uint64_t contentGeneration{};
        std::uint64_t requestId{};    /**< Strictly increasing control correlation ID. */
        std::uint64_t sampleFrame{};  /**< Absolute frame in the acknowledged epoch. */
        AudioEventInstanceId instance;
        StableEventId event;
        AudioVoiceHandle proxy;       /**< Required for EventBridge and empty for BackendReplacement. */
        AudioPriority priority{};
        AudioBusId bus;
        AudioFrontendPose emitter;
        AudioFrontendPose listener;
        StableParameterId parameter;  /**< SetParameter only. */
        AudioParameterValue value{};  /**< Positive or negative zero float when no parameter is set. */
        std::uint32_t fadeFrames{};   /**< Stop only. Zero means immediate. */
    };

    /** @brief Check owner and field coherence before either adapter sees a frame.
     * @param frame Complete normalized Horo operation. @param model Immutable integration choice.
     * @return True for a well-formed operation. The consumer must still verify live epochs, sequence and bindings.
     */
    [[nodiscard]] bool ValidateAudioFrontendFrame(const AudioFrontendFrame &frame, AudioMiddlewareModel model) noexcept;

    /** @brief Prepare normalized work on control using current poses from one selected spatial publication.
     * @param intent Frame with explicit source/listener identities and active frontend device epoch.
     * @param spatial Owned scene extraction containing the selected listener and source.
     * @param model Immutable integration choice.
     * @return Validated value copy or empty for missing, ambiguous or malformed subjects or fields.
     */
    [[nodiscard]] std::optional<AudioFrontendFrame> PrepareAudioFrontendFrame(AudioFrontendFrame intent,
                                                                             const AudioSpatialFrame &spatial,
                                                                             AudioMiddlewareModel model) noexcept;
}  // namespace Horo::Audio
