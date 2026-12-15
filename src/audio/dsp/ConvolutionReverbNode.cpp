#include "Horo/Audio/ConvolutionReverbNode.h"

#include "DisjointAudioDSPStorage.h"
#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <new>

namespace Horo::Audio {
    namespace {
        /** @brief Preserve normal low-level audio while canonicalizing binary32 subnormals and both signed zeros. */
        AudioSample Canonical(const double sample) noexcept {
            return std::abs(sample) < std::numeric_limits<AudioSample>::min() ? 0.0F : static_cast<AudioSample>(sample);
        }

        /** @brief Test the two admitted writable ranges without adding byte counts to addresses. */
        bool Overlap(const AudioDSPMemoryRequirements &memory, const auto &context) noexcept {
            if (!memory.stateBytes)
                return false;
            const auto state = reinterpret_cast<std::uintptr_t>(context.stateStorage.data());
            const auto scratch = reinterpret_cast<std::uintptr_t>(context.scratchStorage.data());
            return state < scratch ? scratch - state < memory.stateBytes : state - scratch < memory.scratchBytes;
        }

        /** @brief Validate scratch against every admitted plane capacity, including unused frame suffixes. */
        bool Aliased(const AudioDSPMemoryRequirements &memory, const AudioDSPProcessContext &context) noexcept {
            const auto *scratch = context.scratchStorage.data();
            return Overlap(memory, context) || DspDetail::Aliased(context, memory.stateBytes) ||
                   DspDetail::Overlaps(context.inputs.front().block, scratch, memory.scratchBytes) ||
                   DspDetail::Overlaps(context.outputs.front().block, scratch, memory.scratchBytes);
        }

        /** @brief Match existing insert ramps by advancing one sample before applying the current mix. */
        double Mix(const AudioDSPParameterValue &value, const std::uint32_t frame) noexcept {
            if (frame + 1 >= value.rampFrames)
                return value.target;
            return std::lerp(static_cast<double>(value.value), static_cast<double>(value.target),
                             static_cast<double>(frame + 1) / value.rampFrames);
        }
    }  // namespace

    /** @copydoc ConvolutionReverbNode::ConvolutionReverbNode */
    ConvolutionReverbNode::ConvolutionReverbNode(AudioProcessingFormat format, const ConvolutionReverbSettings settings,
                                                 const std::uint32_t maximumFrames, const std::uint64_t maximumOperationsPerBlock)
        : m_Budget(maximumOperationsPerBlock) {
        if (!ValidateAudioProcessingFormat(format) || format.sampleRate != settings.sampleRate || settings.impulse.empty() ||
            settings.impulse.size() > m_Taps.size() || maximumFrames == 0 || maximumFrames > MaximumAudioCallbackFrames)
            return;
        std::uint32_t length{};
        for (std::size_t index = 0; index < settings.impulse.size(); ++index) {
            if (!std::isfinite(settings.impulse[index]))
                return;
            m_Taps[index] = Canonical(settings.impulse[index]);
            if (m_Taps[index] != 0)
                length = static_cast<std::uint32_t>(index + 1);
        }
        if (!length)
            return;
        m_Descriptor.inputs.push_back({.format = format, .maximumFrames = maximumFrames});
        m_Descriptor.outputs = m_Descriptor.inputs;
        m_Descriptor.parameters.emplace_back(AudioParameterId::Create(1).Value(), 0.0F, 1.0F, settings.mix);
        m_Descriptor.maximumFrames = maximumFrames;
        m_Descriptor.tailFrames = length - 1;
        m_Descriptor.memory.stateBytes = format.layout.orderedChannels.size() * (length - 1) * sizeof(AudioSample);
        m_Descriptor.memory.scratchBytes = (maximumFrames + length - 1) * sizeof(AudioSample);
    }

    /** @copydoc ConvolutionReverbNode::Descriptor */
    const AudioDSPNodeDescriptor &ConvolutionReverbNode::Descriptor() const noexcept {
        return m_Descriptor;
    }

    /** @copydoc ConvolutionReverbNode::MaximumOperationsPerFrame */
    std::uint64_t ConvolutionReverbNode::MaximumOperationsPerFrame() const noexcept {
        if (m_Descriptor.inputs.empty())
            return 0;
        const auto channels = m_Descriptor.inputs.front().format.layout.orderedChannels.size();
        // Cover plane-pair checks, both history copies even at one frame, each tap and the automated wet mix.
        return 64 + 8 * channels * channels + channels * (48 + 8 * (m_Descriptor.tailFrames + 1));
    }

    /** @copydoc ConvolutionReverbNode::Prepare */
    Result<void> ConvolutionReverbNode::Prepare(const AudioDSPPrepareContext &context) {
        if (const auto valid = ValidateAudioDSPPreparation(m_Descriptor, context); valid.HasError())
            return valid;
        if (Overlap(m_Descriptor.memory, context))
            return Result<void>::Failure(MakeError(AudioErrors::DspPreparationStorageInsufficient));
        if (MaximumOperationsPerFrame() > m_Budget / context.maximumFrames)
            return Result<void>::Failure(MakeError(AudioErrors::DspContractLimitExceeded));
        const auto count = m_Descriptor.memory.stateBytes / sizeof(AudioSample);
        m_History = count ? ::new (context.stateStorage.data()) AudioSample[count] : nullptr;
        m_MaximumFrames = context.maximumFrames;
        Reset();
        return Result<void>::Success();
    }

    /** @copydoc ConvolutionReverbNode::Reset */
    void ConvolutionReverbNode::Reset() noexcept {
        m_Remaining = 0;
    }

    /** @copydoc ConvolutionReverbNode::Filter */
    double ConvolutionReverbNode::Filter(const AudioSample *current) const noexcept {
        double sum{};
        const auto *oldest = current - m_Descriptor.tailFrames;
        for (std::uint32_t tap = 0; tap <= m_Descriptor.tailFrames; ++tap)
            sum += static_cast<double>(m_Taps[tap]) * oldest[m_Descriptor.tailFrames - tap];
        return sum;
    }

    /** @copydoc ConvolutionReverbNode::Channel */
    AudioDSPFault ConvolutionReverbNode::Channel(const AudioDSPProcessContext &context, const std::size_t channel, AudioSample *window,
                                                 std::uint32_t &lastExcited) noexcept {
        const auto tail = m_Descriptor.tailFrames;
        const bool active = context.bypass == AudioDSPBypassMode::Process;
        auto *history = tail ? m_History + channel * tail : nullptr;
        if (active && tail) {
            if (m_Remaining)
                std::copy_n(history, tail, window);
            else
                std::fill_n(window, tail, 0.0F);
        }
        const auto *input = context.inputs.front().block.planes[channel];
        auto *output = context.outputs.front().block.planes[channel];
        for (std::uint32_t frame = 0; frame < context.frames; ++frame) {
            if (!std::isfinite(input[frame]))
                return AudioDSPFault::InvalidInput;
            const auto dry = Canonical(input[frame]);
            if (!active) {
                output[frame] = context.bypass == AudioDSPBypassMode::Silence ? 0.0F : dry;
                continue;
            }
            if (dry != 0)
                lastExcited = std::max(lastExcited, frame + 1);
            window[tail + frame] = dry;
            const double wet = Filter(window + tail + frame);
            const double mixed = std::lerp(static_cast<double>(dry), wet, Mix(context.parameters.front(), frame));
            if (!std::isfinite(mixed) || std::abs(mixed) > std::numeric_limits<AudioSample>::max())
                return AudioDSPFault::NonFiniteOutput;
            output[frame] = Canonical(mixed);
        }
        if (active && tail)
            std::copy_n(window + context.frames, tail, history);
        return AudioDSPFault::None;
    }

    /** @copydoc ConvolutionReverbNode::Process */
    AudioDSPProcessResult ConvolutionReverbNode::Process(const AudioDSPProcessContext &context) noexcept {
        using enum AudioDSPProcessStatus;
        if (!m_MaximumFrames || context.frames > m_MaximumFrames ||
            (m_History && context.stateStorage.data() != static_cast<void *>(m_History)) ||
            !ValidateAudioDSPProcess(m_Descriptor, context) || Aliased(m_Descriptor.memory, context))
            return {.fault = AudioDSPFault::InvalidInput};

        auto &output = context.outputs.front().block;
        output.validFrames = context.frames;
        // Placement only. The caller supplies this checked window independently on every invocation.
        auto *window = ::new (context.scratchStorage.data()) AudioSample[m_Descriptor.tailFrames + context.frames];
        std::uint32_t lastExcited{};
        for (std::size_t channel = 0; channel < output.planes.size(); ++channel) {
            const auto fault = Channel(context, channel, window, lastExcited);
            if (fault != AudioDSPFault::None) {
                for (auto *plane : output.planes)
                    std::fill_n(plane, context.frames, 0.0F);
                Reset();
                return {Fault, fault};
            }
        }
        if (context.bypass != AudioDSPBypassMode::Process)
            return {Bypassed, AudioDSPFault::None, context.frames, m_Remaining};
        const auto deadline = lastExcited ? lastExcited + m_Descriptor.tailFrames : m_Remaining;
        m_Remaining = deadline > context.frames ? deadline - context.frames : 0;
        return {Processed, AudioDSPFault::None, context.frames, m_Remaining};
    }
}  // namespace Horo::Audio
