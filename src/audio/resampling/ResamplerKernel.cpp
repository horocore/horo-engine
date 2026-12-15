#include "ResamplerKernel.h"

#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <ranges>
#include <utility>

namespace Horo::Audio::Detail {
    namespace {
        constexpr std::uint32_t PhaseIntervals = 1024;

        /** @brief Fix each sum to its logical tap index across ring wraps, including interpolated phases. */
        template <typename Weight>
        double Accumulate(const std::span<const float> history, const std::uint32_t oldest, const Weight &weight) noexcept {
            std::array<double, 4> lanes{};
            std::size_t tap{};
            const auto addSegment = [&lanes, &tap, &weight](const std::span<const float> segment) {
                std::size_t index{};
                while (index < segment.size() && tap % lanes.size() != 0) {
                    lanes[tap % lanes.size()] += static_cast<double>(segment[index++]) * weight(tap);
                    ++tap;
                }
                for (; index + lanes.size() <= segment.size(); index += lanes.size(), tap += lanes.size())
                    for (std::size_t lane = 0; lane < lanes.size(); ++lane)
                        lanes[lane] += static_cast<double>(segment[index + lane]) * weight(tap + lane);
                for (; index < segment.size(); ++index, ++tap)
                    lanes[tap % lanes.size()] += static_cast<double>(segment[index]) * weight(tap);
            };
            addSegment(history.subspan(oldest));
            addSegment(history.first(oldest));
            return (lanes[0] + lanes[1]) + (lanes[2] + lanes[3]);
        }

        /** @brief Interpolate finite normalized coefficients in double precision, matching the SIMD formula. */
        double Interpolate(const double lower, const double upper, const double blend) noexcept {
            return lower + (upper - lower) * blend;
        }

        /** @brief Use one row for an exact phase and interpolate only between rows. */
        double EvaluateScalar(const std::span<const float> history, const std::uint32_t oldest, const float *lower, const float *upper,
                              const double blend) noexcept {
            if (blend == 0.0)
                return Accumulate(history, oldest, [lower](const std::size_t tap) {
                    return lower[tap];
                });
            return Accumulate(history, oldest, [=](const std::size_t tap) {
                return Interpolate(lower[tap], upper[tap], blend);
            });
        }

        /** @brief Sample a finite Hann-windowed low-pass sinc; all transcendental work is control-thread-only. */
        double WindowedSinc(const double distance, const double radius, const double cutoff) {
            if (std::abs(distance) >= radius) {
                return 0.0;
            }
            const double argument = std::numbers::pi * distance * cutoff;
            const double sinc = argument == 0.0 ? 1.0 : std::sin(argument) / argument;
            return cutoff * sinc * (0.5 + 0.5 * std::cos(std::numbers::pi * distance / radius));
        }

        /** @brief Prepare one phase with unity DC gain, including the endpoint row used for interpolation. */
        void PreparePhase(const std::span<float> row, const double fraction, const double cutoff) {
            const double radius = static_cast<double>(row.size()) / 2.0;
            double total = 0.0;
            std::ranges::for_each(std::views::iota(std::size_t{0}, row.size()), [&](const std::size_t tap) {
                const double distance = static_cast<double>(tap) - radius + 1.0 - fraction;
                row[tap] = static_cast<float>(WindowedSinc(distance, radius, cutoff));
                total += row[tap];
            });
            std::ranges::for_each(row, [total](auto &coefficient) {
                coefficient = static_cast<float>(coefficient / total);
            });
        }
    }  // namespace

    /** @copydoc ResamplerKernel::CoefficientBytes */
    std::uint64_t ResamplerKernel::CoefficientBytes(const std::uint32_t taps) noexcept {
        return static_cast<std::uint64_t>(PhaseIntervals + 1) * taps * sizeof(float);
    }

    /** @copydoc ResamplerKernel::Prepare */
    Result<ResamplerKernel> ResamplerKernel::Prepare(const AudioResamplerPlan &plan, const std::uint64_t maximumBytes,
                                                     const AudioResamplerExecution execution) {
        ResamplerEvaluator evaluator{};
        switch (execution) {
            case AudioResamplerExecution::Scalar:
                evaluator = EvaluateScalar;
                break;
            case AudioResamplerExecution::Simd:
                evaluator = NativeResamplerEvaluator();
                break;
        }
        if (!evaluator) {
            return Result<ResamplerKernel>::Failure(MakeError(AudioErrors::OperationUnsupported));
        }
        const auto bytes = CoefficientBytes(plan.Taps());
        if (bytes > maximumBytes) {
            return Result<ResamplerKernel>::Failure(AudioErrors::BudgetFailure(AudioErrors::ResamplerBudgetExceeded,
                                                                               DiagnosticCode{"audio.budget.resampler_coefficient_bytes"},
                                                                               bytes, maximumBytes));
        }
        const auto count = bytes / sizeof(float);
        auto coefficients = std::make_unique<float[]>(static_cast<std::size_t>(count));
        const double cutoff = 0.9 / std::fmax(1.0, plan.InputStep());
        std::ranges::for_each(std::views::iota(std::uint32_t{0}, PhaseIntervals + 1), [&](const std::uint32_t phase) {
            const double fraction = static_cast<double>(phase) / PhaseIntervals;
            const auto row =
                std::span{coefficients.get(), static_cast<std::size_t>(count)}.subspan(static_cast<std::size_t>(phase) * plan.Taps(),
                                                                                       plan.Taps());
            if (plan.Descriptor().quality == AudioResamplerQuality::Linear) {
                row[0] = static_cast<float>(1.0 - fraction);
                row[1] = static_cast<float>(fraction);
            } else {
                PreparePhase(row, fraction, cutoff);
            }
        });
        return Result<ResamplerKernel>::Success(ResamplerKernel{std::move(coefficients), plan.Taps(), evaluator, execution});
    }

    /** @copydoc ResamplerKernel::Evaluate */
    double ResamplerKernel::Evaluate(const std::span<const float> history, std::uint32_t oldest, const double fraction) const noexcept {
        double result{};
        EvaluateFrame(history, oldest, fraction, std::span{&result, 1});
        return result;
    }

    /** @copydoc ResamplerKernel::EvaluateFrame */
    void ResamplerKernel::EvaluateFrame(const std::span<const float> history, const std::uint32_t oldest, const double fraction,
                                        const std::span<double> results) const noexcept {
        const double position = fraction * PhaseIntervals;
        const auto phase = static_cast<std::uint32_t>(position);
        const double blend = position - phase;
        const auto *lower = coefficients_.get() + static_cast<std::size_t>(phase) * taps_;
        const auto *upper = lower + taps_;
        // Both linear weights are common to every channel. A two-sample ring needs no segment traversal.
        if (taps_ == 2 && execution_ == AudioResamplerExecution::Scalar) {
            const double a = Interpolate(lower[0], upper[0], blend);
            const double b = Interpolate(lower[1], upper[1], blend);
            for (std::size_t channel = 0; channel < results.size(); ++channel) {
                const auto pair = history.subspan(channel * 2, 2);
                results[channel] = pair[oldest] * a + pair[1 - oldest] * b;
            }
            return;
        }
        // Share one interpolated row for multichannel sinc at up to 2:1 downsampling.
        constexpr std::size_t SharedTaps = 128;
        if (execution_ == AudioResamplerExecution::Scalar && results.size() >= 4 && taps_ > 2 && taps_ <= SharedTaps && blend != 0.0) {
            std::array<double, SharedTaps> weights{};
            for (std::size_t tap = 0; tap < taps_; ++tap)
                weights[tap] = Interpolate(lower[tap], upper[tap], blend);
            const auto weight = [&weights](const std::size_t tap) {
                return weights[tap];
            };
            for (std::size_t channel = 0; channel < results.size(); ++channel)
                results[channel] = Accumulate(history.subspan(channel * taps_, taps_), oldest, weight);
            return;
        }
        for (std::size_t channel = 0; channel < results.size(); ++channel)
            results[channel] = evaluator_(history.subspan(channel * taps_, taps_), oldest, lower, upper, blend);
    }

    /** @copydoc ResamplerKernel::StorageBytes */
    std::uint64_t ResamplerKernel::StorageBytes() const noexcept {
        return coefficients_ ? CoefficientBytes(taps_) : 0;
    }

    /** @copydoc ResamplerKernel::ResamplerKernel */
    ResamplerKernel::ResamplerKernel(std::unique_ptr<float[]> coefficients, const std::uint32_t taps, ResamplerEvaluator evaluator,
                                     const AudioResamplerExecution execution)
        : coefficients_(std::move(coefficients)), taps_(taps), execution_(execution), evaluator_(evaluator) {}
}  // namespace Horo::Audio::Detail
