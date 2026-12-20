#include "Horo/Audio/AdvancedAudioDSPNode.h"

#include "DisjointAudioDSPStorage.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <new>
#include <numbers>

namespace Horo::Audio {
    namespace {
        constexpr std::size_t PhaserStages = 4;

        /** @brief Validate a fraction, rejecting NaN and infinity. */
        bool Fraction(const double value) noexcept {
            return value >= 0.0 && value <= 1.0;
        }

        /** @brief Convert an admitted break frequency to a first-order all-pass coefficient. */
        double AllPass(const double hz, const std::uint32_t rate) noexcept {
            const double tangent = std::tan(std::numbers::pi * hz / rate);
            return (tangent - 1.0) / (tangent + 1.0);
        }

        /** @brief Convert a finite, admitted time constant to a one-pole history factor. */
        double Pole(const float milliseconds, const std::uint32_t rate) noexcept {
            return milliseconds == 0.0F ? 0.0 : std::exp(-1000.0 / (static_cast<double>(milliseconds) * rate));
        }

        /** @brief Count whole steps to nominal -120 dB, including the first delayed copy. */
        double DecaySteps(const double factor) noexcept {
            return factor == 0.0 ? 1.0 : std::ceil(std::log(1e-6) / std::log(factor));
        }

        /** @brief Keep subnormal signal values and negative zero out of retained history. */
        double Canonical(const double sample) noexcept {
            return std::abs(sample) < std::numeric_limits<float>::min() ? 0.0 : sample;
        }

        /** @brief Find the linked peak and detect sample faults before advancing any channel. */
        bool Measure(const AudioPlanarBlockView &input, const std::uint32_t frame, double &peak) noexcept {
            for (const auto *plane : input.planes) {
                if (!std::isfinite(plane[frame]))
                    return false;
                peak = std::max(peak, std::abs(Canonical(plane[frame])));
            }
            return true;
        }
    }  // namespace

    /** @copydoc AdvancedAudioDSPNode::AdvancedAudioDSPNode */
    AdvancedAudioDSPNode::AdvancedAudioDSPNode(AudioProcessingFormat format, const AdvancedAudioDSPSettings settings,
                                               const std::uint32_t maximumFrames) {
        m_Descriptor.maximumFrames = maximumFrames;
        m_Descriptor.inputs.push_back({.format = format, .maximumFrames = maximumFrames});
        m_Descriptor.outputs = m_Descriptor.inputs;
        const auto configure = [this](const auto effect) {
            return Configure(effect);
        };
        if (!ValidateAudioProcessingFormat(format) || !std::visit(configure, settings))
            m_Descriptor.outputs.front().format = {};
        else if (m_Descriptor.tailFrames)
            m_Descriptor.memory.stateBytes += format.layout.orderedChannels.size() * sizeof(ChannelTail);
    }

    /** @copydoc AdvancedAudioDSPNode::Configure(ParametricEQSettings) */
    bool AdvancedAudioDSPNode::Configure(const ParametricEQSettings settings) noexcept {
        const auto &format = m_Descriptor.inputs.front().format;
        if (!(settings.frequencyHz >= 20.0F && settings.frequencyHz <= 0.45 * format.sampleRate && settings.q >= 0.1F &&
              settings.q <= 16.0F && settings.gainDb >= -24.0F && settings.gainDb <= 24.0F))
            return false;
        // RBJ peaking EQ with normalized a0 and equal b1 and a1.
        const double omega = 2.0 * std::numbers::pi * settings.frequencyHz / format.sampleRate;
        const double amplitude = std::pow(10.0, settings.gainDb / 40.0);
        const double alpha = std::sin(omega) / (2.0 * settings.q);
        const double a0 = 1.0 + alpha / amplitude;
        const Biquad eq{(1.0 + alpha * amplitude) / a0, -2.0 * std::cos(omega) / a0, (1.0 - alpha * amplitude) / a0,
                        (1.0 - alpha / amplitude) / a0};
        const double discriminant = eq.b1 * eq.b1 - 4.0 * eq.a2;
        const double radius = discriminant < 0.0 ? std::sqrt(eq.a2) : (std::abs(eq.b1) + std::sqrt(discriminant)) * 0.5;
        if (!(radius < 1.0))
            return false;
        const double frames = settings.gainDb == 0.0F ? 0.0 : DecaySteps(radius);
        if (frames > MaximumAudioDSPTailFrames)
            return false;
        m_Descriptor.tailFrames = static_cast<std::uint32_t>(frames);
        m_Descriptor.memory.stateBytes = format.layout.orderedChannels.size() * 2 * sizeof(double);
        // At unity gain, fused multiply-add can leave a residual in the cancelling feedback terms.
        m_Effect = settings.gainDb == 0.0F ? Biquad{.b0 = 1.0} : eq;
        return true;
    }

    /** @copydoc AdvancedAudioDSPNode::Configure(ExpanderSettings) */
    bool AdvancedAudioDSPNode::Configure(const ExpanderSettings settings) noexcept {
        if (!(settings.thresholdDb >= -120.0F && settings.thresholdDb <= 0.0F && settings.ratio >= 1.0F && settings.ratio <= 20.0F &&
              settings.attackMs >= 0.0F && settings.attackMs <= 60'000.0F && settings.releaseMs >= 0.0F && settings.releaseMs <= 60'000.0F))
            return false;
        const auto rate = m_Descriptor.inputs.front().format.sampleRate;
        m_Effect = Expander{std::pow(10.0, settings.thresholdDb / 20.0), settings.ratio - 1.0, Pole(settings.attackMs, rate),
                            Pole(settings.releaseMs, rate), settings.hardGate};
        m_Descriptor.memory.stateBytes = sizeof(double);
        return true;
    }

    /** @copydoc AdvancedAudioDSPNode::Configure(FeedbackDelaySettings) */
    bool AdvancedAudioDSPNode::Configure(const FeedbackDelaySettings settings) noexcept {
        const auto &format = m_Descriptor.inputs.front().format;
        if (settings.delayFrames == 0 || settings.delayFrames > 2 * format.sampleRate)
            return false;
        return ConfigureDelay({.center = static_cast<double>(settings.delayFrames), .feedback = settings.feedback, .mix = settings.mix});
    }

    /** @copydoc AdvancedAudioDSPNode::Configure(DistortionSettings) */
    bool AdvancedAudioDSPNode::Configure(const DistortionSettings settings) noexcept {
        if (!(settings.driveDb >= 0.0F && settings.driveDb <= 36.0F && Fraction(settings.mix)))
            return false;
        m_Effect = Distortion{std::pow(10.0, settings.driveDb / 20.0), settings.mix};
        return true;
    }

    /** @copydoc AdvancedAudioDSPNode::Configure(ModulatedDelaySettings) */
    bool AdvancedAudioDSPNode::Configure(const ModulatedDelaySettings settings) noexcept {
        const bool chorus = settings.kind == ModulatedDelayKind::Chorus;
        if ((!chorus && settings.kind != ModulatedDelayKind::Flanger) ||
            !(settings.rateHz >= 0.05F && settings.rateHz <= 10.0F && Fraction(settings.depth)))
            return false;
        const double rate = m_Descriptor.inputs.front().format.sampleRate;
        m_PhaseStep = settings.rateHz / rate;
        return ConfigureDelay({.center = (chorus ? 18.0 : 2.0) * rate / 1'000.0,
                               .excursion = (chorus ? 8.0 : 1.75) * rate / 1'000.0 * settings.depth,
                               .feedback = settings.feedback,
                               .mix = settings.mix,
                               .dual = chorus});
    }

    /** @copydoc AdvancedAudioDSPNode::ConfigureDelay */
    bool AdvancedAudioDSPNode::ConfigureDelay(Delay delay) noexcept {
        if (!(std::abs(delay.feedback) <= 0.95 && Fraction(delay.mix)))
            return false;
        delay.length = static_cast<std::uint32_t>(std::ceil(delay.center + delay.excursion));
        delay.firstTap = delay.center;
        delay.secondTap = delay.center;
        const double frames = delay.mix == 0.0 ? 0.0 : delay.length * DecaySteps(std::abs(delay.feedback));
        if (frames > MaximumAudioDSPTailFrames)
            return false;
        m_Descriptor.tailFrames = static_cast<std::uint32_t>(frames);
        const auto channels = m_Descriptor.inputs.front().format.layout.orderedChannels.size();
        m_Descriptor.memory.stateBytes = channels * delay.length * sizeof(double);
        m_Effect = delay;
        return true;
    }

    /** @copydoc AdvancedAudioDSPNode::Configure(PhaserSettings) */
    bool AdvancedAudioDSPNode::Configure(const PhaserSettings settings) noexcept {
        const auto &format = m_Descriptor.inputs.front().format;
        if (!(settings.minimumHz >= 20.0F && settings.maximumHz >= settings.minimumHz && settings.maximumHz <= 0.45 * format.sampleRate &&
              settings.rateHz >= 0.05F && settings.rateHz <= 10.0F && Fraction(settings.mix)))
            return false;
        const double lower = AllPass(settings.minimumHz, format.sampleRate);
        const double upper = AllPass(settings.maximumHz, format.sampleRate);
        const double frames = settings.mix == 0.0F ? 0.0 : PhaserStages * DecaySteps(std::max(std::abs(lower), std::abs(upper)));
        if (frames > MaximumAudioDSPTailFrames)
            return false;
        m_Descriptor.tailFrames = static_cast<std::uint32_t>(frames);
        m_Descriptor.memory.stateBytes = format.layout.orderedChannels.size() * PhaserStages * sizeof(double);
        m_PhaseStep = static_cast<double>(settings.rateHz) / format.sampleRate;
        m_Effect = Phaser{lower, upper, settings.mix};
        return true;
    }

    /** @copydoc AdvancedAudioDSPNode::Descriptor */
    const AudioDSPNodeDescriptor &AdvancedAudioDSPNode::Descriptor() const noexcept {
        return m_Descriptor;
    }

    /** @copydoc AdvancedAudioDSPNode::MaximumOperationsPerFrame */
    std::uint64_t AdvancedAudioDSPNode::MaximumOperationsPerFrame() const noexcept {
        const auto channels = m_Descriptor.inputs.front().format.layout.orderedChannels.size();
        // Cover single-frame plane checks, the linked detector and the most expensive channel path.
        const auto tailWork = m_Descriptor.tailFrames ? 16 * channels : 0;
        return 256 + 8 * channels * channels + 128 * channels + tailWork;
    }

    /** @copydoc AdvancedAudioDSPNode::Prepare */
    Result<void> AdvancedAudioDSPNode::Prepare(const AudioDSPPrepareContext &context) {
        if (const auto valid = ValidateAudioDSPPreparation(m_Descriptor, context); valid.HasError())
            return valid;
        const auto tails = m_Descriptor.tailFrames ? m_Descriptor.inputs.front().format.layout.orderedChannels.size() : 0;
        const auto historyBytes = m_Descriptor.memory.stateBytes - tails * sizeof(ChannelTail);
        auto *base = context.stateStorage.data();
        m_Storage = historyBytes ? ::new (base) double[historyBytes / sizeof(double)] : nullptr;
        if (tails)
            m_Tails = {::new (base + historyBytes) ChannelTail[tails], tails};
        m_MaximumFrames = context.maximumFrames;
        Reset();
        return Result<void>::Success();
    }

    /** @copydoc AdvancedAudioDSPNode::Reset */
    void AdvancedAudioDSPNode::Reset() noexcept {
        m_Phase = 0.0;
        m_Cursor = 0;
        if (m_Storage && std::holds_alternative<Expander>(m_Effect))
            m_Storage[0] = 1.0;
        for (std::size_t channel = 0; channel < m_Tails.size(); ++channel)
            ClearHistory(channel);
    }

    /** @copydoc AdvancedAudioDSPNode::ClearHistory */
    void AdvancedAudioDSPNode::ClearHistory(const std::size_t channel) noexcept {
        m_Tails[channel] = {};
        if (std::holds_alternative<Delay>(m_Effect))
            return;
        const auto count = std::holds_alternative<Biquad>(m_Effect) ? 2U : PhaserStages;
        std::fill_n(m_Storage + channel * count, count, 0.0);
    }

    /** @copydoc AdvancedAudioDSPNode::Modulate */
    void AdvancedAudioDSPNode::Modulate() noexcept {
        if (m_PhaseStep == 0.0)
            return;
        const double wave = std::sin(2.0 * std::numbers::pi * m_Phase);
        if (auto *delay = std::get_if<Delay>(&m_Effect)) {
            delay->firstTap = delay->center + delay->excursion * wave;
            delay->secondTap = delay->center - delay->excursion * wave;
        } else if (auto *phaser = std::get_if<Phaser>(&m_Effect)) {
            phaser->coefficient = std::lerp(phaser->lower, phaser->upper, 0.5 * (wave + 1.0));
        }
        m_Phase += m_PhaseStep;
        if (m_Phase >= 1.0)
            m_Phase -= 1.0;
    }

    /** @copydoc AdvancedAudioDSPNode::UpdateGain */
    void AdvancedAudioDSPNode::UpdateGain(const double peak) noexcept {
        const auto *expander = std::get_if<Expander>(&m_Effect);
        if (!expander)
            return;
        double target = 1.0;
        if (peak < expander->threshold) {
            if (expander->gate)
                target = 0.0;
            else if (expander->slope > 0.0)
                target = std::pow(peak / expander->threshold, expander->slope);
        }
        double &gain = m_Storage[0];
        gain = Canonical(std::lerp(target, gain, target > gain ? expander->attack : expander->release));
    }

    /** @copydoc AdvancedAudioDSPNode::ReadTap */
    double AdvancedAudioDSPNode::ReadTap(const double *ring, const std::uint32_t length, const std::uint32_t written,
                                         const double frames) const noexcept {
        const auto read = [&](const std::uint32_t offset) {
            if (offset > written)
                return 0.0;
            return ring[m_Cursor >= offset ? m_Cursor - offset : m_Cursor + length - offset];
        };
        // Cap endpoint rounding before selecting the adjacent ring slot.
        const double bounded = std::clamp(frames, 1.0, static_cast<double>(length));
        const auto first = static_cast<std::uint32_t>(bounded);
        const double fraction = bounded - first;
        return fraction == 0.0 ? read(first) : std::lerp(read(first), read(first + 1), fraction);
    }

    /** @copydoc AdvancedAudioDSPNode::Apply */
    double AdvancedAudioDSPNode::Apply(const double sample, const std::size_t channel) noexcept {
        if (std::holds_alternative<Expander>(m_Effect))
            return sample * m_Storage[0];
        if (const auto *distortion = std::get_if<Distortion>(&m_Effect)) {
            const double driven = sample * distortion->drive;
            return std::lerp(sample, driven / (1.0 + std::abs(driven)), distortion->mix);
        }
        // A zero-gain EQ or zero wet mix has no history to process.
        if (m_Tails.empty())
            return sample;
        if (const auto *eq = std::get_if<Biquad>(&m_Effect)) {
            auto *history = m_Storage + channel * 2;
            const double result = eq->b0 * sample + history[0];
            history[0] = Canonical(eq->b1 * (sample - result) + history[1]);
            history[1] = Canonical(eq->b2 * sample - eq->a2 * result);
            return result;
        }
        if (const auto *delay = std::get_if<Delay>(&m_Effect)) {
            auto &written = m_Tails[channel].written;
            auto *ring = m_Storage + channel * delay->length;
            double echo = ReadTap(ring, delay->length, written, delay->firstTap);
            if (delay->dual)
                echo = 0.5 * (echo + ReadTap(ring, delay->length, written, delay->secondTap));
            written = std::min(written + 1, delay->length);
            ring[m_Cursor] = Canonical(sample + delay->feedback * echo);
            return std::lerp(sample, echo, delay->mix);
        }
        if (const auto *phaser = std::get_if<Phaser>(&m_Effect)) {
            auto *history = m_Storage + channel * PhaserStages;
            double wet = sample;
            for (std::size_t stage = 0; stage < PhaserStages; ++stage) {
                const double result = phaser->coefficient * wet + history[stage];
                history[stage] = Canonical(wet - phaser->coefficient * result);
                wet = result;
            }
            return std::lerp(sample, wet, phaser->mix);
        }
        return sample;
    }

    /** @copydoc AdvancedAudioDSPNode::Advance */
    void AdvancedAudioDSPNode::Advance(const std::size_t channel, const bool excited) noexcept {
        if (m_Tails.empty())
            return;
        auto &remaining = m_Tails[channel].remaining;
        if (excited)
            remaining = m_Descriptor.tailFrames;
        else if (remaining > 0 && --remaining == 0)
            ClearHistory(channel);
    }

    /** @copydoc AdvancedAudioDSPNode::Process */
    AudioDSPProcessResult AdvancedAudioDSPNode::Process(const AudioDSPProcessContext &context) noexcept {
        using enum AudioDSPProcessStatus;
        if (m_MaximumFrames == 0 || context.frames > m_MaximumFrames ||
            (m_Storage && context.stateStorage.data() != static_cast<void *>(m_Storage)) ||
            !ValidateAudioDSPProcess(m_Descriptor, context) || DspDetail::Aliased(context, m_Descriptor.memory.stateBytes))
            return {.fault = AudioDSPFault::InvalidInput};

        const auto &input = context.inputs.front().block;
        auto &output = context.outputs.front().block;
        output.validFrames = context.frames;
        const auto fault = [&](const AudioDSPFault code) {
            for (auto *plane : output.planes)
                std::fill_n(plane, context.frames, 0.0F);
            Reset();
            return AudioDSPProcessResult{Fault, code};
        };
        const bool active = context.bypass == AudioDSPBypassMode::Process;
        const auto *delay = active ? std::get_if<Delay>(&m_Effect) : nullptr;
        for (std::uint32_t frame = 0; frame < context.frames; ++frame) {
            double peak{};
            if (!Measure(input, frame, peak))
                return fault(AudioDSPFault::InvalidInput);
            if (active) {
                Modulate();
                UpdateGain(peak);
            }
            for (std::size_t channel = 0; channel < input.planes.size(); ++channel) {
                const double dry = Canonical(input.planes[channel][frame]);
                double result = context.bypass == AudioDSPBypassMode::Silence ? 0.0 : dry;
                if (active) {
                    result = Apply(dry, channel);
                    Advance(channel, dry != 0.0);
                }
                if (!std::isfinite(result) || std::abs(result) > std::numeric_limits<float>::max())
                    return fault(AudioDSPFault::NonFiniteOutput);
                output.planes[channel][frame] = static_cast<float>(Canonical(result));
            }
            if (delay && ++m_Cursor == delay->length)
                m_Cursor = 0;
        }
        std::uint32_t remaining{};
        for (const auto &tail : m_Tails)
            remaining = std::max(remaining, tail.remaining);
        return {active ? Processed : Bypassed, AudioDSPFault::None, context.frames, remaining};
    }
}  // namespace Horo::Audio
