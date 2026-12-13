#include "AllocationProbe.h"
#include "AudioReferenceSignal.h"
#include "Horo/Audio/SpeakerLayoutConverter.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>
#include <numbers>

namespace Horo::Audio {
    namespace {
        using enum AudioSpeakerPreset;
        constexpr std::array Presets{Mono, Stereo, FivePointOne, SevenPointOne};
        constexpr std::uint32_t Frames = 32;
        constexpr double Fold = std::numbers::sqrt2 / 2.0;
        using Row = std::array<double, 8>;
        using Matrix = std::array<Row, 8>;

        /** @brief Reference rows in canonical ADR-063 order, independent of physical plane order. */
        Matrix Reference(const AudioSpeakerPreset source, const AudioSpeakerPreset destination) {
            Matrix matrix{};
            const auto inputs = MakeAudioSpeakerLayout(source).orderedChannels.size();
            if (source == Mono) {
                if (destination == Stereo)
                    matrix[0][0] = matrix[1][0] = Fold;
                else
                    matrix[destination == Mono ? 0 : 2][0] = 1.0;
            } else if (destination == Stereo || destination == Mono) {
                const double scale = source == Stereo ? 1.0 : 1.0 / (1.0 + Fold * (source == FivePointOne ? 2 : 3));
                const double p = scale * Fold;
                matrix[0] = {scale, 0, p, 0, p, 0, p, 0};
                matrix[1] = {0, scale, p, 0, 0, p, 0, p};
                if (destination == Mono)
                    matrix[0] = {scale / 2, scale / 2, p, 0, p / 2, p / 2, p / 2, p / 2};
            } else {
                for (std::size_t channel = 0; channel < inputs; ++channel)
                    matrix[channel][channel] = 1.0;
                if (source == SevenPointOne && destination == FivePointOne) {
                    matrix[4][4] = matrix[5][5] = 1.0 / (1.0 + Fold);
                    matrix[4][6] = matrix[5][7] = Fold / (1.0 + Fold);
                }
            }
            return matrix;
        }

        struct SpeakerBlock final {
            AudioProcessingFormat format;
            alignas(64) std::array<std::array<float, Frames>, 8> samples{};
            std::array<float *, 8> planes{};
            AudioPlanarBlockView view;

            explicit SpeakerBlock(const AudioSpeakerPreset preset) : format{48'000, MakeAudioSpeakerLayout(preset)} {
                const auto channels = format.layout.orderedChannels.size();
                for (std::size_t i = 0; i < channels; ++i)
                    planes[i] = samples[i].data();
                view = {ViewAudioChannelLayout(format.layout), format.sampleRate, std::span(planes).first(channels), Frames, Frames};
            }

            void Reverse() {
                std::ranges::reverse(format.layout.orderedChannels);
                std::ranges::reverse(std::span(planes).first(view.planes.size()));
            }
        };

        TEST_CASE("All speaker layout pairs map impulses by role with explicit silent and LFE rows", "[audio][dsp][speaker]") {
            for (const auto source : Presets) {
                for (const auto destination : Presets) {
                    CAPTURE(source, destination);
                    const auto reference = Reference(source, destination);
                    SpeakerBlock input(source);
                    SpeakerBlock output(destination);
                    input.Reverse();
                    output.Reverse();
                    const auto converter = SpeakerLayoutConverter::Create(input.format, output.format);
                    REQUIRE(converter.HasValue());
                    const auto count = input.view.planes.size();
                    input.view.validFrames = static_cast<std::uint32_t>(count + 1);
                    for (std::size_t channel = 0; channel < count; ++channel)
                        Tests::AudioReference::Impulse(input.samples[channel], channel);
                    for (auto &plane : output.samples)
                        plane.fill(-9.0F);
                    const auto allocations = Tests::AllocationProbe::Count();
                    const auto result = converter.Value().Process(input.view, output.view);
                    const auto after = Tests::AllocationProbe::Count();
                    REQUIRE(after == allocations);
                    REQUIRE(result.accepted);
                    REQUIRE(result.sanitizedSamples == 0);
                    REQUIRE(result.processedFrames == count + 1);
                    REQUIRE(output.view.validFrames == count + 1);
                    for (std::size_t out = 0; out < output.view.planes.size(); ++out) {
                        for (std::size_t in = 0; in < count; ++in)
                            REQUIRE(output.samples[out][in] == Catch::Approx(reference[out][in]).margin(1e-7));
                        REQUIRE(output.samples[out][count] == 0.0F);
                        REQUIRE_FALSE(std::signbit(output.samples[out][count]));
                        REQUIRE(output.samples[out][count + 1] == -9.0F);
                    }
                }
            }
        }

        TEST_CASE("A reordered speaker source preserves canonical accumulation and physical output order", "[audio][dsp][speaker]") {
            SpeakerBlock input(FivePointOne);
            SpeakerBlock output(Stereo);
            input.samples[0][0] = 2.0F;
            input.samples[1][0] = -1.0F;
            input.samples[2][0] = 1.0e20F;
            input.samples[4][0] = -1.0e20F;
            const auto canonical = SpeakerLayoutConverter::Create(input.format, output.format);
            REQUIRE(canonical.HasValue());
            REQUIRE(canonical.Value().Process(input.view, output.view).accepted);
            const float left = output.samples[0][0];
            const float right = output.samples[1][0];
            REQUIRE(left != right);
            input.Reverse();
            const auto reordered = SpeakerLayoutConverter::Create(input.format, output.format);
            REQUIRE(reordered.HasValue());
            REQUIRE(reordered.Value().Process(input.view, output.view).accepted);
            REQUIRE(output.samples[0][0] == left);
            REQUIRE(output.samples[1][0] == right);
        }

        TEST_CASE("Every speaker fold preserves headroom and contains nonfinite or subnormal samples", "[audio][dsp][speaker]") {
            for (const auto source : Presets) {
                for (const auto destination : Presets) {
                    CAPTURE(source, destination);
                    SpeakerBlock input(source);
                    SpeakerBlock output(destination);
                    const auto converter = SpeakerLayoutConverter::Create(input.format, output.format);
                    REQUIRE(converter.HasValue());
                    for (auto &plane : input.samples) {
                        plane[0] = std::numeric_limits<float>::max();
                        plane[1] = 1.0F;
                        plane[2] = std::numeric_limits<float>::infinity();
                        plane[3] = -std::numeric_limits<float>::infinity();
                        plane[4] = std::numeric_limits<float>::quiet_NaN();
                        plane[5] = -std::numeric_limits<float>::denorm_min();
                        plane[6] = -0.0F;
                    }
                    const auto result = converter.Value().Process(input.view, output.view);
                    REQUIRE(result.accepted);
                    REQUIRE(result.sanitizedSamples == 3 * input.view.planes.size());
                    bool headroom{};
                    for (const auto *plane : output.view.planes) {
                        REQUIRE(std::isfinite(plane[0]));
                        headroom |= plane[0] > 1.0F;
                        REQUIRE(plane[1] <= 1.0F);
                        for (std::size_t i = 2; i < 7; ++i) {
                            REQUIRE(plane[i] == 0.0F);
                            REQUIRE_FALSE(std::signbit(plane[i]));
                        }
                    }
                    REQUIRE(headroom);
                }
            }
        }

        TEST_CASE("Speaker conversion rejects incomplete sets, rate changes and non-speaker roles", "[audio][dsp][speaker]") {
            const AudioProcessingFormat output{48'000, MakeAudioSpeakerLayout(Stereo)};
            auto source = output;
            source.sampleRate = 44'100;
            REQUIRE(SpeakerLayoutConverter::Create(source, output).HasError());
            source = output;
            source.layout.orderedChannels[0] = AudioSpeakerRole::BackLeft;
            REQUIRE(SpeakerLayoutConverter::Create(source, output).HasError());
            source.layout.orderedChannels[0] = AudioSpeakerRole::FrontRight;
            REQUIRE(SpeakerLayoutConverter::Create(output, source).HasError());
            source.layout = {AudioLayoutKind::Discrete, {AudioDiscreteChannel{0}, AudioDiscreteChannel{1}}, {}};
            REQUIRE(SpeakerLayoutConverter::Create(source, output).HasError());
            source.layout = {AudioLayoutKind::Ambisonic, {AudioAmbisonicChannel{0}}, AmbisonicDescriptor{0}};
            REQUIRE(SpeakerLayoutConverter::Create(output, source).HasError());
        }

        TEST_CASE("Speaker conversion rejects wrong order, short output and partial aliases before writing", "[audio][dsp][speaker]") {
            SpeakerBlock input(Stereo);
            SpeakerBlock output(Mono);
            const auto converter = SpeakerLayoutConverter::Create(input.format, output.format);
            REQUIRE(converter.HasValue());
            output.view.validFrames = 0;
            output.samples[0][0] = 9.0F;
            input.Reverse();
            REQUIRE_FALSE(converter.Value().Process(input.view, output.view).accepted);
            input.Reverse();
            output.view.capacityFrames = Frames / 2;
            REQUIRE_FALSE(converter.Value().Process(input.view, output.view).accepted);
            input.view.validFrames = Frames / 2;
            output.planes[0] = input.samples[0].data() + Frames / 2;
            REQUIRE_FALSE(converter.Value().Process(input.view, output.view).accepted);
            REQUIRE(output.view.validFrames == 0);
            REQUIRE(output.samples[0][0] == 9.0F);
            output.planes[0] = output.samples[0].data();
            input.samples[0][0] = std::numeric_limits<float>::quiet_NaN();
            input.samples[1][0] = 4.0F;
            const auto result = converter.Value().Process(input.view, output.view);
            REQUIRE(result.accepted);
            REQUIRE(result.sanitizedSamples == 1);
            REQUIRE(output.samples[0][0] == 2.0F);
        }
    }  // namespace
}  // namespace Horo::Audio
