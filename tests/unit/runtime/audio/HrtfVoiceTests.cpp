#include "AllocationProbe.h"
#include "Horo/Audio/HrtfVoice.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>

namespace Horo::Audio {
    namespace {
        constexpr HrtfGrid Grid{1, 2, 48'000, 4, 1, 2};
        constexpr std::array<HrtfTap, 8> Taps{{{0.5F, 0.5F}, {}, {0, 1}, {0.25F, 0}, {0.25F, 0.25F}, {}, {1, 0}, {0, 0.25F}}};

        SpatialVoiceRequest Request() {
            return {.requested = HrtfProviderId(),
                    .required = SpatialVoiceCapability::BinauralHrtf,
                    .conversion = {AudioResamplerStage::ClipToMix, AudioResamplerQuality::Linear, 48'000, 48'000, 1, 16}};
        }

        HrtfVoice Prepare(const HrtfGrid grid = Grid, const std::span<const HrtfTap> taps = Taps) {
            auto bank = HrtfBank::Prepare(grid, taps, taps.size_bytes());
            REQUIRE(bank.HasValue());
            auto prepared = HrtfVoice::Prepare(Request(), bank.Value(), HrtfQuality::Full128, 4, 100'000);
            REQUIRE(prepared.HasValue());
            return std::move(prepared).Value();
        }

        struct Blocks final {
            AudioChannelLayout mono = MakeAudioSpeakerLayout(AudioSpeakerPreset::Mono);
            AudioChannelLayout stereo = MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo);
            alignas(64) std::array<float, 16> input{}, left{}, right{};
            std::array<float *, 1> source{input.data()};
            std::array<float *, 2> destination{left.data(), right.data()};
            AudioPlanarBlockView in{ViewAudioChannelLayout(mono), 48'000, source, 1, 16};
            AudioPlanarBlockView out{ViewAudioChannelLayout(stereo), 48'000, destination, 0, 16};
        };
    }  // namespace

    TEST_CASE("HRTF moving filters ramp across blocks and retarget continuously without callback allocation", "[audio][hrtf]") {
        auto voice = Prepare();
        Blocks blocks;
        blocks.input.fill(1);
        REQUIRE(voice.Process(blocks.in, blocks.out, {}).accepted);
        REQUIRE(blocks.left[0] == 0.5F);
        blocks.in.validFrames = 2;
        const auto allocations = Horo::Tests::AllocationProbe::Count();
        const auto frees = Horo::Tests::AllocationProbe::FreeCount();
        const auto result = voice.Process(blocks.in, blocks.out, {90, 0});
        const auto allocated = Horo::Tests::AllocationProbe::Count() - allocations;
        const auto freed = Horo::Tests::AllocationProbe::FreeCount() - frees;
        REQUIRE(result.accepted);
        REQUIRE(allocated == 0);
        REQUIRE(freed == 0);
        REQUIRE(blocks.right[0] == 0.625F);
        REQUIRE(blocks.right[1] == 0.75F);
        REQUIRE(blocks.left[1] == 0.375F);
        REQUIRE(voice.Process(blocks.in, blocks.out, {}).accepted);
        REQUIRE(blocks.right[0] == 0.6875F);
        REQUIRE(blocks.right[1] == 0.625F);
        REQUIRE(voice.Process(blocks.in, blocks.out, {}).accepted);
        REQUIRE(blocks.right[1] == 0.5F);
        REQUIRE(blocks.left[1] == 0.5F);
    }

    TEST_CASE("Equivalent HRTF directions preserve the original ramp endpoint across blocks", "[audio][hrtf]") {
        for (const auto equivalent : {HrtfDirection{-180, 0}, HrtfDirection{180, 75}}) {
            CAPTURE(equivalent.azimuth, equivalent.elevation);
            auto voice = Prepare();
            Blocks blocks;
            blocks.input.fill(1);
            REQUIRE(voice.Process(blocks.in, blocks.out, {}).accepted);
            REQUIRE(voice.Process(blocks.in, blocks.out, {180, 0}).accepted);
            REQUIRE(blocks.left[0] == 0.4375F);
            blocks.in.validFrames = 3;
            REQUIRE(voice.Process(blocks.in, blocks.out, equivalent).accepted);
            CHECK(blocks.left[0] == 0.375F);
            CHECK(blocks.left[1] == 0.3125F);
            CHECK(blocks.left[2] == 0.25F);
            CHECK(blocks.right[2] == 0.25F);
        }
    }

    TEST_CASE("HRTF interpolation wraps the seam and blends elevation using copied coefficients", "[audio][hrtf]") {
        auto grid = Grid;
        grid.elevations = 2;
        std::array<HrtfTap, 16> taps{};
        std::copy(Taps.begin(), Taps.end(), taps.begin());
        auto voice = Prepare(grid, taps);
        taps.fill({});
        Blocks blocks;
        blocks.input[0] = 1;
        REQUIRE(voice.Process(blocks.in, blocks.out, {-45, 0}).accepted);
        REQUIRE(blocks.left[0] == 0.375F);
        REQUIRE(blocks.right[0] == 0.125F);
        blocks.input[0] = 0;
        REQUIRE(voice.Process(blocks.in, blocks.out, {-45, 0}).accepted);
        REQUIRE(blocks.right[0] == 0.0625F);
        voice.Reset();
        blocks.input[0] = 1;
        REQUIRE(voice.Process(blocks.in, blocks.out, {180, -90}).accepted);
        REQUIRE(blocks.left[0] == 0.25F);
        REQUIRE(voice.Process(blocks.in, blocks.out, {-180, -90}).accepted);
        REQUIRE(blocks.left[0] == 0.25F);
    }

    TEST_CASE("HRTF rejects malformed blocks atomically and retires causal history on reset", "[audio][hrtf]") {
        auto voice = Prepare();
        Blocks blocks;
        blocks.input[0] = 1;
        blocks.left[1] = 9;
        REQUIRE(voice.Process(blocks.in, blocks.out, {90, 0}).accepted);
        REQUIRE(blocks.left[1] == 9);
        REQUIRE_FALSE(voice.Process(blocks.in, blocks.out, {NAN, 0}).accepted);
        blocks.destination[0] = blocks.input.data();
        REQUIRE_FALSE(voice.Process(blocks.in, blocks.out, {}).accepted);
        blocks.destination[0] = blocks.left.data();
        blocks.in.validFrames = 17;
        REQUIRE_FALSE(voice.Process(blocks.in, blocks.out, {}).accepted);
        REQUIRE(blocks.right[0] == 1);
        blocks.in.validFrames = 1;
        blocks.input[0] = std::numeric_limits<float>::infinity();
        REQUIRE(voice.Process(blocks.in, blocks.out, {90, 0}).sanitizedSamples == 1);
        REQUIRE(blocks.left[0] == 0.25F);
        blocks.input[0] = 1;
        REQUIRE(voice.Process(blocks.in, blocks.out, {90, 0}).accepted);
        voice.Reset();
        blocks.input[0] = 0;
        REQUIRE(voice.Process(blocks.in, blocks.out, {90, 0}).accepted);
        REQUIRE(blocks.left[0] == 0);
    }

    TEST_CASE("HRTF preflight charges exact resource limits and never weakens hard headphone requirements", "[audio][hrtf]") {
        auto taps = Taps;
        taps[0][0] = NAN;
        REQUIRE(HrtfBank::Prepare(Grid, taps, sizeof(taps)).HasError());
        REQUIRE(HrtfBank::Prepare(Grid, Taps, sizeof(Taps) - 1).HasError());
        auto bank = HrtfBank::Prepare(Grid, Taps, sizeof(Taps)).Value();
        REQUIRE(bank->Grid().revision == 2);
        auto request = Request();
        request.maximumStateBytes = sizeof(HrtfVoice);
        REQUIRE(HrtfVoice::Prepare(request, bank, HrtfQuality::Compact32, 1, 224).HasValue());
        REQUIRE(HrtfVoice::Prepare(request, bank, HrtfQuality::Compact32, 1, 223).HasError());
        REQUIRE(HrtfVoice::Prepare(request, bank, HrtfQuality::Compact32, 0, 224).HasError());
        --request.maximumStateBytes;
        REQUIRE(HrtfVoice::Prepare(request, bank, HrtfQuality::Full128, 1, 224).HasError());
        request = Request();
        request.policy = SpatialVoicePolicy::AllowCoreStereoFallback;
        REQUIRE_FALSE(SpatialVoicePlan::Preflight(request).HasValue());
        request.required = SpatialVoiceCapability::StereoPanning;
        REQUIRE(SpatialVoicePlan::Preflight(request).Value().Descriptor().fallback);
        request.conversion.inputRate = 44'100;
        REQUIRE(HrtfVoice::Prepare(request, bank, HrtfQuality::Full128, 1, 224).HasError());
    }

    TEST_CASE("Full HRTF tier drains its last tap once and compact voices reject it", "[audio][hrtf]") {
        std::array<HrtfTap, 256> taps{};
        taps[127] = {0.25F, -0.5F};
        const HrtfGrid grid{4, 3, 48'000, 2, 1, 128};
        const auto bank = HrtfBank::Prepare(grid, taps, sizeof(taps)).Value();
        REQUIRE(HrtfVoice::Prepare(Request(), bank, HrtfQuality::Compact32, 4, 100'000).HasError());
        auto voice = Prepare(grid, taps);
        Blocks blocks;
        blocks.input[0] = 1;
        blocks.in.validFrames = 16;
        for (std::size_t block = 0; block < 16; ++block) {
            REQUIRE(voice.Process(blocks.in, blocks.out, {}).accepted);
            blocks.input[0] = 0;
            for (std::size_t i = 0; i < 16; ++i) {
                const bool finalTap = block * 16 + i == 127;
                REQUIRE(blocks.left[i] == (finalTap ? 0.25F : 0));
                REQUIRE(blocks.right[i] == (finalTap ? -0.5F : 0));
            }
        }
    }
}  // namespace Horo::Audio
