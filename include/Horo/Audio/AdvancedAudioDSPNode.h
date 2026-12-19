#pragma once

/** @file AdvancedAudioDSPNode.h
 * @brief Prepared equalization, downward dynamics, distortion, delay and modulation effects.
 */

#include "Horo/Audio/AudioDSPNode.h"

#include <span>
#include <variant>

namespace Horo::Audio {
    /** @brief Constant-Q peaking biquad. Positive gain boosts the selected center frequency. */
    struct ParametricEQSettings final {
        float frequencyHz{1'000.0F}; /**< [20, 0.45 * sampleRate]. */
        float q{1.0F};               /**< [0.1, 16]. */
        float gainDb{};              /**< [-24, 24]. */
    };

    /** @brief Channel-linked downward expander or gate with exponential gain smoothing. */
    struct ExpanderSettings final {
        float thresholdDb{-48.0F}; /**< Peak threshold in dBFS, [-120, 0]. */
        float ratio{2.0F};         /**< Below-threshold dB slope, [1, 20]. */
        float attackMs{1.0F};      /**< Time constant when opening, [0, 60000]. Zero is instant. */
        float releaseMs{50.0F};    /**< Time constant when closing, [0, 60000]. Zero is instant. */
        bool hardGate{};           /**< Target silence below threshold instead of applying the slope. */
    };

    /** @brief Per-channel sample delay with no dry-path compensation. */
    struct FeedbackDelaySettings final {
        std::uint32_t delayFrames{2'400}; /**< Positive integer delay up to two seconds at the input rate. */
        float feedback{0.25F};            /**< Signed recirculation gain, [-0.95, 0.95]. */
        float mix{0.5F};                  /**< Linear wet fraction, [0, 1]. */
    };

    /** @brief Memoryless symmetric soft clipping. The wet signal is x / (1 + |x|) after drive. */
    struct DistortionSettings final {
        float driveDb{6.0F}; /**< Pre-saturation gain in dB, [0, 36]. */
        float mix{1.0F};     /**< Linear wet fraction, [0, 1]. */
    };

    /** @brief Fractional delay profiles driven by a sinusoidal oscillator. */
    enum class ModulatedDelayKind : std::uint8_t {
        Chorus, /**< Two opposed taps centered at 18 ms, with up to 8 ms excursion. */
        Flanger /**< One tap centered at 2 ms, with up to 1.75 ms excursion. */
    };

    /** @brief Interpolated delay with signed feedback and fixed oscillator settings. */
    struct ModulatedDelaySettings final {
        ModulatedDelayKind kind{ModulatedDelayKind::Chorus};
        float rateHz{0.5F}; /**< Oscillator frequency, [0.05, 10] Hz. */
        float depth{0.5F};  /**< Fraction of the profile's maximum excursion, [0, 1]. */
        float feedback{};   /**< Signed recirculation gain, [-0.95, 0.95]. */
        float mix{0.5F};    /**< Linear wet fraction, [0, 1]. */
    };

    /** @brief Four all-pass stages swept sinusoidally between two endpoint coefficients. */
    struct PhaserSettings final {
        float minimumHz{350.0F};   /**< Lower break frequency, [20, maximumHz]. */
        float maximumHz{2'000.0F}; /**< Upper break frequency, [minimumHz, 0.45 * sampleRate]. */
        float rateHz{0.5F};        /**< Oscillator frequency, [0.05, 10] Hz. */
        float mix{0.5F};           /**< Linear wet fraction, [0, 1]. */
    };

    /** @brief Exactly one fixed effect configuration, resolved on control before graph publication. */
    using AdvancedAudioDSPSettings = std::variant<ParametricEQSettings, ExpanderSettings, FeedbackDelaySettings, DistortionSettings,
                                                  ModulatedDelaySettings, PhaserSettings>;

    /**
     * @brief Optional first-party effects preserving every admitted layout, with zero latency and scratch.
     *
     * Only the expander links channels, using the absolute frame peak. Tails count silent frames
     * after the most recent nonzero input on each channel. EQ and phaser use nominal 120 dB decay per stage
     * at the slowest pole. Delay bounds repeats by the longest tap and 120 dB feedback decay.
     * Expander and distortion cannot emit tails. Modulation starts at zero sine phase, advances
     * through silence and restarts on explicit reset. Distortion operates at the input sample rate.
     * The host supplies disjoint input, output and aligned state storage. State remains bound
     * until reprepare or destruction. Bypass freezes all history and copies input or silences.
     * Replacing settings requires a newly prepared node.
     */
    class AdvancedAudioDSPNode final : public IAudioDSPNode {
    public:
        /** @brief Derive coefficients and resource requirements on control.
         * @param format Shared input and output format.
         * @param settings Effect-specific values. Invalid settings fail descriptor admission.
         * @param maximumFrames Block capacity bound.
         * @throws std::bad_alloc On descriptor allocation failure.
         */
        AdvancedAudioDSPNode(AudioProcessingFormat format, AdvancedAudioDSPSettings settings,
                             std::uint32_t maximumFrames = MaximumAudioCallbackFrames);
        AdvancedAudioDSPNode(const AdvancedAudioDSPNode &) = delete;
        AdvancedAudioDSPNode &operator=(const AdvancedAudioDSPNode &) = delete;

        /** @brief Inspect port and memory requirements. @return Immutable descriptor. */
        [[nodiscard]] const AudioDSPNodeDescriptor &Descriptor() const noexcept override;
        /** @brief Inspect the mixer work charge. @return Bounded sample operations per frame across all channels. */
        [[nodiscard]] std::uint64_t MaximumOperationsPerFrame() const noexcept;
        /** @brief Bind host-owned state and reset history.
         * @param context Borrowed memory and frame bound.
         * @return Success or typed admission error preserving the prior binding.
         */
        [[nodiscard]] Result<void> Prepare(const AudioDSPPrepareContext &context) override;
        /** @brief Process one bounded block on the callback owner.
         * @param context Borrowed ports and prepared state.
         * @return Exact work and remaining tail. Rejection preserves output and history.
         * Sample faults clear the requested output range and reset history.
         */
        [[nodiscard]] AudioDSPProcessResult Process(const AudioDSPProcessContext &context) noexcept override;
        /** @brief Reset active history without scanning the delay buffer. Safe before preparation. */
        void Reset() noexcept override;

    private:
        struct Biquad final {
            double b0{}, b1{}, b2{}, a2{};
        };

        struct Expander final {
            double threshold{}, slope{}, attack{}, release{};
            bool gate{};
        };

        struct Delay final {
            std::uint32_t length{};
            double center{}, excursion{}, feedback{}, mix{};
            bool dual{};
            double firstTap{}, secondTap{};
        };

        struct Distortion final {
            double drive{}, mix{};
        };

        struct Phaser final {
            double lower{}, upper{}, mix{}, coefficient{};
        };

        struct ChannelTail final {
            std::uint32_t remaining{};
            std::uint32_t written{}; /**< Valid ring frames since reset or expiration. */
        };

        /** @brief Normalize the peaking biquad and derive its pole decay bound. */
        bool Configure(ParametricEQSettings settings) noexcept;
        /** @brief Prepare the linked detector threshold and smoothing poles. */
        bool Configure(ExpanderSettings settings) noexcept;
        /** @brief Admit the delay length and finite repeat budget. */
        bool Configure(FeedbackDelaySettings settings) noexcept;
        /** @brief Prepare memoryless soft clipping. */
        bool Configure(DistortionSettings settings) noexcept;
        /** @brief Select chorus or flanger geometry and modulation rate. */
        bool Configure(ModulatedDelaySettings settings) noexcept;
        /** @brief Resolve endpoint poles for the four-stage phaser. */
        bool Configure(PhaserSettings settings) noexcept;
        /** @brief Admit the longest tap and its feedback lifetime. */
        bool ConfigureDelay(Delay delay) noexcept;

        /** @brief Discard one channel's history in constant time regardless of delay length. */
        void ClearHistory(std::size_t channel) noexcept;
        /** @brief Evaluate linked modulation once per frame. */
        void Modulate() noexcept;
        /** @brief Update linked dynamics once before processing any channel. */
        void UpdateGain(double peak) noexcept;
        /** @brief Interpolate one delay tap, suppressing unwritten history after reset. */
        double ReadTap(const double *ring, std::uint32_t length, std::uint32_t written, double frames) const noexcept;
        /** @brief Process one canonical sample using the prepared effect. */
        double Apply(double sample, std::size_t channel) noexcept;
        /** @brief Consume the silent-frame budget independently for each channel. */
        void Advance(std::size_t channel, bool excited) noexcept;

        AudioDSPNodeDescriptor m_Descriptor;
        std::variant<Biquad, Expander, Delay, Distortion, Phaser> m_Effect{Biquad{}};
        double *m_Storage{};
        std::uint32_t m_MaximumFrames{};
        std::span<ChannelTail> m_Tails;
        std::uint32_t m_Cursor{};
        double m_Phase{};
        double m_PhaseStep{};
    };
}  // namespace Horo::Audio
