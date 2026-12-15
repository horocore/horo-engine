#include "Horo/Audio/OfflineTimeStretch.h"

#include "Horo/Audio/AudioDSPNode.h"
#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace Horo::Audio {
    namespace {
        using Input = OfflineStretchClip<const AudioSample>;
        using Output = OfflineStretchClip<AudioSample>;
        constexpr std::uint32_t MaximumFrames = 1U << 24U;

        /** @brief Bound lengths before computing any doubled window or clip product. */
        [[nodiscard]] bool Valid(const OfflineStretchDescriptor &clip) noexcept {
            return clip.sampleRate >= MinimumAudioSampleRate && clip.sampleRate <= MaximumAudioSampleRate &&
                   (clip.layout == AudioSpeakerPreset::Mono || clip.layout == AudioSpeakerPreset::Stereo) && clip.inputFrames > 0 &&
                   clip.inputFrames <= MaximumFrames && clip.outputFrames > 0 && clip.outputFrames <= MaximumFrames &&
                   clip.outputFrames <= 2 * clip.inputFrames && clip.inputFrames <= 2 * clip.outputFrames;
        }

        /** @brief Distribute the final short hop over all joins, anchoring both endpoints exactly. */
        [[nodiscard]] std::uint32_t Joins(const std::uint32_t frames, const std::uint32_t hop) noexcept {
            return (frames - 2 * hop + hop - 1) / hop;
        }

        /** @brief Charge every candidate against a full two-hop overlap, including both PCM reads. */
        [[nodiscard]] OfflineStretchRequirements Estimate(const OfflineStretchDescriptor &clip, const std::uint32_t hop) noexcept {
            const std::uint64_t channels = clip.layout == AudioSpeakerPreset::Mono ? 1 : 2;
            OfflineStretchRequirements cost;
            cost.pcmBytes = channels * (clip.inputFrames + clip.outputFrames) * sizeof(AudioSample);
            cost.stateBytes = sizeof(OfflineTimeStretch);
            std::uint64_t visits = clip.inputFrames + clip.outputFrames;  // Scan and possible cancellation clear.
            if (clip.inputFrames == clip.outputFrames) {
                visits += 2ULL * clip.inputFrames;
            } else {
                cost.hopFrames = hop;
                cost.searchRadiusFrames = hop / 2;
                const std::uint64_t window = 2 * hop;
                const auto joins = Joins(clip.outputFrames, hop);
                visits += 2 * window + 3 * window * joins;
                visits += 2 * window * (joins - 1) * (2 * cost.searchRadiusFrames + 1);
            }
            cost.sampleAccesses = visits * channels;
            return cost;
        }

        /** @brief Check exact plane lengths and all address ranges before reading or writing PCM. */
        [[nodiscard]] bool ValidStorage(const OfflineStretchDescriptor &clip, Input input, Output output) noexcept {
            if (input.sampleRate != clip.sampleRate || output.sampleRate != clip.sampleRate)
                return false;
            const bool stereo = clip.layout == AudioSpeakerPreset::Stereo;
            if (input.monoOrLeft.size() != clip.inputFrames || input.right.size() != (stereo ? clip.inputFrames : 0U) ||
                output.monoOrLeft.size() != clip.outputFrames || output.right.size() != (stereo ? clip.outputFrames : 0U))
                return false;
            const std::array<std::span<const AudioSample>, 4> planes{input.monoOrLeft, output.monoOrLeft, input.right, output.right};
            for (std::size_t i = 0; i < (stereo ? 4U : 2U); ++i) {
                const auto start = reinterpret_cast<std::uintptr_t>(planes[i].data());
                if (start == 0 || start % AudioDSPMemoryAlignment != 0 ||
                    start > std::numeric_limits<std::uintptr_t>::max() - planes[i].size_bytes())
                    return false;
                for (std::size_t j = 0; j < i; ++j) {
                    const auto prior = reinterpret_cast<std::uintptr_t>(planes[j].data());
                    if (start < prior + planes[j].size_bytes() && prior < start + planes[i].size_bytes())
                        return false;
                }
            }
            return true;
        }

        /** @brief Sum squared waveform differences in double precision even for extreme finite binary32 input. */
        [[nodiscard]] double ErrorAt(std::span<const float> source, std::span<const float> reference) noexcept {
            double error = 0;
            for (std::size_t i = 0; i < reference.size(); ++i) {
                const double delta = static_cast<double>(source[i]) - reference[i];
                error += delta * delta;
            }
            return error;
        }

        /** @brief One common position minimizes stereo error without cancelling anti-phase channels. */
        [[nodiscard]] std::uint32_t Match(Input input, Output output, const std::uint32_t destination, const std::uint32_t overlap,
                                          const std::uint32_t nominal, const std::uint32_t last, const std::uint32_t radius) noexcept {
            const auto first = nominal > radius ? nominal - radius : 0U;
            const auto end = std::min(nominal + radius, last);
            const auto distance = [nominal](const std::uint32_t position) {
                return position > nominal ? position - nominal : nominal - position;
            };
            auto best = nominal;
            double minimum = std::numeric_limits<double>::infinity();
            for (auto position = first; position <= end; ++position) {
                double error = ErrorAt(input.monoOrLeft.subspan(position, overlap), output.monoOrLeft.subspan(destination, overlap));
                if (!input.right.empty())
                    error += ErrorAt(input.right.subspan(position, overlap), output.right.subspan(destination, overlap));
                if (error < minimum || (error == minimum && distance(position) < distance(best))) {
                    minimum = error;
                    best = position;
                }
            }
            return best;
        }

        /** @brief Complementary linear windows preserve DC, finite headroom and the last exact sample. */
        void Join(std::span<const float> source, std::span<float> destination, const std::uint32_t overlap) noexcept {
            for (std::uint32_t i = 0; i < overlap; ++i) {
                const double mix = static_cast<double>(i) / (overlap - 1);
                const auto sample = static_cast<float>(std::lerp(static_cast<double>(destination[i]), static_cast<double>(source[i]), mix));
                // Opposite normal samples can cancel into the subnormal range on workers without flush-to-zero.
                destination[i] = std::abs(sample) < std::numeric_limits<float>::min() ? 0.0F : sample;
            }
            std::copy(source.begin() + overlap, source.end(), destination.begin() + overlap);
        }

        /** @brief Map a join index to a rounded whole frame without accumulating fractional step error. */
        [[nodiscard]] std::uint32_t Position(std::uint32_t index, std::uint32_t extent, std::uint32_t joins) noexcept {
            return static_cast<std::uint32_t>((static_cast<std::uint64_t>(index) * extent + joins / 2) / joins);
        }

        /** @brief Synthesize complete grains at the original rate. The final grain is anchored to the source end. */
        void Synthesize(Input input, Output output, const OfflineStretchDescriptor &clip, const OfflineStretchRequirements &cost,
                        const CancellationToken &cancellation) noexcept {
            const auto window = cost.hopFrames == 0 ? clip.inputFrames : 2 * cost.hopFrames;
            std::copy_n(input.monoOrLeft.begin(), window, output.monoOrLeft.begin());
            if (!input.right.empty())
                std::copy_n(input.right.begin(), window, output.right.begin());
            if (cost.hopFrames == 0)
                return;
            const auto joins = Joins(clip.outputFrames, cost.hopFrames);
            const auto last = clip.inputFrames - window;
            std::uint32_t previous = 0;
            for (std::uint32_t index = 1; index <= joins && !cancellation.IsCancellationRequested(); ++index) {
                const auto destination = Position(index, clip.outputFrames - window, joins);
                const auto overlap = window - (destination - previous);
                const auto nominal = Position(index, last, joins);
                const auto start =
                    index == joins ? last : Match(input, output, destination, overlap, nominal, last, cost.searchRadiusFrames);
                Join(input.monoOrLeft.subspan(start, window), output.monoOrLeft.subspan(destination, window), overlap);
                if (!input.right.empty())
                    Join(input.right.subspan(start, window), output.right.subspan(destination, window), overlap);
                previous = destination;
            }
        }
    }  // namespace

    OfflineTimeStretch::OfflineTimeStretch(OfflineStretchDescriptor descriptor, OfflineStretchRequirements requirements) noexcept
        : descriptor_(descriptor), requirements_(requirements) {}

    /** @copydoc OfflineTimeStretch::Prepare */
    Result<OfflineTimeStretch> OfflineTimeStretch::Prepare(OfflineStretchDescriptor descriptor, OfflineStretchBudget budget) {
        using ResultType = Result<OfflineTimeStretch>;
        if (!Valid(descriptor))
            return ResultType::Failure(MakeError(AudioErrors::DspContractInvalid));
        const auto hop = (descriptor.sampleRate + 50) / 100;
        if (descriptor.inputFrames != descriptor.outputFrames && std::min(descriptor.inputFrames, descriptor.outputFrames) < 4 * hop)
            return ResultType::Failure(MakeError(AudioErrors::OperationUnsupported));
        const auto cost = Estimate(descriptor, hop);
        const auto failure = [](DiagnosticCode dimension, std::uint64_t required, std::uint64_t limit) {
            return ResultType::Failure(AudioErrors::BudgetFailure(AudioErrors::DspContractLimitExceeded, dimension, required, limit));
        };
        if (cost.pcmBytes > budget.maximumPcmBytes)
            return failure(DiagnosticCode{"audio.budget.stretch_pcm_bytes"}, cost.pcmBytes, budget.maximumPcmBytes);
        if (cost.stateBytes > budget.maximumStateBytes)
            return failure(DiagnosticCode{"audio.budget.stretch_state_bytes"}, cost.stateBytes, budget.maximumStateBytes);
        if (cost.sampleAccesses > budget.maximumSampleAccesses)
            return failure(DiagnosticCode{"audio.budget.stretch_sample_accesses"}, cost.sampleAccesses, budget.maximumSampleAccesses);
        return ResultType::Success(OfflineTimeStretch{descriptor, cost});
    }

    /** @copydoc OfflineTimeStretch::Descriptor */
    const OfflineStretchDescriptor &OfflineTimeStretch::Descriptor() const noexcept {
        return descriptor_;
    }

    /** @copydoc OfflineTimeStretch::Requirements */
    const OfflineStretchRequirements &OfflineTimeStretch::Requirements() const noexcept {
        return requirements_;
    }

    /** @copydoc OfflineTimeStretch::Render */
    OfflineStretchProgress OfflineTimeStretch::Render(Input input, Output output, const CancellationToken &cancellation) const noexcept {
        using enum OfflineStretchStatus;
        if (!ValidStorage(descriptor_, input, output))
            return {InvalidBuffer};
        if (cancellation.IsCancellationRequested())
            return {Cancelled};
        const auto finite = [](const float value) {
            return std::isfinite(value);
        };
        if (!std::ranges::all_of(input.monoOrLeft, finite) || !std::ranges::all_of(input.right, finite))
            return {NonFiniteInput};
        Synthesize(input, output, descriptor_, requirements_, cancellation);
        if (cancellation.IsCancellationRequested()) {
            std::ranges::fill(output.monoOrLeft, 0.0F);
            std::ranges::fill(output.right, 0.0F);
            return {Cancelled};
        }
        return {Complete, descriptor_.inputFrames, descriptor_.outputFrames};
    }
}  // namespace Horo::Audio
