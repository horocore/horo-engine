#include "ResamplerSimd.h"

#include <cmath>

#if defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#elif defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

namespace Horo::Audio::Detail {
#if (defined(__aarch64__) && defined(__ARM_NEON)) || defined(__SSE2__) || defined(_M_X64)
    namespace {
        /** @brief Sum one contiguous ring segment with bounded two-lane loads and an explicit odd tail. */
        template <bool Interpolate>
        double DotSegment(const std::span<const float> samples, const float *lower, const float *upper, const double blend) noexcept {
            std::size_t index = 0;
#if defined(__aarch64__) && defined(__ARM_NEON)
            auto sum = vdupq_n_f64(0.0);
            const auto weight = vdupq_n_f64(blend);
            for (; index + 1 < samples.size(); index += 2) {
                auto coefficient = vcvt_f64_f32(vld1_f32(lower + index));
                if constexpr (Interpolate) {
                    const auto b = vcvt_f64_f32(vld1_f32(upper + index));
                    coefficient = vaddq_f64(coefficient, vmulq_f64(vsubq_f64(b, coefficient), weight));
                }
                sum = vaddq_f64(sum, vmulq_f64(vcvt_f64_f32(vld1_f32(samples.data() + index)), coefficient));
            }
            double result = vgetq_lane_f64(sum, 0) + vgetq_lane_f64(sum, 1);
#else
            const auto pair = [](const float *values) noexcept {
                // Read exactly two floats even at the last pair of an unaligned ring segment.
                return _mm_cvtps_pd(_mm_castsi128_ps(_mm_loadu_si64(values)));
            };
            auto sum = _mm_setzero_pd();
            const auto weight = _mm_set1_pd(blend);
            for (; index + 1 < samples.size(); index += 2) {
                auto coefficient = pair(lower + index);
                if constexpr (Interpolate) {
                    const auto b = pair(upper + index);
                    coefficient = _mm_add_pd(coefficient, _mm_mul_pd(_mm_sub_pd(b, coefficient), weight));
                }
                sum = _mm_add_pd(sum, _mm_mul_pd(pair(samples.data() + index), coefficient));
            }
            double result = _mm_cvtsd_f64(sum) + _mm_cvtsd_f64(_mm_unpackhi_pd(sum, sum));
#endif
            if (index < samples.size()) {
                double coefficient = lower[index];
                if constexpr (Interpolate)
                    coefficient = std::lerp(coefficient, static_cast<double>(upper[index]), blend);
                result += samples[index] * coefficient;
            }
            return result;
        }

        /** @brief Evaluate both contiguous halves without vector loads crossing the ring boundary. */
        double EvaluateNative(const std::span<const float> history, const std::uint32_t oldest, const float *lower, const float *upper,
                              const double blend) noexcept {
            const auto first = history.subspan(oldest);
            const auto second = history.first(oldest);
            if (blend == 0.0)
                return DotSegment<false>(first, lower, upper, blend) +
                       DotSegment<false>(second, lower + first.size(), upper + first.size(), blend);
            return DotSegment<true>(first, lower, upper, blend) +
                   DotSegment<true>(second, lower + first.size(), upper + first.size(), blend);
        }
    }  // namespace
#endif

    /** @copydoc NativeResamplerEvaluator */
    ResamplerEvaluator NativeResamplerEvaluator() noexcept {
#if (defined(__aarch64__) && defined(__ARM_NEON)) || defined(__SSE2__) || defined(_M_X64)
        return &EvaluateNative;
#else
        return nullptr;
#endif
    }
}  // namespace Horo::Audio::Detail
