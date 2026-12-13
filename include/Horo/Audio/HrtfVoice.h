#pragma once

/** @file HrtfVoice.h
 * @brief Uniform measured impulse grids and bounded, moving mono-to-binaural voices.
 */

#include "Horo/Audio/AudioPlanarBlock.h"
#include "Horo/Audio/SpatialVoiceProvider.h"

#include <array>
#include <memory>
#include <span>
#include <vector>

namespace Horo::Audio {
    /** @brief Stable identity for the first-party headphone provider. @return Provider ID on control. */
    [[nodiscard]] SpatialProviderId HrtfProviderId();

    /** @brief One causal impulse tap, left ear then right ear. */
    using HrtfTap = std::array<float, 2>;

    /** @brief Pinned listener profile. Host selection and any personalization stay outside audio processing. */
    struct HrtfGrid final {
        std::uint64_t profile{};
        std::uint64_t revision{};
        std::uint32_t sampleRate{};
        std::uint32_t azimuths{};   /**< Equally spaced from front clockwise, excluding duplicate endpoint. */
        std::uint32_t elevations{}; /**< One horizontal ring or evenly spaced rings from -90 to +90 degrees inclusive. */
        std::uint32_t taps{};       /**< Number of causal taps per measurement including ear arrival delays. */
    };

    /** @brief Control-allocated immutable coefficient storage shared by voices of one listener profile. */
    class HrtfBank final {
    public:
        /** @brief Validate and copy finite measurements on control.
         * @param grid Exact revision and dimensions. @param taps Elevation-major, then azimuth, then tap.
         * @param byteLimit Maximum coefficient bytes. @return Shared bank or typed rejection before publication.
         */
        [[nodiscard]] static Result<std::shared_ptr<const HrtfBank>> Prepare(HrtfGrid grid, std::span<const HrtfTap> taps,
                                                                           std::uint64_t byteLimit);
        /** @brief Inspect the pinned measurements. @return Exact profile and revision. */
        [[nodiscard]] const HrtfGrid &Grid() const noexcept;

    private:
        friend class HrtfVoice;
        HrtfBank(HrtfGrid grid, std::span<const HrtfTap> taps);
        HrtfGrid grid_;
        std::vector<HrtfTap> taps_;
        AudioProcessingFormat mono_, stereo_;
    };

    /** @brief Head-relative angles in degrees. Front is zero, right is positive and up is positive. */
    struct HrtfDirection final {
        float azimuth{};   /**< [-180,180] */
        float elevation{}; /**< [-90,90] */
        bool operator==(const HrtfDirection &) const = default;
    };

    /** @brief Admission limits select a compatible grid without truncating authored filters. */
    enum class HrtfQuality : std::uint8_t { Compact32, Full128 };

    /** @brief Render outcome. Invalid blocks preserve all signal history and destination bytes. */
    struct HrtfResult final {
        bool accepted{};
        std::uint32_t sanitizedSamples{};
    };

    /** @brief One mono voice at the bank rate. Create, move and destroy only on quiescent control.
     * Process never changes bank ownership. Drain with taps minus one silent frames.
     */
    class HrtfVoice final {
    public:
        /** @brief Admit one exact provider, quality and fixed work bound. No implicit layout or rate conversion.
         * @param request Mono-to-stereo provider and resource constraints. @param bank Retained immutable coefficients.
         * @param quality Maximum tap tier. @param smoothingFrames Mandatory nonzero ramp for movement.
         * @param productLimit Maximum per-block filter products including one direction update.
         * @return Prepared voice or explicit capability or budget failure. Optional fallback uses SpatialVoicePlan.
         */
        [[nodiscard]] static Result<HrtfVoice> Prepare(const SpatialVoiceRequest &request, std::shared_ptr<const HrtfBank> bank,
                                                       HrtfQuality quality, std::uint32_t smoothingFrames, std::uint64_t productLimit);
        /** @brief Transfer an inactive voice. @param other Detached voice. */
        HrtfVoice(HrtfVoice &&other) noexcept = default;
        /** @brief Render one block. The first direction applies immediately. Later changes ramp from the current filter.
         * @param input Mono source. @param output Disjoint left and right destination. @param direction Head-relative target.
         * @return Bounded outcome and sanitization count.
         */
        [[nodiscard]] HrtfResult Process(const AudioPlanarBlockView &input, AudioPlanarBlockView &output,
                                         HrtfDirection direction) noexcept;
        /** @brief Drop causal history and movement without releasing the profile. */
        void Reset() noexcept;

    private:
        HrtfVoice() = default;
        void Aim(HrtfDirection direction) noexcept;
        std::shared_ptr<const HrtfBank> bank_;
        std::array<HrtfTap, 128> current_{}, target_{};
        std::array<float, 128> ring_{};
        HrtfDirection direction_{};
        std::uint32_t maximumFrames_{}, smoothing_{}, remaining_{}, cursor_{};
        bool initialized_{};
    };
}  // namespace Horo::Audio
