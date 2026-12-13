#pragma once

/** @file SidechainDuckNode.h
 * @brief Opt-in linked peak ducking with a synchronous detector port.
 */

#include "Horo/Audio/AudioDSPNode.h"

namespace Horo::Audio {
    /** @brief Fixed control-side settings. All values must be finite. */
    struct SidechainDuckSettings final {
        float thresholdDb{-12.0F};   /**< Detector threshold in dBFS, [-120, 0]. */
        float duckAmountDb{6.0F};    /**< Positive attenuation in dB, [0, 120]. */
        float attackMs{10.0F};       /**< Attack time constant in milliseconds, [0, 60000]. Zero is instant. */
        float releaseMs{100.0F};     /**< Release time constant in milliseconds, [0, 60000]. Zero is instant. */
    };

    /**
     * @brief Apply one gain envelope to every main channel, driven by the current sidechain frame.
     *
     * Port 0 carries the main signal. Port 1 supplies a required, matching sidechain block.
     * Its absolute channel peak strictly above threshold selects attenuation, otherwise unity.
     * A one-pole smoother advances linear gain before applying it to the same frame.
     * The node has no lookahead, latency or tail. Bypass freezes gain and copies main or silences.
     * Input planes may be shared for reading. Output and state storage must be disjoint from
     * each other and all input planes. The host retains state until reprepare or destruction.
     */
    class SidechainDuckNode final : public IAudioDSPNode {
    public:
        /** @brief Construct an inert strategy on control.
         * @param format Shared main, detector and output format.
         * @param settings Fixed attenuation and time constants validated at preparation.
         * @param maximumFrames Block capacity bound.
         * @throws std::bad_alloc On descriptor allocation failure.
         */
        explicit SidechainDuckNode(AudioProcessingFormat format, SidechainDuckSettings settings = {},
                                   std::uint32_t maximumFrames = MaximumAudioCallbackFrames);
        SidechainDuckNode(const SidechainDuckNode &) = delete;
        SidechainDuckNode &operator=(const SidechainDuckNode &) = delete;

        /** @brief Inspect port and memory requirements. @return Stable descriptor. */
        [[nodiscard]] const AudioDSPNodeDescriptor &Descriptor() const noexcept override;
        /** @brief Compute coefficients and bind state on control.
         * @param context Borrowed aligned storage and selected frame limit.
         * @return Success at unity gain or a typed error preserving the prior binding.
         */
        [[nodiscard]] Result<void> Prepare(const AudioDSPPrepareContext &context) override;
        /** @brief Process one bounded block on the callback owner.
         * @param context Borrowed buffers and bound state.
         * @return Rejection leaves samples and history untouched. Nonfinite input faults silence
         * the requested output range and reset history.
         */
        [[nodiscard]] AudioDSPProcessResult Process(const AudioDSPProcessContext &context) noexcept override;
        /** @brief Restore unity gain on the processing owner. Safe before preparation. */
        void Reset() noexcept override;

    private:
        AudioDSPNodeDescriptor m_Descriptor;
        SidechainDuckSettings m_Settings;
        double m_Threshold{};
        double m_DuckedGain{};
        double m_AttackPole{};
        double m_ReleasePole{};
        double *m_Gain{};
        std::uint32_t m_MaximumFrames{};
    };
}  // namespace Horo::Audio
