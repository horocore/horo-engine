#pragma once

/** @file OfflineTimeStretch.h
 * @brief Pitch-preserving waveform similarity overlap-add for complete offline PCM clips.
 */

#include "Horo/Audio/AudioFormat.h"
#include "Horo/Foundation/CancellationToken.h"
#include "Horo/Foundation/Result.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace Horo::Audio {
    /** @brief Exact clip lengths in one sample-rate domain. Non-unity duration ratios range from 1/2 through 2. */
    struct OfflineStretchDescriptor final {
        std::uint32_t sampleRate{};
        AudioSpeakerPreset layout{AudioSpeakerPreset::Mono};
        std::uint32_t inputFrames{};
        std::uint32_t outputFrames{};
    };

    /** @brief Explicit limits for one prepared whole-clip operation. */
    struct OfflineStretchBudget final {
        std::uint64_t maximumPcmBytes{};       /**< Caller-owned input plus output planes. */
        std::size_t maximumStateBytes{};       /**< Immutable prepared object. */
        std::uint64_t maximumSampleAccesses{}; /**< Work ceiling in scalar PCM reads and writes. */
    };

    /** @brief Offline resource and progress contract. The complete input must exist before rendering begins. */
    struct OfflineStretchRequirements final {
        std::uint64_t pcmBytes{};
        std::size_t stateBytes{};
        std::size_t scratchBytes{};     /**< No external scratch. The previous output overlap supplies the reference. */
        std::uint64_t sampleAccesses{}; /**< Conservative upper bound including validation and cancellation cleanup. */
        std::uint32_t hopFrames{};
        std::uint32_t searchRadiusFrames{};
        std::uint32_t latencyFrames{}; /**< No leading output padding. This is not a streaming latency guarantee. */
        std::uint32_t tailFrames{};    /**< No drain call or frames beyond the declared destination. */
    };

    /** @brief Borrowed 64-byte aligned planes with exact frame lengths. Leave right empty for mono. */
    template <typename Sample> struct OfflineStretchClip final {
        std::uint32_t sampleRate{};
        std::span<Sample> monoOrLeft;
        std::span<Sample> right;
    };

    /** @brief Only Complete publishes PCM. Malformed input and preflight cancellation leave the destination untouched. */
    enum class OfflineStretchStatus : std::uint8_t {
        Complete,
        InvalidBuffer,
        NonFiniteInput,
        Cancelled
    };

    /** @brief Exact input and output extents committed, zero on failure. */
    struct OfflineStretchProgress final {
        OfflineStretchStatus status{OfflineStretchStatus::InvalidBuffer};
        std::uint32_t consumed{};
        std::uint32_t produced{};
    };

    /** @brief Optional offline provider. No live playback-speed control, graph port or implicit sample-rate conversion. */
    class OfflineTimeStretch final {
    public:
        /** @brief Admit mono or stereo processing with a shared search offset for all channels.
         * @param descriptor Positive lengths up to 2^24 frames. Non-unity lengths must each span at least four 10 ms hops.
         * @param budget Hard PCM, state and work limits.
         * @return Immutable plan or a typed descriptor or budget error.
         */
        [[nodiscard]] static Result<OfflineTimeStretch> Prepare(OfflineStretchDescriptor descriptor, OfflineStretchBudget budget);

        /** @brief Inspect admitted clip lengths and format. @return Owned plan metadata. */
        [[nodiscard]] const OfflineStretchDescriptor &Descriptor() const noexcept;

        /** @brief Inspect the complete work and storage reservation. @return Immutable requirements. */
        [[nodiscard]] const OfflineStretchRequirements &Requirements() const noexcept;

        /** @brief Render a complete clip on an offline worker without allocating or retaining storage.
         * @param input Exact finite source with disjoint planar channels.
         * @param output Exact destination at the same sample rate. All planes must be mutually disjoint.
         * @param cancellation Cooperative cancellation. Cancellation during synthesis clears the destination.
         * @return Complete frame counts or a typed failure. Only publish the destination on success.
         */
        [[nodiscard]] OfflineStretchProgress Render(OfflineStretchClip<const AudioSample> input, OfflineStretchClip<AudioSample> output,
                                                    const CancellationToken &cancellation = {}) const noexcept;

    private:
        OfflineTimeStretch(OfflineStretchDescriptor descriptor, OfflineStretchRequirements requirements) noexcept;
        OfflineStretchDescriptor descriptor_;
        OfflineStretchRequirements requirements_;
    };
}  // namespace Horo::Audio
