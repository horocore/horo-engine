#include "Horo/Audio/GeneratorKernels.h"

#include <bit>
#include <cmath>
#include <limits>
#include <numbers>

namespace Horo::Audio {
    namespace {
        /** @brief Flush signed zero and tiny signals at the canonical binary32 boundary. */
        float Canonical(const double sample) noexcept {
            return std::abs(sample) < std::numeric_limits<float>::min() ? 0.0F : static_cast<float>(sample);
        }
    }  // namespace

    /** @copydoc GeneratorOscillator::Reset */
    void GeneratorOscillator::Reset(const double phase) noexcept {
        if (phase >= 0.0 && phase < 1.0) {
            m_Phase = phase;
            m_PhaseError = 0.0;
        }
    }

    /** @copydoc GeneratorOscillator::Next */
    float GeneratorOscillator::Next(const GeneratorWaveform waveform, const double cyclesPerFrame) noexcept {
        if (!(cyclesPerFrame >= 0.0 && cyclesPerFrame <= 0.5))
            return 0.0F;
        double sample{};
        switch (waveform) {
            case GeneratorWaveform::Sine:
                sample = std::sin(2.0 * std::numbers::pi * m_Phase);
                break;
            case GeneratorWaveform::Triangle:
                sample = 1.0 - 4.0 * std::abs(m_Phase - 0.5);
                break;
            case GeneratorWaveform::Saw:
                sample = 2.0 * m_Phase - 1.0;
                break;
            case GeneratorWaveform::Square:
                sample = m_Phase < 0.5 ? 1.0 : -1.0;
                break;
            default:
                return 0.0F;
        }
        // Compensate addition roundoff so a square or saw edge does not slip a full sample.
        if (cyclesPerFrame > 0.0) {
            const double increment = cyclesPerFrame - m_PhaseError;
            const double next = m_Phase + increment;
            m_PhaseError = (next - m_Phase) - increment;
            m_Phase = next >= 1.0 ? next - 1.0 : next;
            if (m_Phase == 0.0)
                m_PhaseError = 0.0;
        }
        return Canonical(sample);
    }

    /** @copydoc GeneratorNoise::Reset */
    void GeneratorNoise::Reset(const std::uint64_t seed, const std::uint64_t streamId) noexcept {
        // The odd LCG increment uses 63 identity bits. Include the high bit in the initial state too.
        m_Increment = (streamId << 1) | 1;
        m_State = seed ^ std::rotl(streamId, 32);
    }

    /** @copydoc GeneratorNoise::Next */
    float GeneratorNoise::Next() noexcept {
        if (m_Increment == 0)
            return 0.0F;
        m_State = m_State * UINT64_C(6364136223846793005) + m_Increment;
        const auto word = ((m_State >> ((m_State >> 59) + 5)) ^ m_State) * UINT64_C(12605985483714917081);
        const auto bits = ((word >> 43) ^ word) >> 40;
        return static_cast<float>(bits) * 0x1p-23F - 1.0F;
    }

    /** @copydoc GeneratorEnvelope::Reset */
    void GeneratorEnvelope::Reset() noexcept {
        m_Level = 0.0;
        Begin(Stage::Idle);
    }

    /** @copydoc GeneratorEnvelope::Begin */
    void GeneratorEnvelope::Begin(const Stage next) noexcept {
        m_Stage = next;
        m_Elapsed = 0;
    }

    /** @copydoc GeneratorEnvelope::Advance */
    float GeneratorEnvelope::Advance(const double target, const std::uint32_t duration, const Stage next) noexcept {
        if (m_Elapsed >= duration - 1) {
            m_Level = target;
            Begin(next);
        } else {
            m_Level += (target - m_Level) / (duration - m_Elapsed);
            ++m_Elapsed;
        }
        return Canonical(m_Level);
    }

    /** @copydoc GeneratorEnvelope::Next */
    float GeneratorEnvelope::Next(const GeneratorADSR &shape, const bool gate) noexcept {
        using enum Stage;
        if (!(shape.sustain >= 0.0F && shape.sustain <= 1.0F))
            return 0.0F;
        if (gate && (m_Stage == Idle || m_Stage == Release))
            Begin(Attack);
        else if (!gate && m_Stage != Idle && m_Stage != Release)
            Begin(Release);

        if (m_Stage == Attack) {
            if (shape.attackFrames > 0)
                return Advance(1.0, shape.attackFrames, Decay);
            m_Level = 1.0;
            Begin(Decay);
        }
        if (m_Stage == Decay) {
            if (shape.decayFrames > 0)
                return Advance(shape.sustain, shape.decayFrames, Sustain);
            Begin(Sustain);
        }
        if (m_Stage == Sustain) {
            m_Level = Canonical(shape.sustain);
            return static_cast<float>(m_Level);
        }
        if (m_Stage == Release) {
            if (shape.releaseFrames > 0)
                return Advance(0.0, shape.releaseFrames, Idle);
            Reset();
        }
        return 0.0F;
    }

    /** @copydoc GeneratorSampler::Reset */
    void GeneratorSampler::Reset() noexcept {
        m_Cursor = 0;
        m_Finished = false;
    }

    /** @copydoc GeneratorSampler::Next */
    float GeneratorSampler::Next(const std::span<const float> monoPCM, const bool loop) noexcept {
        if (m_Finished || m_Cursor >= monoPCM.size()) {
            m_Finished = true;
            return 0.0F;
        }
        const float sample = monoPCM[m_Cursor++];
        if (m_Cursor == monoPCM.size()) {
            m_Finished = !loop;
            m_Cursor = 0;
        }
        return std::isfinite(sample) ? Canonical(sample) : 0.0F;
    }
}  // namespace Horo::Audio
