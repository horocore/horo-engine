#include "Horo/Audio/SidechainDuckNode.h"

#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <utility>

namespace Horo::Audio {
    namespace {
        /** @brief Compute a time constant on control, including instantaneous transitions. */
        double Pole(const float milliseconds, const std::uint32_t sampleRate) noexcept {
            return milliseconds == 0.0F ? 0.0 : std::exp(-1000.0 / (static_cast<double>(milliseconds) * sampleRate));
        }

        /** @brief Reject nonfinite or out-of-domain settings before computing coefficients. */
        bool ValidSettings(const SidechainDuckSettings &settings) noexcept {
            return settings.thresholdDb >= -120.0F && settings.thresholdDb <= 0.0F && settings.duckAmountDb >= 0.0F &&
                   settings.duckAmountDb <= 120.0F && settings.attackMs >= 0.0F && settings.attackMs <= 60'000.0F &&
                   settings.releaseMs >= 0.0F && settings.releaseMs <= 60'000.0F;
        }

        /** @brief Check the entire admitted plane capacity against a writable storage region. */
        bool Overlaps(const AudioPlanarBlockView &block, const void *address, const std::size_t bytes) noexcept {
            const auto start = reinterpret_cast<std::uintptr_t>(address);
            for (const auto *plane : block.planes) {
                const auto base = reinterpret_cast<std::uintptr_t>(plane);
                if (base < start + bytes && start < base + block.capacityFrames * sizeof(AudioSample))
                    return true;
            }
            return false;
        }

        /** @brief Keep both input ports immutable and state isolated from every plane. */
        bool Aliased(const AudioDSPProcessContext &context) noexcept {
            const auto &output = context.outputs.front().block;
            if (Overlaps(output, context.stateStorage.data(), sizeof(double)))
                return true;
            for (const auto &input : context.inputs) {
                if (Overlaps(input.block, context.stateStorage.data(), sizeof(double)))
                    return true;
                for (const auto *plane : input.block.planes)
                    if (Overlaps(output, plane, input.block.capacityFrames * sizeof(AudioSample)))
                        return true;
            }
            return false;
        }

        /** @brief Check both inputs and detect a linked absolute peak for the current frame. */
        bool Detect(const AudioPlanarBlockView &main, const AudioPlanarBlockView &detector, const std::uint32_t frame,
                    float &peak) noexcept {
            for (std::size_t channel = 0; channel < main.planes.size(); ++channel) {
                const float sample = detector.planes[channel][frame];
                if (!std::isfinite(sample) || !std::isfinite(main.planes[channel][frame]))
                    return false;
                peak = std::max(peak, std::abs(sample));
            }
            return true;
        }

        /** @brief Apply linked attenuation with canonical positive silence for tiny values. */
        void ApplyGain(const AudioPlanarBlockView &main, const AudioPlanarBlockView &output, const std::uint32_t frame,
                       const double gain) noexcept {
            for (std::size_t channel = 0; channel < main.planes.size(); ++channel) {
                const double sample = main.planes[channel][frame] * gain;
                output.planes[channel][frame] = std::abs(sample) < std::numeric_limits<float>::min() ? 0.0F : static_cast<float>(sample);
            }
        }
    }  // namespace

    /** @copydoc SidechainDuckNode::SidechainDuckNode */
    SidechainDuckNode::SidechainDuckNode(AudioProcessingFormat format, const SidechainDuckSettings settings,
                                         const std::uint32_t maximumFrames)
        : m_Settings(settings) {
        m_Descriptor.maximumFrames = maximumFrames;
        m_Descriptor.inputs = {{AudioDSPPortKind::Main, format, maximumFrames}, {AudioDSPPortKind::Sidechain, format, maximumFrames}};
        m_Descriptor.outputs.push_back({AudioDSPPortKind::Main, std::move(format), maximumFrames});
        m_Descriptor.memory.stateBytes = sizeof(double);
    }

    /** @copydoc SidechainDuckNode::Descriptor */
    const AudioDSPNodeDescriptor &SidechainDuckNode::Descriptor() const noexcept {
        return m_Descriptor;
    }

    /** @copydoc SidechainDuckNode::Prepare */
    Result<void> SidechainDuckNode::Prepare(const AudioDSPPrepareContext &context) {
        if (const auto valid = ValidateAudioDSPPreparation(m_Descriptor, context); valid.HasError())
            return valid;
        if (!ValidSettings(m_Settings))
            return Result<void>::Failure(MakeError(AudioErrors::DspContractInvalid));
        const auto sampleRate = m_Descriptor.inputs.front().format.sampleRate;
        m_Threshold = std::pow(10.0, m_Settings.thresholdDb / 20.0);
        m_DuckedGain = std::pow(10.0, -m_Settings.duckAmountDb / 20.0);
        m_AttackPole = Pole(m_Settings.attackMs, sampleRate);
        m_ReleasePole = Pole(m_Settings.releaseMs, sampleRate);
        m_MaximumFrames = context.maximumFrames;
        m_Gain = std::construct_at(reinterpret_cast<double *>(context.stateStorage.data()), 1.0);
        return Result<void>::Success();
    }

    /** @copydoc SidechainDuckNode::Reset */
    void SidechainDuckNode::Reset() noexcept {
        if (m_Gain)
            *m_Gain = 1.0;
    }

    /** @copydoc SidechainDuckNode::Process */
    AudioDSPProcessResult SidechainDuckNode::Process(const AudioDSPProcessContext &context) noexcept {
        using enum AudioDSPProcessStatus;
        if (!m_Gain || context.stateStorage.data() != static_cast<void *>(m_Gain) || context.frames > m_MaximumFrames ||
            !ValidateAudioDSPProcess(m_Descriptor, context) || Aliased(context))
            return {.fault = AudioDSPFault::InvalidInput};

        const auto &main = context.inputs[0].block;
        const auto &detector = context.inputs[1].block;
        auto &output = context.outputs.front().block;
        output.validFrames = context.frames;
        const bool active = context.bypass == AudioDSPBypassMode::Process;
        const double bypassGain = context.bypass == AudioDSPBypassMode::Silence ? 0.0 : 1.0;
        for (std::uint32_t frame = 0; frame < context.frames; ++frame) {
            float peak{};
            if (!Detect(main, detector, frame, peak)) {
                for (auto *plane : output.planes)
                    std::fill_n(plane, context.frames, 0.0F);
                Reset();
                return {.status = Fault, .fault = AudioDSPFault::InvalidInput};
            }
            if (active) {
                const bool duck = peak > m_Threshold;
                const double target = duck ? m_DuckedGain : 1.0;
                *m_Gain = target + (*m_Gain - target) * (duck ? m_AttackPole : m_ReleasePole);
            }
            ApplyGain(main, output, frame, active ? *m_Gain : bypassGain);
        }
        return {.status = active ? Processed : Bypassed, .processedFrames = context.frames};
    }
}  // namespace Horo::Audio
