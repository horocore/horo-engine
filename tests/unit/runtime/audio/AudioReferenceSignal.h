#pragma once

/** @file AudioReferenceSignal.h
 * @brief Deterministic PCM fixtures and sample comparisons for headless Audio tests.
 */

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <random>
#include <span>

namespace Horo::Tests::AudioReference {
    /** @brief Place one unit impulse at a known frame in a silent mono plane. */
    inline void Impulse(const std::span<float> plane, const std::size_t frame) {
        REQUIRE(frame < plane.size());
        std::ranges::fill(plane, 0.0F);
        plane[frame] = 1.0F;
    }

    /** @brief Integrate a linear frequency ramp over the plane duration. Equal endpoints generate a sine. */
    inline void Sweep(const std::span<float> plane, const std::uint32_t rate, const double startHz, const double endHz) {
        REQUIRE_FALSE(plane.empty());
        REQUIRE(rate > 0);
        const double slope = (endHz - startHz) * rate / static_cast<double>(plane.size());
        for (std::size_t frame = 0; frame < plane.size(); ++frame) {
            const double time = static_cast<double>(frame) / rate;
            plane[frame] = static_cast<float>(std::sin(2.0 * std::numbers::pi * time * (startHz + 0.5 * slope * time)));
        }
    }

    /** @brief Generate repeatable noise in [-1, 1) from the high 24 bits, independent of library distribution algorithms. */
    inline void Noise(const std::span<float> plane, const std::uint32_t seed) {
        std::mt19937 engine{seed};
        for (auto &sample : plane)
            sample = static_cast<float>(engine() >> 8) * 0x1p-23F - 1.0F;
    }

    /** @brief Repeat a nonempty period into a separate plane, including a partial final cycle. */
    inline void Loop(const std::span<float> plane, const std::span<const float> period) {
        REQUIRE_FALSE(period.empty());
        for (std::size_t frame = 0; frame < plane.size(); ++frame)
            plane[frame] = period[frame % period.size()];
    }

    /** @brief Absolute sample error limits, measured over one plane or an entire interleaved buffer. */
    struct Tolerance final {
        double peak;
        double rms;
    };

    inline constexpr Tolerance Exact{0.0, 0.0};

    /** @brief Measured absolute errors and worst sample offset for failure diagnostics. */
    struct Error final {
        double peak{};
        double rms{};
        std::size_t worst{};
    };

    /** @brief Reject incomplete or non-finite evidence instead of truncating or silently skipping samples. */
    inline std::optional<Error> Measure(const std::span<const float> actual, const std::span<const float> expected) {
        if (actual.empty() || actual.size() != expected.size())
            return std::nullopt;
        Error error;
        double energy{};
        for (std::size_t index = 0; index < actual.size(); ++index) {
            const double delta = std::abs(static_cast<double>(actual[index]) - expected[index]);
            if (!std::isfinite(delta))
                return std::nullopt;
            if (delta > error.peak) {
                error.peak = delta;
                error.worst = index;
            }
            energy += delta * delta;
        }
        error.rms = std::sqrt(energy / static_cast<double>(actual.size()));
        return error;
    }

    /** @brief Require both error bounds, reporting the worst sample offset and measured levels. */
    inline void RequireSamples(const std::span<const float> actual, const std::span<const float> expected, const Tolerance limits) {
        CAPTURE(actual.size(), expected.size());
        const auto error = Measure(actual, expected);
        REQUIRE(error.has_value());
        CAPTURE(error->worst, error->peak, error->rms);
        REQUIRE(error->peak <= limits.peak);
        REQUIRE(error->rms <= limits.rms);
    }
}  // namespace Horo::Tests::AudioReference
