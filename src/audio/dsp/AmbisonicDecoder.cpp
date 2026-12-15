#include "Horo/Audio/AmbisonicDecoder.h"

#include "DisjointAudioDSPStorage.h"
#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>

namespace Horo::Audio {
    namespace {
        /** @brief Require one complete named speaker set, independent of physical order. */
        bool Matches(const AudioChannelLayout &layout, const AudioSpeakerPreset preset) {
            return std::ranges::is_permutation(layout.orderedChannels, MakeAudioSpeakerLayout(preset).orderedChannels);
        }

        /** @brief Reject non-unit rotations before using the validated scene math operations. */
        bool Unit(const Math::Quaternion q) noexcept {
            const double norm = static_cast<double>(q.x) * q.x + static_cast<double>(q.y) * q.y + static_cast<double>(q.z) * q.z +
                                static_cast<double>(q.w) * q.w;
            return std::isfinite(norm) && std::abs(norm - 1.0) <= 0.0001;
        }

        /** @brief Validate both identities. Four unnamed planes do not identify a sound field. */
        bool ValidRequest(const AmbisonicDecodeRequest &request) noexcept {
            const auto &layout = request.input.layout;
            return request.convention == AmbisonicConvention::AcnSn3d && layout.kind == AudioLayoutKind::Ambisonic &&
                   layout.ambisonic == AmbisonicDescriptor{1} && ValidateAudioProcessingFormat(request.input) &&
                   request.output.layout.kind == AudioLayoutKind::Speaker && ValidateAudioProcessingFormat(request.output) &&
                   request.input.sampleRate == request.output.sampleRate && request.maximumFrames != 0 &&
                   request.maximumFrames <= MaximumAudioCallbackFrames && Unit(request.listenerOrientation);
        }

        /** @brief Fixed left-positive speaker angles after preset admission. */
        double Azimuth(const AudioSpeakerRole role, const bool seven) noexcept {
            using enum AudioSpeakerRole;
            switch (role) {
                case FrontLeft:
                    return 30.0;
                case FrontRight:
                    return -30.0;
                case SideLeft:
                    return seven ? 90.0 : 110.0;
                case SideRight:
                    return seven ? -90.0 : -110.0;
                case BackLeft:
                    return 150.0;
                case BackRight:
                    return -150.0;
                default:
                    return 0.0;
            }
        }

        /** @brief Check all filter coefficients before copying a single tap into the processor. */
        bool Finite(const AmbisonicBinauralTap &tap) noexcept {
            const auto valid = [](const float value) {
                return std::isfinite(value);
            };
            return std::ranges::all_of(tap.left, valid) && std::ranges::all_of(tap.right, valid);
        }

        /** @brief Preserve headroom while preventing nonfinite narrowing and signed or subnormal silence. */
        float Canonical(const double sample, std::uint32_t &sanitized) noexcept {
            if (!std::isfinite(sample) || std::abs(sample) > std::numeric_limits<float>::max()) {
                ++sanitized;
                return 0.0F;
            }
            const auto narrowed = static_cast<float>(sample);
            return std::isnormal(narrowed) ? narrowed : 0.0F;
        }

        /** @brief Validate full plane capacities before any sample or retained state write. */
        bool Disjoint(const AudioPlanarBlockView &input, const AudioPlanarBlockView &output) noexcept {
            for (const auto *plane : input.planes)
                if (DspDetail::Overlaps(output, plane, input.capacityFrames * sizeof(float)))
                    return false;
            return true;
        }
    }  // namespace

    /** @copydoc AmbisonicDecoder::CreateSpeakers */
    Result<AmbisonicDecoder> AmbisonicDecoder::CreateSpeakers(const AmbisonicDecodeRequest &request) {
        using enum AudioSpeakerPreset;
        const auto &layout = request.output.layout;
        if (!ValidRequest(request) ||
            !(Matches(layout, Mono) || Matches(layout, Stereo) || Matches(layout, FivePointOne) || Matches(layout, SevenPointOne)))
            return Result<AmbisonicDecoder>::Failure(MakeError(AudioErrors::DeviceFormatUnsupported));
        return Result<AmbisonicDecoder>::Success(AmbisonicDecoder{request, {}});
    }

    /** @copydoc AmbisonicDecoder::CreateBinaural */
    Result<AmbisonicDecoder> AmbisonicDecoder::CreateBinaural(const AmbisonicDecodeRequest &request, const std::uint32_t filterRate,
                                                              const std::span<const AmbisonicBinauralTap> taps) {
        if (!ValidRequest(request) || filterRate != request.input.sampleRate || !Matches(request.output.layout, AudioSpeakerPreset::Stereo))
            return Result<AmbisonicDecoder>::Failure(MakeError(AudioErrors::DeviceFormatUnsupported));
        if (taps.empty() || taps.size() > MaximumTaps || !std::ranges::all_of(taps, Finite))
            return Result<AmbisonicDecoder>::Failure(MakeError(AudioErrors::DspContractInvalid));
        return Result<AmbisonicDecoder>::Success(AmbisonicDecoder{request, taps});
    }

    /** @copydoc AmbisonicDecoder::AmbisonicDecoder */
    AmbisonicDecoder::AmbisonicDecoder(const AmbisonicDecodeRequest &request, const std::span<const AmbisonicBinauralTap> taps)
        : input_(request.input), output_(request.output), maximumFrames_(request.maximumFrames), filters_(taps.begin(), taps.end()),
          history_(taps.size()) {
        (void)SetListenerOrientation(request.listenerOrientation);
        const auto &channels = output_.layout.orderedChannels;
        if (!filters_.empty()) {
            leftEar_ = std::get<AudioSpeakerRole>(channels.front()) == AudioSpeakerRole::FrontLeft ? 0 : 1;
            return;
        }
        if (channels.size() == 1) {
            rows_[0][0] = 1.0;
            return;
        }
        for (std::size_t channel = 0; channel < channels.size(); ++channel) {
            const auto role = std::get<AudioSpeakerRole>(channels[channel]);
            if (role == AudioSpeakerRole::LowFrequency)
                continue;
            const double degrees = Azimuth(role, channels.size() == 8);
            const double angle = degrees * std::numbers::pi / 180.0;
            // Keep the 7.1 side speakers exactly orthogonal to X even for over-range fields.
            const double front = std::abs(degrees) == 90.0 ? 0.0 : 0.5 * std::cos(angle);
            rows_[channel] = {0.5, 0.5 * std::sin(angle), 0.0, front};
        }
    }

    /** @copydoc AmbisonicDecoder::SetListenerOrientation */
    bool AmbisonicDecoder::SetListenerOrientation(const Math::Quaternion orientation) noexcept {
        if (!Unit(orientation))
            return false;
        axes_ = {orientation.Rotate({-1, 0, 0}), orientation.Rotate({0, 1, 0}), orientation.Rotate({0, 0, -1})};
        return true;
    }

    /** @copydoc AmbisonicDecoder::Rotate */
    AmbisonicDecoder::Field AmbisonicDecoder::Rotate(const Field &world) const noexcept {
        Field local{world[0]};
        for (std::size_t i = 0; i < axes_.size(); ++i)
            local[i + 1] = -world[1] * axes_[i].x + world[2] * axes_[i].y - world[3] * axes_[i].z;
        return local;
    }

    /** @copydoc AmbisonicDecoder::Ear */
    double AmbisonicDecoder::Ear(const bool left) const noexcept {
        double value{};
        auto index = cursor_;
        for (const auto &tap : filters_) {
            const auto &sample = history_[index];
            const auto &weights = left ? tap.left : tap.right;
            value = std::inner_product(sample.begin(), sample.end(), weights.begin(), value);
            index = index == 0 ? filters_.size() - 1 : index - 1;
        }
        return value;
    }

    /** @copydoc AmbisonicDecoder::Process */
    AmbisonicDecodeResult AmbisonicDecoder::Process(const AudioPlanarBlockView &input, AudioPlanarBlockView &output) noexcept {
        if (!ValidateAudioPlanarBlock(input, input_) || !ValidateAudioPlanarBlock(output, output_) || input.validFrames > maximumFrames_ ||
            input.validFrames > output.capacityFrames || !Disjoint(input, output))
            return {};

        AmbisonicDecodeResult result{.accepted = true, .processedFrames = input.validFrames};
        for (std::uint32_t frame = 0; frame < input.validFrames; ++frame) {
            Field world{};
            for (std::size_t i = 0; i < world.size(); ++i)
                world[i] = Canonical(input.planes[i][frame], result.sanitizedSamples);
            const auto local = Rotate(world);
            if (!filters_.empty()) {
                history_[cursor_] = local;
                output.planes[leftEar_][frame] = Canonical(Ear(true), result.sanitizedSamples);
                output.planes[1 - leftEar_][frame] = Canonical(Ear(false), result.sanitizedSamples);
                if (++cursor_ == filters_.size())
                    cursor_ = 0;
            } else {
                for (std::size_t channel = 0; channel < output.planes.size(); ++channel) {
                    const double value = std::inner_product(local.begin(), local.end(), rows_[channel].begin(), 0.0);
                    output.planes[channel][frame] = Canonical(value, result.sanitizedSamples);
                }
            }
        }
        output.validFrames = input.validFrames;
        return result;
    }

    /** @copydoc AmbisonicDecoder::TailFrames */
    std::uint32_t AmbisonicDecoder::TailFrames() const noexcept {
        return filters_.empty() ? 0U : static_cast<std::uint32_t>(filters_.size() - 1);
    }

    /** @copydoc AmbisonicDecoder::Reset */
    void AmbisonicDecoder::Reset() noexcept {
        std::ranges::fill(history_, Field{});
        cursor_ = 0;
    }
}  // namespace Horo::Audio
