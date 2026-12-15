#include "AllocationProbe.h"
#include "AudioReferenceSignal.h"
#include "Horo/Audio/AmbisonicDecoder.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace Horo::Audio {
    namespace {
        using enum AudioSpeakerPreset;
        constexpr std::uint32_t Rate = 48'000;
        constexpr std::uint32_t Frames = 32;
        constexpr double Tolerance = 2e-6;
        constexpr float Front = std::numbers::sqrt3_v<float> / 4.0F;

        AmbisonicDecodeRequest Request(const AudioSpeakerPreset preset = Stereo) {
            AudioChannelLayout field{AudioLayoutKind::Ambisonic,
                                     {AudioAmbisonicChannel{0}, AudioAmbisonicChannel{1}, AudioAmbisonicChannel{2},
                                      AudioAmbisonicChannel{3}},
                                     AmbisonicDescriptor{1}};
            return {AmbisonicConvention::AcnSn3d, {Rate, std::move(field)}, {Rate, MakeAudioSpeakerLayout(preset)}, {}, Frames};
        }

        struct Block final {
            alignas(64) std::array<std::array<float, Frames>, 8> samples{};
            std::array<float *, 8> planes{};
            AudioPlanarBlockView view;

            explicit Block(const AudioProcessingFormat &format) {
                const auto count = format.layout.orderedChannels.size();
                for (std::size_t channel = 0; channel < count; ++channel)
                    planes[channel] = samples[channel].data();
                view = {ViewAudioChannelLayout(format.layout), format.sampleRate, std::span(planes).first(count), Frames, Frames};
            }
        };

        TEST_CASE("AmbiX impulses identify speaker roles in permuted layouts and leave LFE silent", "[audio][dsp][ambisonic]") {
            using Row = std::array<float, 4>;
            const std::array<Row, 8> reference{{{0.5F, 0.25F, 0, Front},
                                                {0.5F, -0.25F, 0, Front},
                                                {0.5F, 0, 0, 0.5F},
                                                {},
                                                {0.5F, 0.5F, 0, 0},
                                                {0.5F, -0.5F, 0, 0},
                                                {0.5F, 0.25F, 0, -Front},
                                                {0.5F, -0.25F, 0, -Front}}};
            for (const auto preset : {Mono, Stereo, FivePointOne, SevenPointOne}) {
                CAPTURE(preset);
                auto request = Request(preset);
                std::ranges::reverse(request.output.layout.orderedChannels);
                auto prepared = AmbisonicDecoder::CreateSpeakers(request);
                REQUIRE(prepared.HasValue());
                auto decoder = std::move(prepared).Value();
                REQUIRE(decoder.TailFrames() == 0);
                Block input(request.input);
                Block output(request.output);
                for (std::size_t i = 0; i < 4; ++i)
                    Tests::AudioReference::Impulse(input.samples[i], i);
                for (auto &plane : output.samples)
                    plane.fill(-9.0F);
                input.view.validFrames = 5;
                const auto before = Tests::AllocationProbe::Count();
                const auto result = decoder.Process(input.view, output.view);
                const auto after = Tests::AllocationProbe::Count();
                REQUIRE(after == before);
                REQUIRE(result.accepted);
                REQUIRE(result.sanitizedSamples == 0);
                REQUIRE(result.processedFrames == 5);
                REQUIRE(output.view.validFrames == 5);
                for (std::size_t i = 0; i < output.view.planes.size(); ++i) {
                    const auto canonical = output.view.planes.size() - i - 1;
                    Row expected = reference[canonical];
                    if (preset == Mono)
                        expected = {1, 0, 0, 0};
                    if (preset == FivePointOne && canonical >= 4)
                        expected = {0.5F, canonical == 4 ? 0.46984631F : -0.46984631F, 0, -0.17101007F};
                    Tests::AudioReference::RequireSamples(std::span(output.samples[i]).first<4>(), expected, {Tolerance, Tolerance});
                    REQUIRE(output.samples[i][4] == 0.0F);
                    REQUIRE_FALSE(std::signbit(output.samples[i][4]));
                    REQUIRE(output.samples[i][5] == -9.0F);
                }
            }
        }

        TEST_CASE("AmbiX 7.1 sides reject front signals without losing omnidirectional content", "[audio][dsp][ambisonic]") {
            const auto request = Request(SevenPointOne);
            auto prepared = AmbisonicDecoder::CreateSpeakers(request);
            REQUIRE(prepared.HasValue());
            auto decoder = std::move(prepared).Value();
            Block input(request.input);
            Block output(request.output);
            input.view.validFrames = 2;
            // Pure front is orthogonal to both sides. A small W signal must survive even a large X component.
            input.samples[3][0] = 1.0F;
            input.samples[3][1] = 0x1p60F;
            input.samples[0][1] = 0.5F;
            const auto result = decoder.Process(input.view, output.view);
            REQUIRE(result.accepted);
            REQUIRE(result.sanitizedSamples == 0);
            for (const auto side : {4, 5}) {
                CHECK(output.samples[side][0] == 0.0F);
                CHECK(output.samples[side][1] == 0.25F);
            }
        }

        TEST_CASE("World front moves right on listener yaw and world up moves forward on pitch", "[audio][dsp][ambisonic]") {
            const auto request = Request();
            auto prepared = AmbisonicDecoder::CreateSpeakers(request);
            REQUIRE(prepared.HasValue());
            auto decoder = std::move(prepared).Value();
            Block input(request.input);
            Block output(request.output);
            input.samples[0][0] = 1.0F;
            input.samples[3][1] = 1.0F;
            input.samples[2][2] = 1.0F;
            REQUIRE(decoder.SetListenerOrientation(Math::Quaternion::FromAxisAngle({0, 1, 0}, Math::Pi / 2)));
            REQUIRE_FALSE(decoder.SetListenerOrientation({0, 0, 0, 0}));
            REQUIRE(decoder.Process(input.view, output.view).accepted);
            REQUIRE(output.samples[0][0] == 0.5F);
            REQUIRE(output.samples[0][1] == Catch::Approx(-0.25).margin(Tolerance));
            REQUIRE(output.samples[1][1] == Catch::Approx(0.25).margin(Tolerance));
            REQUIRE(decoder.SetListenerOrientation(Math::Quaternion::FromAxisAngle({1, 0, 0}, Math::Pi / 2)));
            REQUIRE(decoder.Process(input.view, output.view).accepted);
            REQUIRE(output.samples[0][0] == 0.5F);
            REQUIRE(output.samples[0][2] == Catch::Approx(Front).margin(Tolerance));
            REQUIRE(output.samples[1][2] == Catch::Approx(Front).margin(Tolerance));
        }

        TEST_CASE("Binaural FIR preserves copied ear taps across blocks and reset drops the tail", "[audio][dsp][ambisonic]") {
            auto request = Request();
            std::ranges::reverse(request.output.layout.orderedChannels);
            std::array<AmbisonicBinauralTap, 3> taps{};
            taps[0].left[0] = 0.5F;
            taps[1].right[1] = 0.75F;
            taps[2].left[2] = -0.25F;
            taps[2].right[3] = 1.0F;
            auto prepared = AmbisonicDecoder::CreateBinaural(request, Rate, taps);
            REQUIRE(prepared.HasValue());
            auto decoder = std::move(prepared).Value();
            taps.fill({});
            REQUIRE(decoder.TailFrames() == 2);
            Block input(request.input);
            Block output(request.output);
            for (auto &plane : input.samples)
                plane[Frames - 1] = 1.0F;
            const auto before = Tests::AllocationProbe::Count();
            const auto result = decoder.Process(input.view, output.view);
            const auto after = Tests::AllocationProbe::Count();
            REQUIRE(after == before);
            REQUIRE(result.accepted);
            REQUIRE(output.samples[1].back() == 0.5F);
            REQUIRE(output.samples[0].back() == 0.0F);
            input.view.validFrames = decoder.TailFrames();
            REQUIRE(decoder.Process(input.view, output.view).accepted);
            REQUIRE(output.samples[0][0] == 0.75F);
            REQUIRE(output.samples[0][1] == 1.0F);
            REQUIRE(output.samples[1][1] == -0.25F);
            input.view.validFrames = Frames;
            REQUIRE(decoder.Process(input.view, output.view).accepted);
            decoder.Reset();
            input.view.validFrames = decoder.TailFrames();
            REQUIRE(decoder.Process(input.view, output.view).accepted);
            REQUIRE(output.samples[0][0] == 0.0F);
            REQUIRE(output.samples[0][1] == 0.0F);
            REQUIRE(output.samples[1][1] == 0.0F);
        }

        TEST_CASE("Longest binaural delay drains at the exact final frame with the original field orientation", "[audio][dsp][ambisonic]") {
            auto request = Request();
            request.listenerOrientation = Math::Quaternion::FromAxisAngle({0, 1, 0}, Math::Pi / 2);
            std::array<AmbisonicBinauralTap, AmbisonicDecoder::MaximumTaps> taps{};
            taps.back().left[1] = 1.0F;
            auto prepared = AmbisonicDecoder::CreateBinaural(request, Rate, taps);
            REQUIRE(prepared.HasValue());
            auto decoder = std::move(prepared).Value();
            REQUIRE(decoder.TailFrames() == 127);
            Block input(request.input);
            Block output(request.output);
            input.samples[3][0] = 1.0F;
            for (std::size_t offset = 0; offset < taps.size(); offset += Frames) {
                REQUIRE(decoder.Process(input.view, output.view).accepted);
                std::array<float, Frames> expected{};
                if (offset + Frames == taps.size())
                    expected.back() = -1.0F;
                Tests::AudioReference::RequireSamples(output.samples[0], expected, {Tolerance, Tolerance});
                input.samples[3][0] = 0.0F;
                REQUIRE(decoder.SetListenerOrientation({}));
            }
        }

        TEST_CASE("Decoder rejects ambiguous conventions, metadata and unsupported filters before rendering", "[audio][dsp][ambisonic]") {
            auto request = Request();
            for (const auto convention : {AmbisonicConvention::Unspecified, AmbisonicConvention::FuMa, AmbisonicConvention::AcnN3d}) {
                request.convention = convention;
                REQUIRE(AmbisonicDecoder::CreateSpeakers(request).HasError());
            }
            request = Request();
            request.input.layout.ambisonic->order = 2;
            REQUIRE(AmbisonicDecoder::CreateSpeakers(request).HasError());
            request = Request();
            std::ranges::reverse(request.input.layout.orderedChannels);
            REQUIRE(AmbisonicDecoder::CreateSpeakers(request).HasError());
            request = Request();
            request.input.layout = MakeAudioSpeakerLayout(Quad);
            REQUIRE(AmbisonicDecoder::CreateSpeakers(request).HasError());
            request = Request();
            request.output.sampleRate = 44'100;
            REQUIRE(AmbisonicDecoder::CreateSpeakers(request).HasError());
            request = Request();
            request.listenerOrientation.w = std::numeric_limits<float>::quiet_NaN();
            REQUIRE(AmbisonicDecoder::CreateSpeakers(request).HasError());

            request = Request();
            std::array<AmbisonicBinauralTap, AmbisonicDecoder::MaximumTaps + 1> taps{};
            REQUIRE(AmbisonicDecoder::CreateBinaural(request, Rate, {}).HasError());
            REQUIRE(AmbisonicDecoder::CreateBinaural(request, Rate, taps).HasError());
            const auto first = std::span(taps).first<1>();
            REQUIRE(AmbisonicDecoder::CreateBinaural(request, 44'100, first).HasError());
            REQUIRE(AmbisonicDecoder::CreateBinaural(Request(FivePointOne), Rate, first).HasError());
            taps[0].right[0] = std::numeric_limits<float>::infinity();
            REQUIRE(AmbisonicDecoder::CreateBinaural(request, Rate, first).HasError());
        }

        TEST_CASE("Invalid blocks preserve FIR history and extreme field samples never escape as nonfinite", "[audio][dsp][ambisonic]") {
            const auto request = Request();
            std::array<AmbisonicBinauralTap, 2> taps{};
            taps[1].left[0] = 2.0F;
            auto prepared = AmbisonicDecoder::CreateBinaural(request, Rate, taps);
            REQUIRE(prepared.HasValue());
            auto decoder = std::move(prepared).Value();
            Block input(request.input);
            Block output(request.output);
            input.samples[0][0] = 1.0F;
            input.view.validFrames = 1;
            REQUIRE(decoder.Process(input.view, output.view).accepted);
            output.planes[1] = input.samples[0].data();
            REQUIRE_FALSE(decoder.Process(input.view, output.view).accepted);
            output.planes[1] = output.samples[1].data();
            input.view.validFrames = 3;
            output.view.capacityFrames = 2;
            REQUIRE_FALSE(decoder.Process(input.view, output.view).accepted);
            output.view.capacityFrames = Frames;
            input.samples[0][0] = std::numeric_limits<float>::max();
            input.samples[0][1] = std::numeric_limits<float>::quiet_NaN();
            input.samples[0][2] = -std::numeric_limits<float>::denorm_min();
            const auto result = decoder.Process(input.view, output.view);
            REQUIRE(result.accepted);
            REQUIRE(result.sanitizedSamples == 2);
            REQUIRE(output.samples[0][0] == 2.0F);
            REQUIRE(output.samples[0][1] == 0.0F);
            REQUIRE(output.samples[0][2] == 0.0F);
        }
    }  // namespace
}  // namespace Horo::Audio
