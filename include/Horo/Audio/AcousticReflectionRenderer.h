#pragma once

/** @file AcousticReflectionRenderer.h
 * @brief Fixed-state indirect acoustic path rendering into a listener-local first-order AmbiX field.
 */

#include "Horo/Audio/AudioAcousticPaths.h"
#include "Horo/Audio/AudioPlanarBlock.h"
#include "Horo/Foundation/Result.h"

#include <array>
#include <memory>

namespace Horo::Audio {
    /** @brief Explicit quality selection. Admission never drops paths or downgrades the profile. */
    enum class AcousticReflectionQuality : std::uint8_t {
        Broadband, /**< Use each path's middle-band gain across the spectrum. */
        ThreeBand  /**< Complementary low, middle and high bands with two one-pole crossovers. */
    };

    /** @brief Hard preparation limits and linear wet levels for one source and listener. */
    struct AcousticReflectionProfile final {
        std::uint32_t sampleRate{};
        std::uint32_t maximumFrames{MaximumAudioCallbackFrames};
        AcousticReflectionQuality quality{AcousticReflectionQuality::ThreeBand};
        float earlySeconds{0.08F};       /**< Paths up to this arrival time are early, in [0,2] seconds. */
        float earlyGain{1.0F};          /**< Early reflection amplitude, [0,1]. */
        float lateGain{1.0F};           /**< Late reflection amplitude, [0,1]. */
        float lateDirectionality{};     /**< Late directional component, from W only (0) to full direction (1). */
        std::size_t maximumStateBytes{32U * 1024U * 1024U};
        std::uint32_t maximumTailFrames{MaximumAudioSampleRate * 3};
        std::uint32_t maximumOperationsPerFrame{1'024};
    };

    /** @brief Immutable per-instance cost, excluding allocator bookkeeping and downstream decoder work. */
    struct AcousticReflectionCost final {
        std::size_t stateBytes{};           /**< Processor, two owned channel layouts and all delay storage. */
        std::uint32_t tailFrames{};         /**< Maximum additional frames after the most recent nonzero input. */
        std::uint32_t operationsPerFrame{}; /**< Conservative scalar work charge, including single-frame block validation. */
        std::uint32_t earlyPaths{};
        std::uint32_t latePaths{};
        static constexpr std::uint32_t LatencyFrames = 0; /**< Causal path delay is authored propagation, not processing latency. */
        static constexpr std::size_t ScratchBytes = 0;
    };

    /** @brief Bounded progress. Rejection preserves signal, output and history. */
    struct AcousticReflectionResult final {
        bool accepted{};
        std::uint32_t processedFrames{};
        std::uint32_t remainingTailFrames{};
        std::uint32_t sanitizedSamples{}; /**< Nonfinite inputs and unrepresentable field samples replaced by silence. */
    };

    /**
     * @brief Mono input to an indirect-only listener-local ACN/SN3D field, ordered W,Y,Z,X.
     *
     * World queries and provider lifetime stay with control. Create copies all active paths into
     * an independent prepared renderer. The host publishes only the matching source/listener epoch.
     * Render the direct voice separately. Feed the field to an admitted Ambisonic decoder with
     * identity listener orientation, since the incoming directions are already listener-relative.
     * The owner supplies silence to drain the tail. Reset discards pending reflections immediately.
     * Prepare, move and destroy only on the quiescent owner. Process is exclusive and allocation-free.
     */
    class AcousticReflectionRenderer final {
    public:
        /** @brief Validate and precompute the complete path set before allocating the delay ring.
         * @param paths Bounded provider results in listener space.
         * @param profile Sample rate, frame limit, quality, wet levels and hard budgets.
         * @return Prepared renderer or typed rejection.
         * @throws std::bad_alloc On format or delay storage allocation failure.
         */
        [[nodiscard]] static Result<AcousticReflectionRenderer> Create(const AudioAcousticPathSet &paths,
                                                                      const AcousticReflectionProfile &profile);

        AcousticReflectionRenderer(AcousticReflectionRenderer &&) = default;
        AcousticReflectionRenderer &operator=(AcousticReflectionRenderer &&) = default;
        AcousticReflectionRenderer(const AcousticReflectionRenderer &) = delete;
        AcousticReflectionRenderer &operator=(const AcousticReflectionRenderer &) = delete;

        /** @brief Inspect admitted resource use. @return Immutable requirements for this renderer. */
        [[nodiscard]] const AcousticReflectionCost &Cost() const noexcept {
            return m_Cost;
        }
        /** @brief Inspect the canonical mono format. @return Owned input format. */
        [[nodiscard]] const AudioProcessingFormat &InputFormat() const noexcept {
            return m_Input;
        }
        /** @brief Inspect the first-order field format. @return Owned output format. */
        [[nodiscard]] const AudioProcessingFormat &OutputFormat() const noexcept {
            return m_Output;
        }
        /** @brief Process a nonempty prefix without retaining borrowed views.
         * @param input Canonical mono signal, up to the profile frame limit.
         * @param output Disjoint matching field. Unused suffix capacity is untouched.
         * @return Exact progress, remaining drain bound and sample diagnostics.
         */
        [[nodiscard]] AcousticReflectionResult Process(const AudioPlanarBlockView &input, AudioPlanarBlockView &output) noexcept;
        /** @brief Invalidate the history without scanning the ring. */
        void Reset() noexcept;

    private:
        using Field = std::array<double, 4>;
        struct Tap final {
            std::uint32_t delay{};
            double fraction{};
            std::array<double, 3> weights{};
            Field field{};
        };
        /** @brief Prepare fixed coefficients, directions and costs on control. */
        AcousticReflectionRenderer(const AudioAcousticPathSet &paths, const AcousticReflectionProfile &profile);
        /** @brief Store one mono sample and optionally the two filtered components. */
        void Store(double sample) noexcept;
        /** @brief Project one historical sample using the prepared band weights. */
        double Read(const Tap &tap, std::uint32_t delay) const noexcept;
        /** @brief Accumulate delayed pressure into the four first-order components. */
        Field Render(double sample) noexcept;

        AudioProcessingFormat m_Input;
        AudioProcessingFormat m_Output;
        AcousticReflectionCost m_Cost;
        std::array<Tap, MaximumAudioAcousticPaths> m_Taps{};
        std::size_t m_Count{};
        std::uint32_t m_MaximumFrames{};
        std::uint32_t m_Length{};
        std::uint32_t m_Stride{};
        std::unique_ptr<double[]> m_Ring;
        std::array<double, 2> m_Poles{};
        std::array<double, 2> m_Filter{};
        std::uint32_t m_Cursor{};
        std::uint32_t m_Age{};
        std::uint32_t m_Remaining{};
    };
}  // namespace Horo::Audio
