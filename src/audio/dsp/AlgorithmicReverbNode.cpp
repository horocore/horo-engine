#include "Horo/Audio/AlgorithmicReverbNode.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <new>
#include <numbers>

namespace Horo::Audio {
    namespace {
        constexpr std::uint32_t MaximumDecaySeconds = 8;
        constexpr std::array<std::uint32_t, 4> DelayTenthsOfMillisecond{113, 179, 233, 311};

        /** @brief Require disjoint host state, read-only input and writable output capacities. */
        bool Aliased(const AudioDSPProcessContext &context, const std::size_t stateBytes) noexcept {
            const auto &input = context.inputs.front().block;
            const auto &output = context.outputs.front().block;
            const auto overlaps = [](const AudioPlanarBlockView &block, const void *base, const std::size_t size) {
                const auto begin = reinterpret_cast<std::uintptr_t>(base);
                for (const auto *plane : block.planes) {
                    const auto address = reinterpret_cast<std::uintptr_t>(plane);
                    if (address < begin + size && begin < address + block.capacityFrames * sizeof(AudioSample))
                        return true;
                }
                return false;
            };
            if (overlaps(input, context.stateStorage.data(), stateBytes) || overlaps(output, context.stateStorage.data(), stateBytes))
                return true;
            for (const auto *plane : input.planes)
                if (overlaps(output, plane, input.capacityFrames * sizeof(AudioSample)))
                    return true;
            return false;
        }

        /** @brief Interpolate an explicit segment in double precision before the current frame. */
        double Parameter(const AudioDSPParameterValue &value, const std::uint32_t frame) noexcept {
            if (frame + 1 >= value.rampFrames)
                return value.target;
            return std::lerp(static_cast<double>(value.value), static_cast<double>(value.target),
                             static_cast<double>(frame + 1) / value.rampFrames);
        }

        /** @brief Flush values below the normal binary32 signal range, including signed zero. */
        double Canonical(const double sample) noexcept {
            return std::abs(sample) < std::numeric_limits<float>::min() ? 0.0 : sample;
        }

        /** @brief A normalized Hadamard transform preserves energy before feedback attenuation. */
        void Scatter(std::array<double, 4> &values, const std::size_t count) noexcept {
            const double sum = values[0] + values[1];
            const double difference = values[0] - values[1];
            if (count == 2) {
                values[0] = sum / std::numbers::sqrt2;
                values[1] = difference / std::numbers::sqrt2;
                return;
            }
            const double otherSum = values[2] + values[3];
            const double otherDifference = values[2] - values[3];
            values = {(sum + otherSum) * 0.5, (difference + otherDifference) * 0.5, (sum - otherSum) * 0.5,
                      (difference - otherDifference) * 0.5};
        }
    }  // namespace

    /** @copydoc AlgorithmicReverbNode::AlgorithmicReverbNode */
    AlgorithmicReverbNode::AlgorithmicReverbNode(AudioProcessingFormat format, const MixerReverbEffectParameters settings,
                                                 const ReverbQuality quality, const std::uint32_t maximumFrames) {
        m_Descriptor.inputs.push_back({.format = format, .maximumFrames = maximumFrames});
        m_Descriptor.outputs = m_Descriptor.inputs;
        m_Descriptor.maximumFrames = maximumFrames;
        m_Descriptor.parameters.emplace_back(AudioParameterId::Create(1).Value(), 0.05F, MaximumDecaySeconds, settings.decaySeconds);
        m_Descriptor.parameters.emplace_back(AudioParameterId::Create(2).Value(), 0.0F, 1.0F, settings.damping);
        m_Descriptor.parameters.emplace_back(AudioParameterId::Create(3).Value(), 0.0F, 1.0F, settings.mix);
        if (!ValidateAudioProcessingFormat(format) || (quality != ReverbQuality::Economy && quality != ReverbQuality::Standard)) {
            m_Descriptor.outputs.front().format = {};
            return;
        }
        m_LineCount = quality == ReverbQuality::Economy ? 2 : 4;
        for (std::size_t index = 0; index < m_LineCount; ++index) {
            const auto length = (format.sampleRate * DelayTenthsOfMillisecond[index] + 5'000) / 10'000;
            m_Delays[index] = {.offset = m_ChannelStride, .length = length};
            m_ChannelStride += length + 1; // One damping history value follows each ring.
        }
        m_Descriptor.memory.stateBytes = format.layout.orderedChannels.size() * m_ChannelStride * sizeof(double);
        m_Descriptor.tailFrames = MaximumDecaySeconds * format.sampleRate + m_Delays[m_LineCount - 1].length;
    }

    /** @copydoc AlgorithmicReverbNode::Descriptor */
    const AudioDSPNodeDescriptor &AlgorithmicReverbNode::Descriptor() const noexcept {
        return m_Descriptor;
    }

    /** @copydoc AlgorithmicReverbNode::MaximumOperationsPerFrame */
    std::uint64_t AlgorithmicReverbNode::MaximumOperationsPerFrame() const noexcept {
        const auto channels = m_Descriptor.inputs.front().format.layout.orderedChannels.size();
        // Charge even single-frame blocks for plane-pair validation and automated coefficient updates.
        return 64 + 8 * channels * channels + 64 * m_LineCount + channels * (32 + 32 * m_LineCount);
    }

    /** @copydoc AlgorithmicReverbNode::Prepare */
    Result<void> AlgorithmicReverbNode::Prepare(const AudioDSPPrepareContext &context) {
        if (const auto valid = ValidateAudioDSPPreparation(m_Descriptor, context); valid.HasError())
            return valid;
        m_Storage = ::new (context.stateStorage.data()) double[m_Descriptor.memory.stateBytes / sizeof(double)];
        m_MaximumFrames = context.maximumFrames;
        SetDecay(m_Descriptor.parameters.front().defaultValue);
        Reset();
        return Result<void>::Success();
    }

    /** @copydoc AlgorithmicReverbNode::SetDecay */
    void AlgorithmicReverbNode::SetDecay(const double seconds) noexcept {
        if (m_Decay == seconds)
            return;
        m_Decay = seconds;
        const double duration = seconds * m_Descriptor.inputs.front().format.sampleRate;
        m_Duration = static_cast<std::uint32_t>(std::ceil(duration)) + m_Delays[m_LineCount - 1].length;
        for (std::size_t index = 0; index < m_LineCount; ++index) {
            auto &line = m_Delays[index];
            line.feedback = std::exp(-3.0 * std::numbers::ln10 * line.length / duration);
        }
    }

    /** @copydoc AlgorithmicReverbNode::Reset */
    void AlgorithmicReverbNode::Reset() noexcept {
        m_Remaining = 0;
        m_PrimedFrames = 0;
        for (auto &line : m_Delays)
            line.cursor = 0;
    }

    /** @copydoc AlgorithmicReverbNode::Reverberate */
    double AlgorithmicReverbNode::Reverberate(const std::size_t channel, const double sample, const double damping) noexcept {
        auto *storage = m_Storage + channel * m_ChannelStride;
        std::array<double, 4> reflections{};
        double wet{};
        for (std::size_t index = 0; index < m_LineCount; ++index) {
            const auto &line = m_Delays[index];
            // After reset, every slot must be rewritten before it may contribute.
            if (m_PrimedFrames < line.length)
                continue;
            auto &history = storage[line.offset + line.length];
            const double previous = m_PrimedFrames == line.length ? 0.0 : history;
            const double delayed = storage[line.offset + line.cursor];
            history = Canonical(std::lerp(delayed, previous, damping));
            reflections[index] = history;
            wet += delayed;
        }
        Scatter(reflections, m_LineCount);
        for (std::size_t index = 0; index < m_LineCount; ++index) {
            const auto &line = m_Delays[index];
            storage[line.offset + line.cursor] = Canonical(sample + line.feedback * reflections[index]);
        }
        return wet / static_cast<double>(m_LineCount);
    }

    /** @copydoc AlgorithmicReverbNode::Advance */
    void AlgorithmicReverbNode::Advance(const bool excited) noexcept {
        if (excited)
            m_Remaining = m_Duration;
        else if (m_Remaining != 0)
            --m_Remaining;
        if (m_Remaining == 0) {
            Reset();
            return;
        }
        if (m_PrimedFrames <= m_Delays[m_LineCount - 1].length)
            ++m_PrimedFrames;
        for (std::size_t index = 0; index < m_LineCount; ++index) {
            auto &line = m_Delays[index];
            if (++line.cursor == line.length)
                line.cursor = 0;
        }
    }

    /** @copydoc AlgorithmicReverbNode::Process */
    AudioDSPProcessResult AlgorithmicReverbNode::Process(const AudioDSPProcessContext &context) noexcept {
        using enum AudioDSPProcessStatus;
        if (!m_Storage || context.stateStorage.data() != static_cast<void *>(m_Storage) || context.frames > m_MaximumFrames ||
            !ValidateAudioDSPProcess(m_Descriptor, context) || Aliased(context, m_Descriptor.memory.stateBytes))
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
        for (std::uint32_t frame = 0; frame < context.frames; ++frame) {
            if (active)
                SetDecay(Parameter(context.parameters[0], frame));
            const double damping = 0.95 * Parameter(context.parameters[1], frame);
            const double mix = Parameter(context.parameters[2], frame);
            bool excited = false;
            for (std::size_t channel = 0; channel < input.planes.size(); ++channel) {
                const double dry = Canonical(input.planes[channel][frame]);
                if (!std::isfinite(dry))
                    return fault(AudioDSPFault::InvalidInput);
                excited = excited || dry != 0.0;
                double result = context.bypass == AudioDSPBypassMode::Silence ? 0.0 : dry;
                if (active)
                    result = std::lerp(dry, Reverberate(channel, dry, damping), mix);
                if (!std::isfinite(result) || std::abs(result) > std::numeric_limits<float>::max())
                    return fault(AudioDSPFault::NonFiniteOutput);
                output.planes[channel][frame] = static_cast<float>(Canonical(result));
            }
            if (active)
                Advance(excited);
        }
        return {active ? Processed : Bypassed, AudioDSPFault::None, context.frames, m_Remaining};
    }
}  // namespace Horo::Audio
