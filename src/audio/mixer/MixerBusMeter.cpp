#include "MixerPlanState.h"

#include <algorithm>
#include <cmath>

namespace Horo::Audio::MixerDetail {
    namespace {
        constexpr std::size_t WindowFrames = 4'800;

        /** @brief Transposed direct form II with a floor below the smallest binary32 signal. */
        double Filter(const double sample, std::array<double, 2> &state, const std::array<double, 5> &coefficients) noexcept {
            const auto [b0, b1, b2, a1, a2] = coefficients;
            const double value = b0 * sample + state[0];
            state[0] = b1 * sample - a1 * value + state[1];
            state[1] = b2 * sample - a2 * value;
            for (double &delay : state)
                if (std::abs(delay) < 1e-60)
                    delay = 0.0;
            return value;
        }

        /** @brief ITU-R BS.1770 Annex 1 K-weighting at exactly 48 kHz. */
        double Weighted(const double sample, BusMeter::Channel &channel) noexcept {
            const double shelf =
                Filter(sample, channel.shelf, {1.53512485958697, -2.69169618940638, 1.19839281085285, -1.69065929318241, 0.73248077421585});
            return Filter(shelf, channel.highPass, {1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621});
        }

        /** @brief Annex 2 four-phase peak estimate. The two remaining phases mirror the first two. */
        double Interpolate(const double sample, std::array<double, 12> &history) noexcept {
            constexpr std::array<std::array<double, 12>, 2> phases{{
                {0.001708984375, -0.010986328125, 0.0196533203125, -0.033203125, 0.0594482421875, -0.1373291015625, 0.97216796875,
                 0.1748046875, -0.067626953125, 0.0361328125, -0.0196533203125, 0.009765625},
                {-0.0291748046875, 0.029296875, -0.0517578125, 0.089111328125, -0.16650390625, 0.465087890625, 0.77978515625,
                 -0.2003173828125, 0.1015625, -0.0582275390625, 0.0330810546875, -0.0189208984375},
            }};
            std::move(history.begin() + 1, history.end(), history.begin());
            history.back() = sample;
            double peak = std::abs(sample);
            for (const auto &phase : phases) {
                double forward{}, reverse{};
                for (std::size_t i = 0; i < phase.size(); ++i) {
                    forward += history[i] * phase[i];
                    reverse += history[i] * phase[phase.size() - i - 1];
                }
                peak = std::max({peak, std::abs(forward), std::abs(reverse)});
            }
            return peak;
        }

        /** @brief Sum only complete windows, avoiding drift from a long-lived subtractive accumulator. */
        std::optional<double> Loudness(const BusMeter &meter, const std::size_t windows) noexcept {
            const auto complete = meter.frames / WindowFrames;
            if (complete < windows || complete - meter.lastSignalWindow >= windows)
                return std::nullopt;
            double energy{};
            for (std::size_t i = 0; i < windows; ++i)
                energy += meter.energies[(complete - i - 1) % meter.energies.size()];
            if (energy == 0.0)
                return std::nullopt;
            return -0.691 + 10.0 * std::log10(energy / static_cast<double>(windows * WindowFrames));
        }
    }  // namespace

    /** @copydoc MeasureBus */
    void MeasureBus(MixerRenderPlan::State &state, const std::uint32_t frames) noexcept {
        auto &meter = *state.meter;
        const auto &tap = *state.profile.meter;
        const auto &bus = state.processing[state.meteredBus];
        const auto &planes = tap.position == MixerSendTap::PostFader ? bus.post : bus.pre;
        const auto channels = bus.format.layout.orderedChannels.size();
        for (std::uint32_t frame = 0; frame < frames; ++frame) {
            for (std::size_t i = 0; i < channels; ++i) {
                const double sample = planes[i][frame];
                meter.peak = std::max(meter.peak, std::abs(sample));
                meter.truePeak = std::max(meter.truePeak, Interpolate(sample, meter.channels[i].history));
                meter.sumSquares += sample * sample;
                const double filtered = Weighted(sample, meter.channels[i]);
                meter.weighted += filtered * filtered;
            }
            if (++meter.frames % WindowFrames != 0)
                continue;
            // K-weighting can ring into a silent window. Keep filter history for mixed windows.
            if (meter.peak != 0.0)
                meter.lastSignalWindow = meter.frames / WindowFrames;
            meter.energies[(meter.frames / WindowFrames - 1) % meter.energies.size()] = meter.weighted;
            meter.completed = MixerMeterReading{tap,
                                                meter.frames,
                                                meter.peak,
                                                std::sqrt(meter.sumSquares / static_cast<double>(WindowFrames * channels)),
                                                meter.truePeak,
                                                Loudness(meter, 4),
                                                Loudness(meter, 30)};
            meter.peak = meter.truePeak = meter.sumSquares = meter.weighted = 0.0;
        }
    }
}  // namespace Horo::Audio::MixerDetail
