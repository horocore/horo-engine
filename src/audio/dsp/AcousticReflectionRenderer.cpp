#include "Horo/Audio/AcousticReflectionRenderer.h"

#include "DisjointAudioDSPStorage.h"
#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace Horo::Audio {
    namespace {
        /** @brief Require a known processing profile, even for an entirely silent path set. */
        bool Valid(const AcousticReflectionProfile &profile) noexcept {
            using enum AcousticReflectionQuality;
            const auto unit = [](const float value) {
                return value >= 0.0F && value <= 1.0F;
            };
            return profile.sampleRate >= MinimumAudioSampleRate && profile.sampleRate <= MaximumAudioSampleRate &&
                   profile.maximumFrames != 0 && profile.maximumFrames <= MaximumAudioCallbackFrames &&
                   (profile.quality == Broadband || profile.quality == ThreeBand) && profile.earlySeconds >= 0.0F &&
                   profile.earlySeconds <= MaximumAudioAcousticPathDelaySeconds && unit(profile.earlyGain) && unit(profile.lateGain) &&
                   unit(profile.lateDirectionality);
        }

        /** @brief Preserve headroom while isolating invalid samples and emitting positive-zero silence. */
        float Canonical(const double sample, std::uint32_t &sanitized) noexcept {
            if (!std::isfinite(sample) || std::abs(sample) > std::numeric_limits<float>::max()) {
                ++sanitized;
                return 0.0F;
            }
            return std::abs(sample) < std::numeric_limits<float>::min() ? 0.0F : static_cast<float>(sample);
        }
    }  // namespace

    /** @copydoc AcousticReflectionRenderer::Create */
    Result<AcousticReflectionRenderer> AcousticReflectionRenderer::Create(const AudioAcousticPathSet &paths,
                                                                          const AcousticReflectionProfile &profile) {
        using Output = Result<AcousticReflectionRenderer>;
        if (!Valid(profile) || !ValidateAudioAcousticPathSet(paths))
            return Output::Failure(MakeError(AudioErrors::DspContractInvalid));
        AcousticReflectionRenderer renderer(paths, profile);
        const auto &cost = renderer.Cost();
        if (cost.stateBytes > profile.maximumStateBytes || cost.tailFrames > profile.maximumTailFrames ||
            cost.operationsPerFrame > profile.maximumOperationsPerFrame)
            return Output::Failure(MakeError(AudioErrors::DspContractLimitExceeded));
        renderer.m_Ring = std::make_unique_for_overwrite<double[]>(renderer.m_Length * renderer.m_Stride);
        return Output::Success(std::move(renderer));
    }

    /** @copydoc AcousticReflectionRenderer::AcousticReflectionRenderer */
    AcousticReflectionRenderer::AcousticReflectionRenderer(const AudioAcousticPathSet &paths, const AcousticReflectionProfile &profile)
        : m_Input{profile.sampleRate, MakeAudioSpeakerLayout(AudioSpeakerPreset::Mono)},
          m_Output{profile.sampleRate,
                   {AudioLayoutKind::Ambisonic,
                    {AudioAmbisonicChannel{0}, AudioAmbisonicChannel{1}, AudioAmbisonicChannel{2}, AudioAmbisonicChannel{3}},
                    AmbisonicDescriptor{1}}},
          m_Count(paths.count), m_MaximumFrames(profile.maximumFrames), m_Length(1), m_Stride(1) {
        for (std::size_t index = 0; index < m_Count; ++index) {
            const auto &path = paths.paths[index];
            auto &tap = m_Taps[index];
            const double frames = static_cast<double>(path.delaySeconds) * profile.sampleRate;
            tap.delay = static_cast<std::uint32_t>(frames);
            tap.fraction = frames - tap.delay;
            m_Length = std::max(m_Length, 1U + static_cast<std::uint32_t>(std::ceil(frames)));

            const bool early = path.delaySeconds <= profile.earlySeconds;
            if (early)
                ++m_Cost.earlyPaths;
            else
                ++m_Cost.latePaths;
            const double level = early ? profile.earlyGain : profile.lateGain;
            const double directional = early ? level : level * profile.lateDirectionality;
            tap.field = {level, -path.direction.x * directional, path.direction.y * directional, -path.direction.z * directional};
            const auto [low, middle, high] = path.gains;
            if (profile.quality == AcousticReflectionQuality::ThreeBand) {
                // low*LP1 + mid*(LP2-LP1) + high*(dry-LP2) reconstructs flat paths exactly.
                tap.weights = {high, static_cast<double>(low) - middle, static_cast<double>(middle) - high};
                if (low != middle || middle != high)
                    m_Stride = 3;
            } else {
                tap.weights[0] = middle;
            }
        }

        m_Cost.tailFrames = m_Length - 1;
        if (m_Stride == 3) {
            const double scale = 2.0 * std::numbers::pi / profile.sampleRate;
            constexpr double LowerHz = 250.0;
            const double upperHz = std::min(4'000.0, 0.45 * profile.sampleRate);
            m_Poles = {std::exp(-scale * LowerHz), std::exp(-scale * upperHz)};
            // Drain the slowest crossover for sixteen time constants before discarding the history.
            m_Cost.tailFrames += static_cast<std::uint32_t>(std::ceil(16.0 / (scale * LowerHz)));
        }
        const auto channels = m_Input.layout.orderedChannels.capacity() + m_Output.layout.orderedChannels.capacity();
        m_Cost.stateBytes = sizeof(*this) + channels * sizeof(AudioChannelRole) + m_Length * m_Stride * sizeof(double);
        m_Cost.operationsPerFrame = 128U + static_cast<std::uint32_t>(m_Count) * (m_Stride == 3 ? 64U : 32U);
    }

    /** @copydoc AcousticReflectionRenderer::Reset */
    void AcousticReflectionRenderer::Reset() noexcept {
        m_Filter = {};
        m_Cursor = 0;
        m_Age = 0;
        m_Remaining = 0;
    }

    /** @copydoc AcousticReflectionRenderer::Store */
    void AcousticReflectionRenderer::Store(const double sample) noexcept {
        auto *slot = m_Ring.get() + m_Cursor * m_Stride;
        slot[0] = sample;
        if (m_Stride == 1)
            return;
        for (std::size_t band = 0; band < m_Filter.size(); ++band) {
            const double filtered = sample * (1.0 - m_Poles[band]) + m_Filter[band] * m_Poles[band];
            // Preserve normal double history below the binary32 output floor so quiet arrivals can accumulate.
            m_Filter[band] = std::abs(filtered) < std::numeric_limits<double>::min() ? 0.0 : filtered;
            slot[band + 1] = m_Filter[band];
        }
    }

    /** @copydoc AcousticReflectionRenderer::Read */
    double AcousticReflectionRenderer::Read(const Tap &tap, const std::uint32_t delay) const noexcept {
        if (delay > m_Age)
            return 0.0;
        const auto index = m_Cursor >= delay ? m_Cursor - delay : m_Cursor + m_Length - delay;
        const auto *slot = m_Ring.get() + index * m_Stride;
        double pressure = slot[0] * tap.weights[0];
        if (m_Stride == 3)
            pressure += slot[1] * tap.weights[1] + slot[2] * tap.weights[2];
        return pressure;
    }

    /** @copydoc AcousticReflectionRenderer::Render */
    AcousticReflectionRenderer::Field AcousticReflectionRenderer::Render(const double sample) noexcept {
        Field result{};
        if (sample == 0.0 && m_Remaining == 0)
            return result;
        Store(sample);
        for (std::size_t index = 0; index < m_Count; ++index) {
            const auto &tap = m_Taps[index];
            double pressure = Read(tap, tap.delay);
            if (tap.fraction != 0.0)
                pressure = std::lerp(pressure, Read(tap, tap.delay + 1), tap.fraction);
            for (std::size_t channel = 0; channel < result.size(); ++channel)
                result[channel] += pressure * tap.field[channel];
        }
        if (++m_Cursor == m_Length)
            m_Cursor = 0;
        m_Age = std::min(m_Age + 1, m_Length - 1);
        if (sample != 0.0)
            m_Remaining = m_Cost.tailFrames;
        else if (--m_Remaining == 0)
            Reset();
        return result;
    }

    /** @copydoc AcousticReflectionRenderer::Process */
    AcousticReflectionResult AcousticReflectionRenderer::Process(const AudioPlanarBlockView &input, AudioPlanarBlockView &output) noexcept {
        if (!m_Ring || !ValidateAudioPlanarBlock(input, m_Input) || !ValidateAudioPlanarBlock(output, m_Output) || !input.validFrames ||
            input.validFrames > m_MaximumFrames || input.validFrames > output.capacityFrames ||
            DspDetail::Overlaps(output, input.planes.front(), input.capacityFrames * sizeof(AudioSample)))
            return {};
        AcousticReflectionResult result{.accepted = true, .processedFrames = input.validFrames};
        for (std::uint32_t frame = 0; frame < input.validFrames; ++frame) {
            const auto field = Render(Canonical(input.planes.front()[frame], result.sanitizedSamples));
            for (std::size_t channel = 0; channel < field.size(); ++channel)
                output.planes[channel][frame] = Canonical(field[channel], result.sanitizedSamples);
        }
        output.validFrames = input.validFrames;
        result.remainingTailFrames = m_Remaining;
        return result;
    }
}  // namespace Horo::Audio
