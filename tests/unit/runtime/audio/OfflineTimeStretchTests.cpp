#include "AllocationProbe.h"
#include "AudioReferenceSignal.h"
#include "Horo/Audio/AudioErrors.h"
#include "Horo/Audio/AudioResamplerPlan.h"
#include "Horo/Audio/OfflineTimeStretch.h"

#include <algorithm>
#include <array>
#include <catch2/generators/catch_generators.hpp>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <string_view>

namespace Horo::Audio {
    namespace {
        namespace Reference = Tests::AudioReference;
        constexpr OfflineStretchBudget Budget{1ULL << 30, 4096, 1ULL << 44};
        constexpr AudioSpeakerPreset Mono = AudioSpeakerPreset::Mono;
        constexpr AudioSpeakerPreset Stereo = AudioSpeakerPreset::Stereo;

        /** @brief Measure the coherent component at a physical frequency, independent of phase. */
        double Amplitude(std::span<const float> signal, const std::uint32_t rate, const double frequency) {
            double sine = 0;
            double cosine = 0;
            for (std::size_t i = 0; i < signal.size(); ++i) {
                const double phase = 2 * std::numbers::pi * frequency * static_cast<double>(i) / rate;
                sine += signal[i] * std::sin(phase);
                cosine += signal[i] * std::cos(phase);
            }
            return 2 * std::hypot(sine, cosine) / static_cast<double>(signal.size());
        }

        /** @brief Separate aligned plane storage with space for a write guard. */
        struct alignas(64) Plane final {
            std::array<float, 24'016> samples{};

            auto Frames(std::size_t count) {
                return std::span(samples).first(count);
            }
        };

        void Rejected(const Result<OfflineTimeStretch> &result, const ErrorCodeDescriptor &error) {
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == error.code.Value());
        }
    }  // namespace

    TEST_CASE("Offline duration changes preserve pitch, stereo phase and exact endpoints", "[audio][dsp][stretch]") {
        const auto rate = GENERATE(8'000U, 44'100U, 48'000U, 96'000U);
        const auto inFrames = rate / 10;
        const auto outFrames = GENERATE_COPY(inFrames / 2, inFrames + inFrames / 3 + 7, inFrames * 2);
        CAPTURE(rate, inFrames, outFrames);
        const auto plan = OfflineTimeStretch::Prepare({rate, Stereo, inFrames, outFrames}, Budget).Value();
        const auto storage = std::make_unique<std::array<Plane, 4>>();
        auto left = storage->at(0).Frames(inFrames);
        auto right = storage->at(1).Frames(inFrames);
        auto outLeft = storage->at(2).Frames(outFrames);
        auto outRight = storage->at(3).Frames(outFrames);
        Reference::Sweep(left, rate, 440.0, 440.0);
        std::ranges::transform(left, right.begin(), [](float sample) {
            return -sample;
        });
        storage->at(2).samples[outFrames] = 9;
        const auto allocations = Tests::AllocationProbe::Count();
        const auto frees = Tests::AllocationProbe::FreeCount();
        const auto result = plan.Render({rate, left, right}, {rate, outLeft, outRight});
        const auto allocated = Tests::AllocationProbe::Count() - allocations;
        const auto released = Tests::AllocationProbe::FreeCount() - frees;
        REQUIRE(result.status == OfflineStretchStatus::Complete);
        CHECK(allocated == 0);
        CHECK(released == 0);
        CHECK(result.consumed == inFrames);
        CHECK(result.produced == outFrames);
        CHECK(storage->at(2).samples[outFrames] == 9);
        CHECK(outLeft.front() == left.front());
        CHECK(outLeft.back() == left.back());
        CHECK(std::ranges::equal(outLeft, outRight, [](float a, float b) {
            return a == -b;
        }));
        CHECK(std::ranges::all_of(outLeft, [](float sample) {
            return std::abs(sample) <= 1.0F;
        }));
        CHECK(Amplitude(outLeft, rate, 440.0) > 0.80);
        CHECK(Amplitude(outLeft, rate, 440.0 * inFrames / outFrames) < 0.16);
    }

    TEST_CASE("Offline time stretch keeps mono DC, unity and silence deterministic", "[audio][dsp][stretch]") {
        Plane source, destination;
        const auto rate = 48'000U;
        const auto input = source.Frames(4'801);
        auto output = destination.Frames(6'479);
        const auto plan = OfflineTimeStretch::Prepare({rate, Mono, 4'801, 6'479}, Budget).Value();
        for (const auto value : {0.0F, 1.75F, std::numeric_limits<float>::max()}) {
            std::ranges::fill(input, value);
            REQUIRE(plan.Render({rate, input, {}}, {rate, output, {}}).status == OfflineStretchStatus::Complete);
            CHECK(std::ranges::all_of(output, [value](float sample) {
                return sample == value;
            }));
        }
        Reference::Impulse(input, input.size() - 1);
        const auto unity = OfflineTimeStretch::Prepare({rate, Mono, 4'801, 4'801}, Budget).Value();
        output = destination.Frames(input.size());
        REQUIRE(unity.Render({rate, input, {}}, {rate, output, {}}).status == OfflineStretchStatus::Complete);
        Reference::RequireSamples(output, input, Reference::Exact);
        REQUIRE(unity.Requirements().hopFrames == 0);
        const auto one = OfflineTimeStretch::Prepare({MaximumAudioSampleRate, Mono, 1, 1}, Budget).Value();
        input.front() = -0.75F;
        REQUIRE(one.Render({MaximumAudioSampleRate, input.first(1), {}}, {MaximumAudioSampleRate, output.first(1), {}}).produced == 1);
        CHECK(output.front() == -0.75F);
    }

    TEST_CASE("Offline stretch crossfades preserve normal endpoints and emit canonical silence below them", "[audio][dsp][stretch]") {
        constexpr auto rate = 8'000U;
        constexpr auto hop = rate / 100;
        constexpr float quiet = std::numeric_limits<float>::min();
        Plane source, destination;
        auto input = source.Frames(8 * hop);
        auto output = destination.Frames(4 * hop);
        std::ranges::fill(input, quiet);
        std::ranges::fill(input.last(2 * hop), -quiet);
        const auto plan = OfflineTimeStretch::Prepare({rate, Mono, 8 * hop, 4 * hop}, Budget).Value();
        REQUIRE(plan.Render({rate, input, {}}, {rate, output, {}}).status == OfflineStretchStatus::Complete);

        // Only the final grain reverses polarity. Every interior sample of that overlap is below binary32 normal range.
        const auto overlap = output.subspan(2 * hop, hop);
        CHECK(overlap.front() == quiet);
        CHECK(overlap.back() == -quiet);
        CHECK(std::ranges::all_of(overlap.subspan(1, hop - 2), [](float value) {
            return std::fpclassify(value) == FP_ZERO && !std::signbit(value);
        }));
    }

    TEST_CASE("Offline time stretch rejects unsafe planes before changing any sample", "[audio][dsp][stretch]") {
        alignas(64) std::array<float, 8192> a{}, b{}, c{}, d{};
        c.fill(9.0F);
        d.fill(8.0F);
        const auto plan = OfflineTimeStretch::Prepare({48'000, Stereo, 3'000, 4'000}, Budget).Value();
        OfflineStretchClip<const float> input{48'000, std::span(a).first(3'000), std::span(b).first(3'000)};
        OfflineStretchClip<float> output{48'000, std::span(c).first(4'000), std::span(d).first(4'000)};
        CancellationSource stop;
        auto expected = OfflineStretchStatus::InvalidBuffer;
        SECTION("Input rate") {
            ++input.sampleRate;
        }
        SECTION("Output rate") {
            --output.sampleRate;
        }
        SECTION("Missing plane") {
            input.right = {};
        }
        SECTION("Wrong output extent") {
            output.right = output.right.first(3'999);
        }
        SECTION("Unaligned plane") {
            output.right = std::span(d).subspan(1, 4'000);
        }
        SECTION("Overlapping source planes") {
            input.right = input.monoOrLeft;
        }
        SECTION("In-place") {
            output.monoOrLeft = std::span(a).first(4'000);
        }
        SECTION("Partial cross-channel alias") {
            output.right = std::span(a).subspan(2'992, 4'000);
        }
        SECTION("Partial output overlap") {
            output.right = std::span(c).subspan(3'984, 4'000);
        }
        SECTION("Nonfinite last sample") {
            b[2'999] = std::numeric_limits<float>::quiet_NaN();
            expected = OfflineStretchStatus::NonFiniteInput;
        }
        SECTION("Cancelled") {
            stop.RequestCancellation();
            expected = OfflineStretchStatus::Cancelled;
        }
        const auto progress = plan.Render(input, output, stop.Token());
        CHECK(progress.status == expected);
        CHECK(progress.consumed == 0);
        CHECK(progress.produced == 0);
        CHECK(std::ranges::all_of(c, [](float sample) {
            return sample == 9.0F;
        }));
        CHECK(std::ranges::all_of(d, [](float sample) {
            return sample == 8.0F;
        }));
        CHECK(std::ranges::all_of(a, [](float sample) {
            return sample == 0.0F;
        }));
    }

    TEST_CASE("Offline stretch admission charges state, PCM and worst-case sample access separately", "[audio][dsp][stretch]") {
        constexpr OfflineStretchDescriptor clip{48'000, Stereo, 4'800, 9'600};
        const auto plan = OfflineTimeStretch::Prepare(clip, Budget).Value();
        const auto &cost = plan.Requirements();
        CHECK(plan.Descriptor().sampleRate == 48'000);
        CHECK(cost.hopFrames == 480);
        CHECK(cost.searchRadiusFrames == 240);
        CHECK(cost.pcmBytes == 2 * (4'800 + 9'600) * sizeof(float));
        CHECK(cost.stateBytes == sizeof(OfflineTimeStretch));
        CHECK(cost.scratchBytes == 0);
        CHECK(cost.latencyFrames == 0);
        CHECK(cost.tailFrames == 0);
        CHECK(cost.sampleAccesses == 2ULL * (14'400 + 2 * 960 + 3 * 960 * 18 + 2 * 960 * 17 * 481));
        OfflineStretchBudget exact{cost.pcmBytes, cost.stateBytes, cost.sampleAccesses};
        REQUIRE(OfflineTimeStretch::Prepare(clip, exact).HasValue());
        std::string_view dimension;
        SECTION("PCM") {
            --exact.maximumPcmBytes;
            dimension = "audio.budget.stretch_pcm_bytes";
        }
        SECTION("State") {
            --exact.maximumStateBytes;
            dimension = "audio.budget.stretch_state_bytes";
        }
        SECTION("Work") {
            --exact.maximumSampleAccesses;
            dimension = "audio.budget.stretch_sample_accesses";
        }
        const auto rejected = OfflineTimeStretch::Prepare(clip, exact);
        Rejected(rejected, AudioErrors::DspContractLimitExceeded);
        REQUIRE(rejected.ErrorValue().diagnostics.size() == 1);
        CHECK(rejected.ErrorValue().diagnostics.front().code.Value() == dimension);
    }

    TEST_CASE("The highest admitted rate keeps wide work arithmetic and a fixed output rate", "[audio][dsp][stretch]") {
        constexpr auto rate = MaximumAudioSampleRate;
        const auto largest = OfflineTimeStretch::Prepare({rate, Stereo, 1U << 23U, 1U << 24U}, Budget);
        REQUIRE(largest.HasValue());
        CHECK(largest.Value().Requirements().sampleAccesses > std::numeric_limits<std::uint32_t>::max());
        const auto plan = OfflineTimeStretch::Prepare({rate, Mono, 15'360, 16'400}, Budget).Value();
        CHECK(plan.Requirements().hopFrames == 3'840);
        Plane source, destination;
        auto input = source.Frames(15'360);
        auto output = destination.Frames(16'400);
        Reference::Sweep(input, rate, 440.0, 440.0);
        const auto result = plan.Render({rate, input, {}}, {rate, output, {}});
        REQUIRE(result.status == OfflineStretchStatus::Complete);
        CHECK(result.produced == output.size());
        CHECK(Amplitude(output, rate, 440.0) > 0.80);
    }

    TEST_CASE("Offline stretch limits leave non-unity live playback speed unavailable", "[audio][dsp][stretch]") {
        for (const auto bad : std::array<OfflineStretchDescriptor, 7>{{{7'999, Mono, 1, 1},
                                                                       {384'001, Mono, 1, 1},
                                                                       {48'000, AudioSpeakerPreset::Quad, 1, 1},
                                                                       {48'000, Stereo, 0, 0},
                                                                       {48'000, Mono, 4'000, 1'999},
                                                                       {48'000, Stereo, 4'000, 8'001},
                                                                       {48'000, Mono, UINT32_MAX, UINT32_MAX}}})
            Rejected(OfflineTimeStretch::Prepare(bad, Budget), AudioErrors::DspContractInvalid);
        Rejected(OfflineTimeStretch::Prepare({48'000, Mono, 1'919, 2'000}, Budget), AudioErrors::OperationUnsupported);
        REQUIRE(OfflineTimeStretch::Prepare({48'000, Mono, 1'920, 2'000}, Budget).HasValue());
        const AudioResamplerDescriptor request{.inputRate = 48'000,
                                               .outputRate = 48'000,
                                               .channels = 2,
                                               .maximumOutputFrames = 256,
                                               .playbackSpeed = 1.5};
        const auto live = AudioResamplerPlan::Prepare(request, {1ULL << 40, 1ULL << 30, 4096});
        REQUIRE(live.HasError());
        CHECK(live.ErrorValue().code.Value() == AudioErrors::OperationUnsupported.code.Value());
    }
}  // namespace Horo::Audio
