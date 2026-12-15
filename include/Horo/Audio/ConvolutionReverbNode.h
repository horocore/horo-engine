#pragma once

/** @file ConvolutionReverbNode.h
 * @brief Bounded direct FIR convolution of a prepared mono impulse on independent channels.
 */

#include "Horo/Audio/AudioDSPNode.h"

#include <array>

namespace Horo::Audio {
    inline constexpr std::size_t MaximumConvolutionReverbTaps = 256;

    /** @brief Same-rate mono impulse, borrowed only during construction. No normalization or resampling is implicit. */
    struct ConvolutionReverbSettings final {
        std::uint32_t sampleRate{};
        std::span<const AudioSample> impulse; /**< One to 256 finite samples, including at least one normal nonzero tap. */
        float mix{1.0F};                      /**< Initial wet fraction in [0,1]. */
    };

    /** @brief Channel-preserving short convolution with zero algorithmic latency.
     * @details Leading silence belongs to the response. The final nonzero tap index is the exact tail bound.
     * Parameter 1 is the wet fraction. Ramps advance before each sample and the host supplies continuations.
     * Disjoint host planes, state and scratch are required. State retains the previous tailFrames inputs
     * per channel. One shared scratch window holds that history and one block for the current channel.
     * Bypass freezes all history. The render owner serializes processing, reset and detached reprepare.
     */
    class ConvolutionReverbNode final : public IAudioDSPNode {
    public:
        /** @brief Copy and validate coefficients on control. Invalid settings fail descriptor admission.
         * @param format Identical input and output format. All validated layouts preserve their channel order.
         * @param settings Mono impulse and default wet fraction.
         * @param maximumFrames Descriptor block ceiling.
         * @param maximumOperationsPerBlock Host budget for the largest prepared processing block.
         * @throws std::bad_alloc On descriptor allocation failure.
         */
        ConvolutionReverbNode(AudioProcessingFormat format, ConvolutionReverbSettings settings, std::uint32_t maximumFrames,
                              std::uint64_t maximumOperationsPerBlock);
        ConvolutionReverbNode(const ConvolutionReverbNode &) = delete;
        ConvolutionReverbNode &operator=(const ConvolutionReverbNode &) = delete;

        /** @brief Inspect the immutable layout, timing and storage contract. @return Stable descriptor. */
        [[nodiscard]] const AudioDSPNodeDescriptor &Descriptor() const noexcept override;
        /** @brief Inspect worst-case scalar work. @return Sample-operation units per frame across all channels. */
        [[nodiscard]] std::uint64_t MaximumOperationsPerFrame() const noexcept;
        /** @brief Bind host history and check the operation ceiling before activation.
         * @param context Borrowed aligned storage and selected maximum block length.
         * @return Success or typed admission error. Rejection preserves the current binding and history.
         */
        [[nodiscard]] Result<void> Prepare(const AudioDSPPrepareContext &context) override;
        /** @brief Render a borrowed block. Supply silence to drain the finite response.
         * @param context Exact prepared state and disjoint writable scratch plus current ports and mix.
         * @return Processed frame count and remaining tail. Rejection preserves history and output.
         * Numeric faults silence the entire requested range and invalidate history.
         */
        [[nodiscard]] AudioDSPProcessResult Process(const AudioDSPProcessContext &context) noexcept override;
        /** @brief Discard prior inputs and tail in constant time. Safe before preparation. */
        void Reset() noexcept override;

    private:
        /** @brief Accumulate one ordered tap sequence in double precision from the current input backwards. */
        [[nodiscard]] double Filter(const AudioSample *current) const noexcept;
        /** @brief Process one plane and extend the latest excitation across channels. */
        [[nodiscard]] AudioDSPFault Channel(const AudioDSPProcessContext &context, std::size_t channel, AudioSample *window,
                                            std::uint32_t &lastExcited) noexcept;

        AudioDSPNodeDescriptor m_Descriptor;
        std::array<AudioSample, MaximumConvolutionReverbTaps> m_Taps{};
        std::uint64_t m_Budget{};
        AudioSample *m_History{};
        std::uint32_t m_MaximumFrames{};
        std::uint32_t m_Remaining{};
    };
}  // namespace Horo::Audio
