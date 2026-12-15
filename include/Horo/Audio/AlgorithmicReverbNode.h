#pragma once

/** @file AlgorithmicReverbNode.h
 * @brief Bounded feedback delay network for mixer returns and inline effects.
 */

#include "Horo/Audio/AudioDSPNode.h"
#include "Horo/Audio/MixerAssetSchema.h"

#include <array>

namespace Horo::Audio {
    /** @brief Fixed network density and cost selected before graph admission. */
    enum class ReverbQuality : std::uint8_t {
        Economy, /**< Two delay lines per channel. */
        Standard /**< Four delay lines per channel. */
    };

    /**
     * @brief Channel-preserving algorithmic reverb with independently damped, orthogonally mixed delays.
     *
     * Local parameters in order are nominal 60 dB decay in seconds (ID 1, [0.05, 8]), damping
     * (ID 2, [0, 1]) and linear wet fraction (ID 3, [0, 1]). A send return normally uses mix 1.
     * Each segment advances one step before its first sample. The host supplies continuations.
     * The last nonzero input arms its selected decay duration rounded up plus the longest delay.
     * Each silent frame consumes one tail frame. Later automation cannot prolong this deadline.
     * Descriptor tailFrames bounds all admitted settings. Reset and expiry discard all history.
     * Bypass freezes history and the deadline. The dry path adds no latency.
     *
     * Control prepares aligned host storage retained until reprepare or destruction. The callback
     * owner supplies that storage and disjoint input and output planes for each process call.
     */
    class AlgorithmicReverbNode final : public IAudioDSPNode {
    public:
        /** @brief Declare an inert reverb network and its resource bounds on control.
         * @param format Shared input and output format.
         * @param settings Default parameter values from the mixer effect.
         * @param quality Fixed delay network density.
         * @param maximumFrames Maximum admitted block length.
         * @throws std::bad_alloc On descriptor allocation failure.
         */
        explicit AlgorithmicReverbNode(AudioProcessingFormat format, MixerReverbEffectParameters settings = {},
                                       ReverbQuality quality = ReverbQuality::Standard,
                                       std::uint32_t maximumFrames = MaximumAudioCallbackFrames);
        AlgorithmicReverbNode(const AlgorithmicReverbNode &) = delete;
        AlgorithmicReverbNode &operator=(const AlgorithmicReverbNode &) = delete;

        /** @brief Inspect immutable requirements. @return The descriptor for graph admission. */
        [[nodiscard]] const AudioDSPNodeDescriptor &Descriptor() const noexcept override;
        /** @brief Inspect the worst-case work charge. @return Mixer sample-operation units per frame across all channels. */
        [[nodiscard]] std::uint64_t MaximumOperationsPerFrame() const noexcept;
        /** @brief Bind host-owned delay storage and reset history.
         * @param context Borrowed state storage and frame limit.
         * @return Success or typed admission error preserving the prior binding.
         */
        [[nodiscard]] Result<void> Prepare(const AudioDSPPrepareContext &context) override;
        /** @brief Render a bounded block, including silent input during a tail.
         * @param context Borrowed ports, parameter segments and prepared storage.
         * @return Exact work and remaining lifetime. Rejection preserves output and history.
         * Sample faults silence the entire requested range and reset history.
         */
        [[nodiscard]] AudioDSPProcessResult Process(const AudioDSPProcessContext &context) noexcept override;
        /** @brief Invalidate history in constant time. Safe before preparation. */
        void Reset() noexcept override;

    private:
        struct Delay final {
            std::size_t offset{};
            std::uint32_t length{};
            std::uint32_t cursor{};
            double feedback{};
        };

        /** @brief Derive feedback once per changed decay value. */
        void SetDecay(double seconds) noexcept;
        /** @brief Read, scatter and write the active lines of one channel. */
        double Reverberate(std::size_t channel, double sample, double damping) noexcept;
        /** @brief Advance all delay cursors and expire the tail on its final frame. */
        void Advance(bool excited) noexcept;

        AudioDSPNodeDescriptor m_Descriptor;
        std::array<Delay, 4> m_Delays{};
        std::size_t m_LineCount{};
        std::size_t m_ChannelStride{};
        double *m_Storage{};
        double m_Decay{};
        std::uint32_t m_Duration{};
        std::uint32_t m_MaximumFrames{};
        std::uint32_t m_PrimedFrames{};
        std::uint32_t m_Remaining{};
    };
}  // namespace Horo::Audio
