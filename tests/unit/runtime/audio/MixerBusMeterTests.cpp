#include "MixerTestFixture.h"

#include <numbers>

using namespace Horo::Tests::MixerFixture;

namespace {
    /** @brief Render a coherent stereo reference through the published graph, including the first swap. */
    MixerMeterReading Tone(const MixerSendTap position, const double frequency, const double phase, const std::uint32_t blockFrames,
                           const std::uint32_t intervals) {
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
                input.left[i] = input.right[i] =
                    static_cast<float>(std::sin(phase + 2 * std::numbers::pi * frequency * (offset + i) / 48000));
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

TEST_CASE("An impulse on the window edge leaves no LUFS value after a full interval of digital silence", "[audio][mixer][meter]") {
    auto profile = Profile();
    profile.meter = MixerMeterTap{IdOf<AudioBusId>(2)};
    auto plan = Plan(Asset(), 1, nullptr, profile);
    auto runtime = Runtime(profile);
    Block input, output;
    const std::array voices{Voice(*plan, input)};
    auto staging = Staging();
    const auto swap = Publish(*runtime, staging, plan);
    constexpr std::uint32_t Window = 4800;
    constexpr std::uint32_t Impulse = Window - 1;
    constexpr std::uint32_t Total = 31 * Window;
    std::array<MixerMeterReading, 31> readings{};
    std::uint32_t offset{};
    while (offset < Total) {
        const auto frames = std::min(Total - offset, offset % 2 == 0 ? 13U : 15U);
        input.Fill(0);
        if (offset <= Impulse && Impulse < offset + frames)
            input.left[Impulse - offset] = 2;
        const auto result = runtime->Render(Scope, offset ? nullptr : &swap, voices, output.View(frames));
        REQUIRE(result.status == MixerRenderStatus::Rendered);
        const auto completed = (offset + frames) / Window;
        REQUIRE(result.meter.has_value() == (completed != offset / Window));
        if (result.meter) {
            REQUIRE(result.meter->endFrame == completed * Window);
            readings[completed - 1] = *result.meter;
        }
        offset += frames;
    }
    REQUIRE(readings[0].samplePeak == 2);
    CHECK(std::abs(readings[0].rms - std::sqrt(4.0 / (2 * Window))) < 1e-12);
    CHECK(readings[3].momentaryLufs);
    CHECK(readings[29].shortTermLufs);
    CHECK(readings[4].rms == 0);
    CHECK(readings[30].samplePeak == 0);
    CAPTURE(readings[4].momentaryLufs.value_or(0), readings[30].shortTermLufs.value_or(0));
    CHECK_FALSE(readings[4].momentaryLufs);
    CHECK_FALSE(readings[30].shortTermLufs);
    ShutDown(*runtime, output);
}

TEST_CASE("A foreign epoch preserves the active meter while a DSP fault restarts its windows", "[audio][mixer][meter]") {
    auto profile = Profile();
    profile.meter = MixerMeterTap{IdOf<AudioBusId>(2)};
    Probe probe;
    Factory factory(probe);
    auto plan = Plan(Asset(true), 1, &factory, profile);
    auto runtime = Runtime(profile);
    Block input, output;
    input.Fill(1);
    const std::array voices{Voice(*plan, input)};
    auto staging = Staging();
    const auto swap = Publish(*runtime, staging, plan);
    const auto render = [&] {
        return runtime->Render(Scope, nullptr, voices, output.View());
    };

    constexpr unsigned Window = 4800;
    const auto frames = output.View().validFrames;
    REQUIRE(runtime->Render(Scope, &swap, voices, output.View()).status == MixerRenderStatus::Rendered);
    for (auto end = 2 * frames; end < 4 * Window; end += frames)
        REQUIRE(render().status == MixerRenderStatus::Rendered);

    auto foreign = Scope;
    ++foreign.epoch;
    REQUIRE(runtime->Render(foreign, nullptr, voices, output.View()).status == MixerRenderStatus::InvalidEpoch);
    const auto completed = render();
    REQUIRE(completed.meter);
    CHECK(completed.meter->endFrame == 4 * Window);
    CHECK(completed.meter->momentaryLufs);

    probe.fault = true;
    REQUIRE(render().status == MixerRenderStatus::DSPFault);
    probe.fault = false;
    input.Fill(0);
    for (auto end = frames; end < Window; end += frames)
        REQUIRE_FALSE(render().meter);
    const auto fresh = render();
    REQUIRE(fresh.meter);
    CHECK(fresh.meter->endFrame == Window);
    CHECK_FALSE(fresh.meter->momentaryLufs);
    CHECK(fresh.meter->truePeak == 0);
    ShutDown(*runtime, output);
}
