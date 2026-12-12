#include "Horo/Audio/AudioResamplerPlan.h"

#include "Horo/Audio/AudioErrors.h"
#include "Horo/Audio/AudioFormat.h"

#include <array>
#include <cmath>
#include <utility>

namespace Horo::Audio {
    namespace {
        /** @brief Expand sinc support for downsampling while retaining the two-tap linear kernel. */
        std::uint32_t KernelWidth(const AudioResamplerQuality quality, const double step) {
            constexpr std::array<std::uint32_t, 3> widths{2, 32, 64};
            const auto stretch =
                quality == AudioResamplerQuality::Linear ? 1U : static_cast<std::uint32_t>(std::ceil(std::fmax(1.0, step)));
            return widths[static_cast<std::size_t>(quality)] * stretch;
        }

        /** @brief Admit the baseline explicit source/device sample-rate range. */
        bool ValidRate(const std::uint32_t rate) {
            return rate >= 8'000 && rate <= 384'000;
        }

        /** @brief Bound descriptor arithmetic and reject unknown stage/quality enumerators. */
        bool ValidShape(const AudioResamplerDescriptor &descriptor) {
            return descriptor.stage <= AudioResamplerStage::MixToDevice && descriptor.quality <= AudioResamplerQuality::Sinc64 &&
                   ValidRate(descriptor.inputRate) && ValidRate(descriptor.outputRate) && descriptor.channels > 0 &&
                   descriptor.channels <= MaximumAudioChannels && descriptor.maximumOutputFrames > 0 &&
                   descriptor.maximumOutputFrames <= 16'384;
        }
    }  // namespace

    /** @copydoc AudioResamplerPlan::Prepare */
    Result<AudioResamplerPlan> AudioResamplerPlan::Prepare(const AudioResamplerDescriptor &descriptor, const AudioResamplerBudget &budget) {
        if (!ValidShape(descriptor) || !(descriptor.pitch >= 0.125 && descriptor.pitch <= 8.0)) {
            return Result<AudioResamplerPlan>::Failure(MakeError(AudioErrors::ResamplerInvalid));
        }
        if (descriptor.playbackSpeed != 1.0 || (descriptor.stage == AudioResamplerStage::MixToDevice && descriptor.pitch != 1.0)) {
            return Result<AudioResamplerPlan>::Failure(MakeError(AudioErrors::OperationUnsupported));
        }
        const double step = static_cast<double>(descriptor.inputRate) / descriptor.outputRate * descriptor.pitch;
        if (step < 1.0 / 64.0 || step > 64.0) {
            return Result<AudioResamplerPlan>::Failure(MakeError(AudioErrors::ResamplerInvalid));
        }
        const auto taps = KernelWidth(descriptor.quality, step);
        const auto channels = static_cast<std::uint64_t>(descriptor.channels);
        const AudioResamplerBudget required{
            .maximumSampleProducts = channels * descriptor.maximumOutputFrames * taps,
            .maximumHistoryBytes = channels * taps * sizeof(float),
            .maximumLookAheadFrames = taps / 2,
        };
        // The order is stable when several dimensions are exhausted by the selected quality.
        const auto reject = [](DiagnosticCode dimension, const std::uint64_t needed, const std::uint64_t available) {
            return Result<AudioResamplerPlan>::Failure(
                AudioErrors::BudgetFailure(AudioErrors::ResamplerBudgetExceeded, std::move(dimension), needed, available));
        };
        if (required.maximumSampleProducts > budget.maximumSampleProducts)
            return reject(DiagnosticCode{"audio.budget.resampler_products"}, required.maximumSampleProducts, budget.maximumSampleProducts);
        if (required.maximumHistoryBytes > budget.maximumHistoryBytes)
            return reject(DiagnosticCode{"audio.budget.resampler_history_bytes"}, required.maximumHistoryBytes, budget.maximumHistoryBytes);
        if (required.maximumLookAheadFrames > budget.maximumLookAheadFrames)
            return reject(DiagnosticCode{"audio.budget.resampler_lookahead_frames"}, required.maximumLookAheadFrames,
                          budget.maximumLookAheadFrames);
        return Result<AudioResamplerPlan>::Success(AudioResamplerPlan{descriptor, step, taps, required});
    }

    /** @copydoc AudioResamplerPlan::AudioResamplerPlan */
    AudioResamplerPlan::AudioResamplerPlan(const AudioResamplerDescriptor &descriptor, const double step, const std::uint32_t taps,
                                           const AudioResamplerBudget &requirements)
        : descriptor_(descriptor), step_(step), taps_(taps), requirements_(requirements) {}

    /** @copydoc AudioResamplerPlan::Descriptor */
    const AudioResamplerDescriptor &AudioResamplerPlan::Descriptor() const noexcept {
        return descriptor_;
    }

    /** @copydoc AudioResamplerPlan::InputStep */
    double AudioResamplerPlan::InputStep() const noexcept {
        return step_;
    }

    /** @copydoc AudioResamplerPlan::Taps */
    std::uint32_t AudioResamplerPlan::Taps() const noexcept {
        return taps_;
    }

    /** @copydoc AudioResamplerPlan::Requirements */
    const AudioResamplerBudget &AudioResamplerPlan::Requirements() const noexcept {
        return requirements_;
    }
}  // namespace Horo::Audio
