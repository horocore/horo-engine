#include "MixerTestFixture.h"

#include <numbers>

using namespace Horo::Tests::MixerFixture;

namespace {
    /** @brief Render a coherent stereo reference through the published graph, including the first swap. */
    MixerMeterReading Tone(const MixerSendTap position, const double frequency, const double phase,
                           const std::uint32_t blockFrames, const std::uint32_t intervals) {
        auto profile = Profile();
        profile.meter = MixerMeterTap{IdOf<AudioBusId>(2), position};
        auto asset = Asset();
        asset.buses[1].defaults.gainDb = -6.0206F;
        auto plan = Plan(asset, 1, nullptr, profile);
        auto runtime = Runtime(profile);
        Block input, output;
        const std::array voices{Voice(*plan, input)};
        auto staging = Staging();
        const auto swap = Publish(*runtime, staging, plan);
        MixerMeterReading last;
        const auto before = Horo::Tests::AllocationProbe::Count();
        const auto frees = Horo::Tests::AllocationProbe::FreeCount();
        bool correct = true;
        for (std::uint32_t offset = 0; offset < intervals * 4800; offset += blockFrames) {
            for (std::uint32_t i = 0; i < blockFrames; ++i)
                input.left[i] = input.right[i] = static_cast<float>(std::sin(phase + 2 * std::numbers::pi * frequency * (offset + i) / 48000));
            const auto result = runtime->Render(Scope, offset ? nullptr : &swap, voices, output.View(blockFrames));
            const auto end = offset + blockFrames;
            correct &= result.status == MixerRenderStatus::Rendered && result.meter.has_value() == (end % 4800 == 0);
            if (result.meter) {
                last = *result.meter;
                correct &= last.tap == *profile.meter && last.endFrame == end;
                if (frequency != 0.0) {
                    correct &= last.momentaryLufs.has_value() == (end >= 19200);
                    correct &= last.shortTermLufs.has_value() == (end >= 144000);
                }
            }
        }
        const auto allocations = Horo::Tests::AllocationProbe::Count() - before;
        const auto deallocations = Horo::Tests::AllocationProbe::FreeCount() - frees;
        REQUIRE(correct);
        CHECK(allocations == 0);
        CHECK(deallocations == 0);
        ShutDown(*runtime, output);
        return last;
    }
}  // namespace

TEST_CASE("Meter windows follow signal time and the selected fader tap", "[audio][mixer][meter]") {
    const auto pre = Tone(MixerSendTap::PostInsertPreFader, 1000, 0, 16, 30);
    const auto post = Tone(MixerSendTap::PostFader, 1000, 0, 8, 30);
    CHECK(std::abs(pre.samplePeak - 1.0) < 1e-6);
    CHECK(std::abs(pre.rms - std::sqrt(0.5)) < 1e-6);
    CHECK(std::abs(post.samplePeak - 0.5) < 1e-6);
    CHECK(std::abs(post.rms - std::sqrt(0.125)) < 1e-6);
    REQUIRE(pre.momentaryLufs);
    REQUIRE(post.shortTermLufs);
    CHECK(std::abs(*pre.momentaryLufs) < 0.1);
    CHECK(std::abs(*post.shortTermLufs + 6.0206) < 0.1);
}

TEST_CASE("Meter distinguishes intersample peaks from sampled values and reports silence", "[audio][mixer][meter]") {
    const auto high = Tone(MixerSendTap::PostInsertPreFader, 12000, std::numbers::pi / 4, 16, 2);
    CHECK(std::abs(high.samplePeak - std::sqrt(0.5)) < 1e-6);
    CHECK(std::abs(high.truePeak - 1.0) < 0.06);
    const auto silence = Tone(MixerSendTap::PostFader, 0, 0, 16, 30);
    CHECK(silence.truePeak == 0.0);
    CHECK(silence.rms == 0.0);
    CHECK_FALSE(silence.momentaryLufs);
    CHECK_FALSE(silence.shortTermLufs);
}

TEST_CASE("Bus metering requires a resolvable tap and admitted work and storage", "[audio][mixer][meter]") {
    auto profile = Profile();
    const auto baseline = Plan(Asset());
    profile.meter = MixerMeterTap{IdOf<AudioBusId>(2)};
    SECTION("Foreign bus") {
        profile.meter->bus = IdOf<AudioBusId>(99);
    }
    SECTION("Unsupported filter rate") {
        profile.sampleRate = 44100;
    }
    SECTION("No storage left") {
        profile.maximumStorageBytes = baseline->StorageBytes();
    }
    SECTION("No filtering work left") {
        profile.maximumSampleOperations = 10'000;
        auto unmetered = profile;
        unmetered.meter.reset();
        REQUIRE(CompileMixerGraph(Asset(), Identity(), unmetered).HasValue());
    }
    CHECK(CompileMixerGraph(Asset(), Identity(), profile).HasError());
}
