#pragma once

/** @file SpeakerLayoutConverter.h
 * @brief Explicit, same-rate speaker conversion before the native device boundary.
 */

#include "Horo/Audio/AudioPlanarBlock.h"
#include "Horo/Foundation/Result.h"

#include <array>

namespace Horo::Audio {
    /** @brief Per-block diagnostics for the processing owner. */
    struct SpeakerLayoutConversionResult final {
        bool accepted{};                  /**< False leaves output samples and valid frame count untouched. */
        std::uint32_t processedFrames{};  /**< Input frames converted successfully. */
        std::uint32_t sanitizedSamples{}; /**< Nonfinite source samples replaced with silence, counted once per source. */
    };

    /**
     * @brief Immutable ADR-063 matrix for Mono, Stereo, 5.1 and 7.1, including reordered speaker roles.
     *
     * Version 1 preserves matching roles. Stereo fold-down adds center and same-side surrounds
     * (side and back) at 1/sqrt(2). Mono averages the stereo fold. Mono feeds a present center
     * directly or a stereo pair at 1/sqrt(2). The 7.1 to 5.1 fold adds each back channel to its
     * matching side at 1/sqrt(2). Each destination row is divided by its sum if greater than one.
     * LFE feeds LFE only. Unfed destinations are silent. No bass synthesis or sample-rate change.
     */
    class SpeakerLayoutConverter final {
    public:
        static constexpr std::uint32_t MatrixVersion = 1; /**< Stable conversion and normalization policy. */

        /**
         * @brief Prepare a complete role mapping on control, retaining independent format copies.
         * @param source Input rate and speaker roles.
         * @param destination Requested output rate and speaker roles.
         * @return Prepared converter or DeviceFormatUnsupported for mismatched rates or unsupported layouts.
         * @throws std::bad_alloc On format allocation failure.
         */
        [[nodiscard]] static Result<SpeakerLayoutConverter> Create(const AudioProcessingFormat &source,
                                                                   const AudioProcessingFormat &destination);

        /**
         * @brief Convert all valid frames without allocation, implicit clipping or retained block views.
         * @param input Canonical source matching the prepared input. Nonfinite samples become silence.
         * @param output Disjoint matching destination with capacity for all valid input frames.
         * @return Admission and sanitization counts. Successful calls update output.validFrames
         * and leave storage beyond that range untouched. The host owns fault reporting.
         */
        [[nodiscard]] SpeakerLayoutConversionResult Process(const AudioPlanarBlockView &input, AudioPlanarBlockView &output) const noexcept;

    private:
        static constexpr std::size_t MaximumSpeakers = 8;
        using Row = std::array<double, MaximumSpeakers>;

        SpeakerLayoutConverter(const AudioProcessingFormat &source, const AudioProcessingFormat &destination);

        AudioProcessingFormat m_Source;
        AudioProcessingFormat m_Destination;
        std::array<std::size_t, MaximumSpeakers> m_SourcePlanes{}; /**< Canonical accumulation order to input plane. */
        std::array<Row, MaximumSpeakers> m_Rows{};                 /**< Destination plane by canonical source role. */
    };
}  // namespace Horo::Audio
