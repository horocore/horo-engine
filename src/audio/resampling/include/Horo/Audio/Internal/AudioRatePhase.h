#pragma once

/** @file AudioRatePhase.h
 * @brief Build-only neutral pitch clock shared by the resampler and logical playback cursor.
 */

#include "Horo/Audio/AudioResamplerPlan.h"

namespace Horo::Audio::Detail {
    /** @brief Accumulate a bounded remainder for one owner. Reset on a clock discontinuity or rate change. */
    class AudioRatePhase final {
    public:
        /** @brief Advance a bounded output block without rounding the source phase.
         * @param format Rates from an admitted plan. Both rates are bounded by 384 kHz.
         * @param fraction Receives the normalized fractional position for interpolation or cursor reporting.
         * @param frames Number of emitted or virtual output frames, at most 4,096 per call.
         * @return Whole source frames crossed by this step.
         */
        [[nodiscard]] std::uint32_t Advance(const AudioResamplerDescriptor &format, double &fraction,
                                            const std::uint32_t frames = 1) noexcept {
            // 4096 * 384000 plus a remainder below 384000 fits in 32 bits.
            const auto units = remainder_ + format.inputRate * frames;
            remainder_ = units % format.outputRate;
            fraction = static_cast<double>(remainder_) / format.outputRate;
            return units / format.outputRate;
        }

    private:
        std::uint32_t remainder_{};
    };
}  // namespace Horo::Audio::Detail
