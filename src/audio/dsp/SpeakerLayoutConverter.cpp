#include "Horo/Audio/SpeakerLayoutConverter.h"

#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>

namespace Horo::Audio {
    namespace {
        using Role = AudioSpeakerRole;
        constexpr double Fold = std::numbers::sqrt2 / 2.0;

        /** @brief Require a complete speaker set, permitting only semantic permutations. */
        bool Supported(const AudioProcessingFormat &format) {
            if (format.layout.kind != AudioLayoutKind::Speaker || !ValidateAudioProcessingFormat(format))
                return false;
            using enum AudioSpeakerPreset;
            for (const auto preset : {Mono, Stereo, FivePointOne, SevenPointOne}) {
                if (std::ranges::is_permutation(format.layout.orderedChannels, MakeAudioSpeakerLayout(preset).orderedChannels))
                    return true;
            }
            return false;
        }

        /** @brief Unnormalized contributions to a front speaker during a stereo fold. */
        double StereoWeight(const Role source, const Role destination) noexcept {
            using enum AudioSpeakerRole;
            if (source == destination)
                return 1.0;
            if (source == FrontCenter)
                return Fold;
            if (destination == FrontLeft)
                return source == SideLeft || source == BackLeft ? Fold : 0.0;
            return source == SideRight || source == BackRight ? Fold : 0.0;
        }

        /** @brief Decide contributions by role after the destination preset has been proven. */
        double Weight(const Role source, const Role destination, const bool monoInput,
                      const std::size_t destinationCount) noexcept {
            using enum AudioSpeakerRole;
            if (destinationCount == 1 && !monoInput)
                return (StereoWeight(source, FrontLeft) + StereoWeight(source, FrontRight)) * 0.5;
            if (source == destination)
                return 1.0;
            if (destinationCount == 2)
                return StereoWeight(source, destination);
            if (destinationCount == 6 && ((source == BackLeft && destination == SideLeft) ||
                                          (source == BackRight && destination == SideRight)))
                return Fold;
            return 0.0;
        }

        /** @brief Reject in-place and partial aliases across validated plane capacity ranges. */
        bool Overlaps(const AudioPlanarBlockView &input, const AudioPlanarBlockView &output) noexcept {
            for (const auto *in : input.planes) {
                const auto source = reinterpret_cast<std::uintptr_t>(in);
                for (const auto *out : output.planes) {
                    const auto destination = reinterpret_cast<std::uintptr_t>(out);
                    if (source < destination + output.capacityFrames * sizeof(AudioSample) &&
                        destination < source + input.capacityFrames * sizeof(AudioSample))
                        return true;
                }
            }
            return false;
        }

        /** @brief Avoid an out-of-range narrowing at binary32 maximum after normalized accumulation rounding. */
        float OutputSample(const double value) noexcept {
            constexpr double limit = std::numeric_limits<float>::max();
            const auto sample = static_cast<float>(std::clamp(value, -limit, limit));
            return std::isnormal(sample) ? sample : 0.0F;
        }
    }  // namespace

    /** @copydoc SpeakerLayoutConverter::Create */
    Result<SpeakerLayoutConverter> SpeakerLayoutConverter::Create(const AudioProcessingFormat &source,
                                                                 const AudioProcessingFormat &destination) {
        if (source.sampleRate != destination.sampleRate || !Supported(source) || !Supported(destination))
            return Result<SpeakerLayoutConverter>::Failure(MakeError(AudioErrors::DeviceFormatUnsupported));
        return Result<SpeakerLayoutConverter>::Success(SpeakerLayoutConverter(source, destination));
    }

    /** @copydoc SpeakerLayoutConverter::SpeakerLayoutConverter */
    SpeakerLayoutConverter::SpeakerLayoutConverter(const AudioProcessingFormat &source, const AudioProcessingFormat &destination)
        : m_Source(source), m_Destination(destination) {
        const auto &inputs = source.layout.orderedChannels;
        const auto &outputs = destination.layout.orderedChannels;
        std::iota(m_SourcePlanes.begin(), m_SourcePlanes.end(), 0U);
        std::ranges::sort(std::span(m_SourcePlanes).first(inputs.size()), {}, [&inputs](const std::size_t index) {
            return std::get<Role>(inputs[index]);
        });
        for (std::size_t out = 0; out < outputs.size(); ++out) {
            auto &row = m_Rows[out];
            for (std::size_t in = 0; in < inputs.size(); ++in)
                row[in] = Weight(std::get<Role>(inputs[m_SourcePlanes[in]]), std::get<Role>(outputs[out]), inputs.size() == 1,
                                 outputs.size());
            const double sum = std::accumulate(row.begin(), row.end(), 0.0);
            if (sum > 1.0)
                for (double &weight : row)
                    weight /= sum;
        }
    }

    /** @copydoc SpeakerLayoutConverter::Process */
    SpeakerLayoutConversionResult SpeakerLayoutConverter::Process(const AudioPlanarBlockView &input,
                                                                   AudioPlanarBlockView &output) const noexcept {
        if (!ValidateAudioPlanarBlock(input, m_Source) || !ValidateAudioPlanarBlock(output, m_Destination) ||
            input.validFrames > output.capacityFrames || Overlaps(input, output))
            return {};

        SpeakerLayoutConversionResult result{.accepted = true, .processedFrames = input.validFrames};
        Row samples{};
        for (std::uint32_t frame = 0; frame < input.validFrames; ++frame) {
            for (std::size_t in = 0; in < input.planes.size(); ++in) {
                const float sample = input.planes[m_SourcePlanes[in]][frame];
                if (!std::isfinite(sample))
                    ++result.sanitizedSamples;
                samples[in] = std::isnormal(sample) ? sample : 0.0;
            }
            for (std::size_t out = 0; out < output.planes.size(); ++out) {
                const double sum = std::inner_product(samples.begin(), samples.end(), m_Rows[out].begin(), 0.0);
                output.planes[out][frame] = OutputSample(sum);
            }
        }
        output.validFrames = input.validFrames;
        return result;
    }
}  // namespace Horo::Audio
