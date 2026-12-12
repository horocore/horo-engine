#pragma once

/** @file AudioRatePhase.h
 * @brief Build-only neutral pitch clock shared by the resampler and logical playback cursor.
 */

#include "Horo/Audio/AudioResamplerPlan.h"

namespace Horo::Audio::Detail {
    /** @brief Accumulate a bounded remainder for one owner. Reset on a clock discontinuity or rate change. */
    class AudioRatePhase final {
    public:
        /** @brief Advance one output frame without rounding the source phase.
         * @param format Rates from an admitted plan. Both rates are bounded by 384 kHz.
         * @param fraction Receives the normalized fractional position for interpolation or cursor reporting.
         * @return Whole source frames crossed by this step.
         */
        [[nodiscard]] std::uint32_t Advance(const AudioResamplerDescriptor &format, double &fraction) noexcept {
            const auto units = remainder_ + format.inputRate;
            remainder_ = units % format.outputRate;
            fraction = static_cast<double>(remainder_) / format.outputRate;
            return units / format.outputRate;
        }

    private:
        std::uint32_t remainder_{};
    };
}  // namespace Horo::Audio::Detail
