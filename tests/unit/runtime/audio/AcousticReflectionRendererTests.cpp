#include "AllocationProbe.h"
#include "Horo/Audio/AcousticReflectionRenderer.h"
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
        constexpr std::uint32_t Rate = 8'192;
        constexpr std::uint32_t Frames = 32;
        constexpr AcousticReflectionProfile Profile{.sampleRate = Rate, .maximumFrames = Frames};

        struct Block final {
            alignas(64) std::array<std::array<float, Frames>, 4> samples{};
            std::array<float *, 4> planes{};
            AudioPlanarBlockView view;

            explicit Block(const AudioProcessingFormat &format) {
                const auto count = format.layout.orderedChannels.size();
                for (std::size_t channel = 0; channel < count; ++channel)
                    planes[channel] = samples[channel].data();
                view = {ViewAudioChannelLayout(format.layout), format.sampleRate, std::span(planes).first(count), Frames, Frames};
            }
        };

        AcousticReflectionResult Render(AcousticReflectionRenderer &renderer, Block &mono, Block &field) {
            const auto before = Tests::AllocationProbe::Count();
            const auto frees = Tests::AllocationProbe::FreeCount();
            const auto result = renderer.Process(mono.view, field.view);
            const auto after = Tests::AllocationProbe::Count();
            const auto released = Tests::AllocationProbe::FreeCount();
            REQUIRE(before == after);
            REQUIRE(frees == released);
            REQUIRE(result.accepted);
            REQUIRE(result.processedFrames == mono.view.validFrames);
            REQUIRE(field.view.validFrames == mono.view.validFrames);
            return result;
        }

        TEST_CASE("Fractional early arrivals and partially diffuse late energy decode in listener space", "[audio][dsp][reflection]") {
            AudioAcousticPathSet paths;
            paths.count = 3;
            paths.paths[0] = {0.5F / Rate, {1, 1, 1}, {0, 0, -1}};
            paths.paths[1] = {2.0F / Rate, {1, 1, 1}, {-1, 0, 0}};
            paths.paths[2] = {3.0F / Rate, {1, 1, 1}, {0, 1, 0}};
            auto profile = Profile;
            profile.earlySeconds = 2.0F / Rate;
            profile.lateGain = 0.5F;
            profile.lateDirectionality = 0.25F;
            auto prepared = AcousticReflectionRenderer::Create(paths, profile);
            REQUIRE(prepared.HasValue());
            auto renderer = std::move(prepared).Value();
            paths = {};
            REQUIRE(renderer.Cost().earlyPaths == 2);
            REQUIRE(renderer.Cost().latePaths == 1);
            REQUIRE(renderer.Cost().tailFrames == 3);
            REQUIRE(renderer.Cost().LatencyFrames == 0);
            REQUIRE(renderer.Cost().ScratchBytes == 0);
            Block mono(renderer.InputFormat());
            Block field(renderer.OutputFormat());
            mono.samples[0][0] = 1;
            mono.view.validFrames = 8;
            field.samples[0][8] = -9;
            REQUIRE(Render(renderer, mono, field).remainingTailFrames == 0);
            REQUIRE(field.samples[0][8] == -9);
            REQUIRE(field.samples[0][0] == 0.5F);
            REQUIRE(field.samples[0][1] == 0.5F);
            REQUIRE(field.samples[3][0] == 0.5F);
            REQUIRE(field.samples[3][1] == 0.5F);
            REQUIRE(field.samples[1][2] == 1);
            REQUIRE(field.samples[2][3] == 0.125F);

            AmbisonicDecodeRequest request{AmbisonicConvention::AcnSn3d,
                                           renderer.OutputFormat(),
                                           {Rate, MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo)},
                                           {},
                                           Frames};
            auto decoder = AmbisonicDecoder::CreateSpeakers(request);
            REQUIRE(decoder.HasValue());
            Block stereo(request.output);
            auto speakers = std::move(decoder).Value();
            REQUIRE(speakers.Process(field.view, stereo.view).accepted);
            REQUIRE(stereo.samples[0][2] == Catch::Approx(0.75F));
            REQUIRE(stereo.samples[1][2] == Catch::Approx(0.25F));
            REQUIRE(stereo.samples[0][3] == Catch::Approx(0.25F));
            REQUIRE(stereo.samples[1][3] == Catch::Approx(0.25F));
        }

        TEST_CASE("Complementary pressure bands reconstruct the impulse and drain on time", "[audio][dsp][reflection]") {
            AudioAcousticPathSet paths;
            paths.count = 3;
            paths.paths[0] = {0, {1, 0, 0}, {0, 0, -1}};
            paths.paths[1] = {0, {0, 1, 0}, {-1, 0, 0}};
            paths.paths[2] = {0, {0, 0, 1}, {0, 1, 0}};
            auto prepared = AcousticReflectionRenderer::Create(paths, Profile);
            REQUIRE(prepared.HasValue());
            auto renderer = std::move(prepared).Value();
            Block mono(renderer.InputFormat());
            Block field(renderer.OutputFormat());
            mono.samples[0][0] = 1;
            const double slow = std::exp(-2 * std::numbers::pi * 250 / Rate);
            const double fast = std::exp(-2 * std::numbers::pi * 0.45);
            REQUIRE(renderer.Cost().tailFrames == 84);
            for (std::uint32_t start = 0; start < 96; start += Frames) {
                const auto result = Render(renderer, mono, field);
                REQUIRE(result.remainingTailFrames == (start == 64 ? 0 : 85 - start - Frames));
                mono.samples[0][0] = 0;
                for (std::uint32_t frame = 0; frame < Frames; ++frame) {
                    const auto time = start + frame;
                    const double dry = time == 0 ? 1 : 0;
                    const double low = time <= 84 ? (1 - slow) * std::pow(slow, time) : 0;
                    const double upper = time <= 84 ? (1 - fast) * std::pow(fast, time) : 0;
                    REQUIRE(field.samples[0][frame] == Catch::Approx(dry).margin(1e-14));
                    REQUIRE(field.samples[3][frame] == Catch::Approx(low).margin(1e-14));
                    REQUIRE(field.samples[1][frame] == Catch::Approx(upper - low).margin(1e-14));
                    REQUIRE(field.samples[2][frame] == Catch::Approx(dry - upper).margin(1e-14));
                }
            }

            auto profile = Profile;
            profile.quality = AcousticReflectionQuality::Broadband;
            auto broadband = AcousticReflectionRenderer::Create(paths, profile);
            REQUIRE(broadband.HasValue());
            REQUIRE(broadband.Value().Cost().operationsPerFrame < renderer.Cost().operationsPerFrame);
            mono.samples[0][0] = 1;
            auto cheap = std::move(broadband).Value();
            REQUIRE(Render(cheap, mono, field).remainingTailFrames == 0);
            REQUIRE(field.samples[0][0] == 1);
            REQUIRE(field.samples[1][0] == 1);
            REQUIRE(field.samples[2][0] == 0);
            REQUIRE(field.samples[3][0] == 0);
        }

        TEST_CASE("Quiet low-band reflections accumulate across short blocks before reaching normal output", "[audio][dsp][reflection]") {
            AudioAcousticPathSet paths;
            paths.count = 1;
            paths.paths[0] = {0, {1, 0, 0}, {0, 0, -1}};
            auto renderer = AcousticReflectionRenderer::Create(paths, Profile).Value();
            Block mono(renderer.InputFormat());
            Block field(renderer.OutputFormat());
            constexpr float level = 2 * std::numeric_limits<float>::min();
            mono.samples[0].fill(level);

            // The first three responses are below binary32 normal range. Their history still drives the fourth.
            mono.view.validFrames = 3;
            CHECK(Render(renderer, mono, field).remainingTailFrames == renderer.Cost().tailFrames);
            CHECK(field.samples[0][2] == 0.0F);
            mono.view.validFrames = 5;
            CHECK(Render(renderer, mono, field).sanitizedSamples == 0);
            const double pole = std::exp(-2 * std::numbers::pi * 250 / Rate);
            for (std::uint32_t frame = 0; frame < mono.view.validFrames; ++frame) {
                const double expected = 1.0 - std::pow(pole, frame + 4);
                CHECK(field.samples[0][frame] / level == Catch::Approx(expected).margin(1e-7));
                CHECK(field.samples[3][frame] == field.samples[0][frame]);
            }
        }

        TEST_CASE("Full path count and maximum delay require the declared resources without truncation", "[audio][dsp][reflection]") {
            AudioAcousticPathSet paths;
            paths.count = paths.paths.size();
            paths.paths.fill({2, {0.5F, 0.5F, 0.5F}, {0, 0, -1}});
            auto profile = Profile;
            profile.lateDirectionality = 1;
            auto prepared = AcousticReflectionRenderer::Create(paths, profile);
            REQUIRE(prepared.HasValue());
            auto renderer = std::move(prepared).Value();
            const auto &cost = renderer.Cost();
            REQUIRE(cost.tailFrames == 2 * Rate);
            profile.maximumTailFrames = cost.tailFrames;
            profile.maximumStateBytes = cost.stateBytes;
            profile.maximumOperationsPerFrame = cost.operationsPerFrame;
            REQUIRE(AcousticReflectionRenderer::Create(paths, profile).HasValue());
            auto limit = profile;
            --limit.maximumStateBytes;
            REQUIRE_FALSE(AcousticReflectionRenderer::Create(paths, limit).HasValue());
            limit = profile;
            --limit.maximumTailFrames;
            REQUIRE_FALSE(AcousticReflectionRenderer::Create(paths, limit).HasValue());
            limit = profile;
            --limit.maximumOperationsPerFrame;
            REQUIRE_FALSE(AcousticReflectionRenderer::Create(paths, limit).HasValue());

            Block mono(renderer.InputFormat());
            Block field(renderer.OutputFormat());
            mono.samples[0][0] = 1;
            mono.samples[0][1] = -1;
            for (std::uint32_t time = 0; time < 2 * Rate; time += Frames) {
                const auto result = Render(renderer, mono, field);
                REQUIRE(result.remainingTailFrames == 2 * Rate + 2 - time - Frames);
                REQUIRE(std::ranges::all_of(field.samples[0], [](float sample) {
                    return sample == 0;
                }));
                mono.samples[0].fill(0);
            }
            REQUIRE(Render(renderer, mono, field).remainingTailFrames == 0);
            REQUIRE(field.samples[0][0] == 4);
            REQUIRE(field.samples[3][0] == 4);
            REQUIRE(field.samples[0][1] == -4);
            REQUIRE(field.samples[3][1] == -4);
        }

        TEST_CASE("Rejected blocks preserve pending reflections and reset invalidates all stale taps", "[audio][dsp][reflection]") {
            AudioAcousticPathSet paths;
            paths.count = 1;
            paths.paths[0] = {3.0F / Rate, {1, 1, 1}, {0, 0, -1}};
            auto profile = Profile;
            profile.maximumFrames = 8;
            auto prepared = AcousticReflectionRenderer::Create(paths, profile);
            REQUIRE(prepared.HasValue());
            auto renderer = std::move(prepared).Value();
            Block mono(renderer.InputFormat());
            Block field(renderer.OutputFormat());
            mono.samples[0][0] = 1;
            mono.view.validFrames = 1;
            REQUIRE(Render(renderer, mono, field).remainingTailFrames == 3);
            mono.samples[0][0] = 0;
            field.samples[0][0] = 9;
            field.planes[1] = mono.samples[0].data();
            REQUIRE_FALSE(renderer.Process(mono.view, field.view).accepted);
            field.planes[1] = field.samples[1].data();
            mono.view.validFrames = 9;
            REQUIRE_FALSE(renderer.Process(mono.view, field.view).accepted);
            REQUIRE(field.samples[0][0] == 9);
            REQUIRE(field.view.validFrames == 1);
            mono.view.validFrames = 3;
            REQUIRE(Render(renderer, mono, field).remainingTailFrames == 0);
            REQUIRE(field.samples[0][2] == 1);

            mono.samples[0][0] = -1;
            REQUIRE(Render(renderer, mono, field).remainingTailFrames == 1);
            renderer.Reset();
            mono.samples[0][0] = 0.5F;
            mono.view.validFrames = 4;
            REQUIRE(Render(renderer, mono, field).remainingTailFrames == 0);
            REQUIRE(field.samples[0][0] == 0);
            REQUIRE(field.samples[0][3] == 0.5F);
        }

        TEST_CASE("Invalid paths and wet parameters fail admission while corrupted samples remain isolated", "[audio][dsp][reflection]") {
            AudioAcousticPathSet paths;
            paths.count = 2;
            paths.paths.fill({0, {1, 1, 1}, {0, 0, -1}});
            paths.paths[1].direction.z = 0;
            REQUIRE_FALSE(AcousticReflectionRenderer::Create(paths, Profile).HasValue());
            paths.paths[1].direction.z = -1;
            auto profile = Profile;
            profile.lateGain = std::numeric_limits<float>::quiet_NaN();
            REQUIRE_FALSE(AcousticReflectionRenderer::Create(paths, profile).HasValue());
            auto prepared = AcousticReflectionRenderer::Create(paths, Profile);
            REQUIRE(prepared.HasValue());
            auto renderer = std::move(prepared).Value();
            Block mono(renderer.InputFormat());
            Block field(renderer.OutputFormat());
            mono.samples[0] = {profile.lateGain,
                               std::numeric_limits<float>::infinity(),
                               std::numeric_limits<float>::max(),
                               std::numeric_limits<float>::denorm_min(),
                               -0.0F,
                               0.25F};
            REQUIRE(Render(renderer, mono, field).sanitizedSamples == 4);
            for (const auto &channel : field.samples)
                for (std::size_t index = 0; index < 5; ++index) {
                    REQUIRE(channel[index] == 0);
                    REQUIRE_FALSE(std::signbit(channel[index]));
                }
            REQUIRE(field.samples[0][5] == 0.5F);
        }
    }  // namespace
}  // namespace Horo::Audio
