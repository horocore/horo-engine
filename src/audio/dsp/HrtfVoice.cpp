#include "Horo/Audio/HrtfVoice.h"

#include "DisjointAudioDSPStorage.h"
#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <cmath>

namespace Horo::Audio {
    namespace {
        /** @brief Bound the grid dimensions before multiplying the three axes. */
        bool ValidGrid(const HrtfGrid &grid, const std::size_t count) noexcept {
            return grid.profile && grid.revision && grid.sampleRate >= MinimumAudioSampleRate &&
                   grid.sampleRate <= MaximumAudioSampleRate && grid.azimuths >= 2 && grid.azimuths <= 360 && grid.elevations >= 1 &&
                   grid.elevations <= 181 && grid.taps >= 1 && grid.taps <= 128 && count == grid.azimuths * grid.elevations * grid.taps;
        }

        /** @brief Reject unstable ear coefficients before interpolation. */
        bool ValidTap(const HrtfTap &tap) noexcept {
            return std::ranges::all_of(tap, [](float value) {
                return std::abs(value) <= 16.0F;
            });
        }

        /** @brief A hard binaural requirement cannot be silently replaced by the core panner. */
        bool Compatible(const SpatialVoiceRequest &request, const HrtfGrid &grid, const HrtfQuality quality) {
            const auto &rate = request.conversion;
            return request.requested == HrtfProviderId() && request.policy <= SpatialVoicePolicy::AllowCoreStereoFallback &&
                   request.required <= SpatialVoiceCapability::BinauralHrtf && !request.requiredObjects &&
                   request.input == AudioSpeakerPreset::Mono && request.output == AudioSpeakerPreset::Stereo &&
                   rate.inputRate == grid.sampleRate && rate.outputRate == grid.sampleRate && rate.channels == 1 &&
                   rate.stage == AudioResamplerStage::ClipToMix && rate.quality == AudioResamplerQuality::Linear &&
                   rate.maximumOutputFrames && rate.maximumOutputFrames <= MaximumAudioCallbackFrames && rate.pitch == 1.0 &&
                   rate.playbackSpeed == 1.0 && (quality == HrtfQuality::Full128 || (quality == HrtfQuality::Compact32 && grid.taps <= 32));
        }

        /** @brief Preserve finite mix headroom without poisoning history or downstream output. */
        float Canonical(const double sample, std::uint32_t &count) noexcept {
            if (!std::isfinite(sample) || std::abs(sample) > std::numeric_limits<float>::max()) {
                ++count;
                return 0;
            }
            return std::abs(sample) < std::numeric_limits<float>::min() ? 0.0F : static_cast<float>(sample);
        }
    }  // namespace

    /** @copydoc HrtfProviderId */
    SpatialProviderId HrtfProviderId() {
        return SpatialProviderId::Create(2).Value();
    }

    /** @copydoc HrtfBank::HrtfBank */
    HrtfBank::HrtfBank(const HrtfGrid grid, const std::span<const HrtfTap> taps)
        : grid_(grid), taps_(taps.begin(), taps.end()), mono_{grid.sampleRate, MakeAudioSpeakerLayout(AudioSpeakerPreset::Mono)},
          stereo_{grid.sampleRate, MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo)} {}

    /** @copydoc HrtfBank::Prepare */
    Result<std::shared_ptr<const HrtfBank>> HrtfBank::Prepare(const HrtfGrid grid, const std::span<const HrtfTap> taps,
                                                              const std::uint64_t byteLimit) {
        using Output = Result<std::shared_ptr<const HrtfBank>>;
        if (!ValidGrid(grid, taps.size()))
            return Output::Failure(MakeError(AudioErrors::CapabilityUnavailable));
        if (taps.size_bytes() > byteLimit)
            return Output::Failure(MakeError(AudioErrors::MemoryBudgetExceeded));
        if (!std::ranges::all_of(taps, ValidTap))
            return Output::Failure(MakeError(AudioErrors::CapabilityUnavailable));
        try {
            return Output::Success(std::shared_ptr<const HrtfBank>(new HrtfBank(grid, taps)));
        } catch (const std::bad_alloc &) {
            return Output::Failure(MakeError(AudioErrors::MemoryAllocationFailed));
        }
    }

    /** @copydoc HrtfBank::Grid */
    const HrtfGrid &HrtfBank::Grid() const noexcept {
        return grid_;
    }

    /** @copydoc HrtfVoice::Prepare */
    Result<HrtfVoice> HrtfVoice::Prepare(const SpatialVoiceRequest &request, std::shared_ptr<const HrtfBank> bank,
                                         const HrtfQuality quality, const std::uint32_t smoothingFrames, const std::uint64_t productLimit) {
        if (!bank || !Compatible(request, bank->Grid(), quality) || !smoothingFrames || smoothingFrames > MaximumAudioCallbackFrames)
            return Result<HrtfVoice>::Failure(MakeError(AudioErrors::CapabilityUnavailable));
        const auto frames = request.conversion.maximumOutputFrames;
        if (sizeof(HrtfVoice) > request.maximumStateBytes || bank->Grid().taps * (16ULL + 6ULL * frames) > productLimit)
            return Result<HrtfVoice>::Failure(MakeError(AudioErrors::MemoryBudgetExceeded));
        HrtfVoice voice;
        voice.bank_ = std::move(bank);
        voice.maximumFrames_ = frames;
        voice.smoothing_ = smoothingFrames;
        return Result<HrtfVoice>::Success(std::move(voice));
    }

    /** @brief Periodic azimuth interpolation and clamped elevation in the pinned measurement grid. */
    void HrtfVoice::Aim(HrtfDirection direction) noexcept {
        const auto &grid = bank_->grid_;
        // Equivalent grid coordinates must not restart a ramp at a block boundary.
        if (direction.azimuth == -180.0F)
            direction.azimuth = 180.0F;
        if (grid.elevations == 1)
            direction.elevation = 0.0F;
        if (initialized_ && direction == direction_)
            return;
        const double x = (direction.azimuth < 0 ? direction.azimuth + 360.0 : direction.azimuth) * grid.azimuths / 360.0;
        const double y = (direction.elevation + 90.0) * (grid.elevations - 1) / 180.0;
        const auto column = static_cast<std::uint32_t>(x);
        const auto row = static_cast<std::uint32_t>(y);
        const auto next = std::min(row + 1, grid.elevations - 1);
        for (std::uint32_t i = 0; i < grid.taps; ++i) {
            for (std::size_t ear = 0; ear < 2; ++ear) {
                const auto ring = [&](const std::uint32_t r) {
                    const auto tap = [&](const std::uint32_t c) {
                        return bank_->taps_[(r * grid.azimuths + c % grid.azimuths) * grid.taps + i][ear];
                    };
                    return std::lerp(tap(column), tap(column + 1), x - column);
                };
                target_[i][ear] = static_cast<float>(std::lerp(ring(row), ring(next), y - row));
            }
        }
        direction_ = direction;
        remaining_ = initialized_ ? smoothing_ : 0;
        if (!initialized_)
            std::copy_n(target_.begin(), grid.taps, current_.begin());
        initialized_ = true;
    }

    /** @copydoc HrtfVoice::Process */
    HrtfResult HrtfVoice::Process(const AudioPlanarBlockView &input, AudioPlanarBlockView &output, const HrtfDirection direction) noexcept {
        if (!bank_ || !(std::abs(direction.azimuth) <= 180 && std::abs(direction.elevation) <= 90) ||
            !ValidateAudioPlanarBlock(input, bank_->mono_) || !ValidateAudioPlanarBlock(output, bank_->stereo_) || !input.validFrames ||
            input.validFrames > maximumFrames_ || input.validFrames > output.capacityFrames ||
            DspDetail::Overlaps(output, input.planes[0], input.capacityFrames * sizeof(float)))
            return {};
        Aim(direction);
        HrtfResult result{true};
        const auto taps = bank_->grid_.taps;
        for (std::uint32_t f = 0; f < input.validFrames; ++f) {
            ring_[cursor_] = Canonical(input.planes[0][f], result.sanitizedSamples);
            auto index = cursor_;
            std::array<double, 2> sum{};
            for (std::uint32_t i = 0; i < taps; ++i) {
                for (std::size_t ear = 0; ear < 2; ++ear) {
                    auto &gain = current_[i][ear];
                    if (remaining_)
                        gain = std::lerp(gain, target_[i][ear], 1.0F / static_cast<float>(remaining_));
                    sum[ear] += static_cast<double>(ring_[index]) * gain;
                }
                index = index ? index - 1 : taps - 1;
            }
            if (remaining_)
                --remaining_;
            if (++cursor_ == taps)
                cursor_ = 0;
            for (std::size_t ear = 0; ear < 2; ++ear)
                output.planes[ear][f] = Canonical(sum[ear], result.sanitizedSamples);
        }
        output.validFrames = input.validFrames;
        return result;
    }

    /** @copydoc HrtfVoice::Reset */
    void HrtfVoice::Reset() noexcept {
        ring_.fill(0);
        initialized_ = false;
        remaining_ = cursor_ = 0;
    }
}  // namespace Horo::Audio
