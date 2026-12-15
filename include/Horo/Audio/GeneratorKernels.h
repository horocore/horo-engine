#pragma once

/** @file GeneratorKernels.h
 * @brief Allocation-free sample generators for a prepared voice-local procedural plan.
 *
 * One kernel advances one scalar signal per call. The plan explicitly fans a shared signal
 * out to multiple channels or instantiates independent kernels for separate planes. Kernels
 * own no resources and never retain sample views. Calls are exclusive to the processing owner.
 */

#include <cstddef>
#include <cstdint>
#include <span>

namespace Horo::Audio {
    /** @brief Fixed requirements for one scalar instance. Scratch excludes the plan's output slot. */
    struct GeneratorKernelCost final {
        std::size_t stateBytes{};            /**< Includes all instance state and padding. */
        std::size_t scratchBytes{};          /**< Additional host scratch. */
        std::uint32_t operationsPerSample{}; /**< Worst-case scalar work charge for a single step. */
    };

    /** @brief Analytic unit-amplitude shapes sampled at the current normalized phase. */
    enum class GeneratorWaveform : std::uint8_t {
        Sine,     /**< sin(2 pi phase). */
        Triangle, /**< -1 at phase zero, +1 at phase 0.5. */
        Saw,      /**< Rising from -1 toward +1. */
        Square    /**< +1 for the first half-cycle and -1 for the second. */
    };

    /** @brief Phase-continuous oscillator. Discontinuous shapes are unfiltered at the plan rate. */
    class GeneratorOscillator final {
    public:
        /** @brief Inspect the fixed plan charge. @return Per-instance requirements. */
        [[nodiscard]] static constexpr GeneratorKernelCost Cost() noexcept {
            return {sizeof(GeneratorOscillator), 0, 128};
        }

        /** @brief Restart at a normalized phase.
         * @param phase Finite cycles in [0,1). Invalid values preserve the previous phase.
         */
        void Reset(double phase = 0.0) noexcept;

        /** @brief Sample the current phase and advance once.
         * @param waveform Admitted waveform.
         * @param cyclesPerFrame Frequency divided by the explicit plan sample rate, in [0,0.5].
         * @return Unit-amplitude signal. Invalid arguments produce silence without advancing.
         */
        [[nodiscard]] float Next(GeneratorWaveform waveform, double cyclesPerFrame) noexcept;

    private:
        double m_Phase{};
        double m_PhaseError{};
    };

    /** @brief Explicitly seeded PCG RXS-M-XS 64/64 stream, with no global entropy. */
    class GeneratorNoise final {
    public:
        /** @brief Inspect the fixed plan charge. @return Per-instance requirements. */
        [[nodiscard]] static constexpr GeneratorKernelCost Cost() noexcept {
            return {sizeof(GeneratorNoise), 0, 32};
        }

        /** @brief Restart a reproducible noise stream.
         * @param seed Voice-instance seed supplied by the owning plan.
         * @param streamId Stable node/stream identity, including channel identity for independent noise.
         */
        void Reset(std::uint64_t seed, std::uint64_t streamId) noexcept;
        /** @brief Advance one step and map the high 24 output bits to binary32.
         * @return Noise in [-1,1), or silence until explicitly seeded.
         */
        [[nodiscard]] float Next() noexcept;

    private:
        std::uint64_t m_State{};
        std::uint64_t m_Increment{};
    };

    /** @brief Linear envelope parameters expressed in plan frames. Zero durations skip their stage. */
    struct GeneratorADSR final {
        std::uint32_t attackFrames{};
        std::uint32_t decayFrames{};
        float sustain{1.0F}; /**< Finite sustain level in [0,1]. */
        std::uint32_t releaseFrames{};
    };

    /** @brief Gate-driven envelope. Retrigger and early release start from the current level. */
    class GeneratorEnvelope final {
    public:
        /** @brief Inspect the fixed plan charge. @return Per-instance requirements. */
        [[nodiscard]] static constexpr GeneratorKernelCost Cost() noexcept {
            return {sizeof(GeneratorEnvelope), 0, 48};
        }

        /** @brief Silence immediately and forget pending release or attack. */
        void Reset() noexcept;
        /** @brief Advance the first active stage by one sample before returning its value.
         * @param shape Current settings. A changed target is reached over the remaining stage frames.
         * @param gate True while held. Falling gate starts release and rising gate starts attack.
         * @return Linear level in [0,1]. Invalid sustain produces silence without changing state.
         */
        [[nodiscard]] float Next(const GeneratorADSR &shape, bool gate) noexcept;

    private:
        enum class Stage : std::uint8_t {
            Idle,
            Attack,
            Decay,
            Sustain,
            Release
        };
        /** @brief Start a new stage at the current level. */
        void Begin(Stage next) noexcept;
        /** @brief Execute one nonzero-duration linear segment step. */
        float Advance(double target, std::uint32_t duration, Stage next) noexcept;

        double m_Level{};
        std::uint32_t m_Elapsed{};
        Stage m_Stage{Stage::Idle};
    };

    /** @brief Same-rate sampler over one pinned PCM plane. Rate conversion belongs to a prepared resampler. */
    class GeneratorSampler final {
    public:
        /** @brief Inspect the fixed plan charge. @return Instance requirements excluding immutable PCM. */
        [[nodiscard]] static constexpr GeneratorKernelCost Cost() noexcept {
            return {sizeof(GeneratorSampler), 0, 16};
        }

        /** @brief Return to frame zero. Reset before switching resources. */
        void Reset() noexcept;
        /** @brief Read one frame without retaining the resource.
         * @param monoPCM Same immutable plane on each step. The host retains its lease.
         * @param loop Wrap the full plane immediately after the final frame if enabled.
         * @return Finite sample preserving headroom. Nonfinite samples consume one silent frame.
         * Empty or exhausted input returns silence until reset.
         */
        [[nodiscard]] float Next(std::span<const float> monoPCM, bool loop = false) noexcept;

        /** @brief Inspect playback completion. @return True after the final nonlooping frame or an empty read. */
        [[nodiscard]] bool Finished() const noexcept {
            return m_Finished;
        }

    private:
        std::size_t m_Cursor{};
        bool m_Finished{};
    };
}  // namespace Horo::Audio
