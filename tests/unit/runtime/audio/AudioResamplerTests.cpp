#include "AudioReferenceSignal.h"
#include "Horo/Audio/AudioFormat.h"
#include "Horo/Audio/AudioResampler.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cmath>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <new>
#include <ranges>
#include <vector>

namespace {
    std::atomic<std::size_t> allocations{};

    void *Allocate(const std::size_t size) {
        allocations.fetch_add(1, std::memory_order_relaxed);
        if (void *memory = std::malloc(std::max(size, std::size_t{1}))) {
            return memory;
        }
        throw std::bad_alloc{};
    }
}  // namespace

void *operator new(const std::size_t size) {
    return Allocate(size);
}

void *operator new[](const std::size_t size) {
    return Allocate(size);
}

void operator delete(void *memory) noexcept {
    std::free(memory);
}

void operator delete[](void *memory) noexcept {
    std::free(memory);
}

void operator delete(void *memory, std::size_t) noexcept {
    std::free(memory);
}

void operator delete[](void *memory, std::size_t) noexcept {
    std::free(memory);
}

namespace Horo::Audio {
    namespace {
        struct alignas(64) Block {
            std::array<float, 512> values{};
        };

        namespace Reference = Tests::AudioReference;
        using Signal = std::array<std::vector<float>, 2>;  // Front left, front right.

        AudioResamplerPlan Plan(const AudioResamplerQuality quality = AudioResamplerQuality::Linear, const double pitch = 1.0,
                                const std::uint32_t inputRate = 48'000, const std::uint32_t outputRate = 48'000) {
            auto prepared = AudioResamplerPlan::Prepare({.quality = quality,
                                                         .inputRate = inputRate,
                                                         .outputRate = outputRate,
                                                         .channels = 2,
                                                         .maximumOutputFrames = 128,
                                                         .pitch = pitch},
                                                        {1ULL << 32, 1ULL << 24, 4096});
            REQUIRE(prepared.HasValue());
            return prepared.Value();
        }

        AudioResampler Create(const AudioResamplerPlan &plan, const AudioResamplerExecution execution = AudioResamplerExecution::Scalar) {
            auto result = AudioResampler::Create(plan, 32ULL << 20, execution);
            REQUIRE(result.HasValue());
            return std::move(result).Value();
        }

        Signal Render(AudioResampler &processor, const Signal &signal, const std::uint32_t inputChunk, const std::uint32_t outputChunk) {
            std::array<Block, 2> input;
            std::array<Block, 2> output;
            const std::array<std::span<const float>, 2> sources{input[0].values, input[1].values};
            const std::array<std::span<float>, 2> destinations{output[0].values, output[1].values};
            Signal rendered;
            std::size_t offset = 0;
            for (unsigned attempt = 0; attempt < 100'000; ++attempt) {
                const auto frames = static_cast<std::uint32_t>(std::min<std::size_t>(inputChunk, signal[0].size() - offset));
                std::copy_n(signal[0].begin() + static_cast<std::ptrdiff_t>(offset), frames, input[0].values.begin());
                std::copy_n(signal[1].begin() + static_cast<std::ptrdiff_t>(offset), frames, input[1].values.begin());
                const auto before = allocations.load(std::memory_order_relaxed);
                const auto result = processor.Process({sources, frames, offset + frames == signal[0].size()}, {destinations, outputChunk});
                const auto after = allocations.load(std::memory_order_relaxed);
                REQUIRE(before == after);
                REQUIRE(result.status != AudioResamplerStatus::InvalidBuffer);
                REQUIRE(result.status != AudioResamplerStatus::InvalidState);
                REQUIRE(result.sanitizedSamples == 0);
                offset += result.consumed;
                rendered[0].insert(rendered[0].end(), output[0].values.begin(), output[0].values.begin() + result.produced);
                rendered[1].insert(rendered[1].end(), output[1].values.begin(), output[1].values.begin() + result.produced);
                if (result.status == AudioResamplerStatus::Complete) {
                    REQUIRE(offset == signal[0].size());
                    return rendered;
                }
            }
            FAIL("Resampler did not finish bounded input and tail");
            return rendered;
        }

        Signal Source() {
            Signal signal;
            std::ranges::transform(std::views::iota(0U, 257U), std::back_inserter(signal[0]), [](const unsigned frame) {
                return static_cast<float>(std::sin(frame * 0.1));
            });
            std::ranges::transform(std::views::iota(0U, 257U), std::back_inserter(signal[1]), [](const unsigned frame) {
                return static_cast<float>(std::cos(frame * 0.07)) * 2.0F;
            });
            return signal;
        }

        TEST_CASE("Eight-channel fractional conversion matches four isolated stereo pairs without callback allocations",
                  "[audio][resampler][reference]") {
            const auto rate = GENERATE(44'100U, 88'200U, 176'400U);
            const auto mode = GENERATE(AudioResamplerExecution::Scalar, AudioResamplerExecution::Simd);
            if (mode == AudioResamplerExecution::Simd && !AudioResampler::SupportsSimd())
                SKIP("No compiled SIMD implementation");
            const auto quality = GENERATE(AudioResamplerQuality::Linear, AudioResamplerQuality::Sinc32, AudioResamplerQuality::Sinc64);
            CAPTURE(rate, mode, quality);
            constexpr std::uint32_t Frames = 96;
            constexpr std::size_t Channels = 8;  // 7.1 in the supplied plane order.
            auto descriptor = Plan(quality, 1.0, rate).Descriptor();
            descriptor.channels = Channels;
            const auto prepared = AudioResamplerPlan::Prepare(descriptor, {1ULL << 32, 1ULL << 24, 4096});
            REQUIRE(prepared.HasValue());
            auto multichannel = Create(prepared.Value(), mode);
            std::array<Block, Channels> source{}, output{};
            std::array<std::span<const float>, Channels> inputs;
            std::array<std::span<float>, Channels> outputs;
            for (std::size_t channel = 0; channel < Channels; ++channel) {
                for (std::size_t frame = 0; frame < source[channel].values.size(); ++frame)
                    source[channel].values[frame] = static_cast<float>(std::sin((channel + 1) * 0.019 * frame));
                inputs[channel] = source[channel].values;
                outputs[channel] = output[channel].values;
                output[channel].values[Frames] = -9.0F;
            }
            const auto before = allocations.load();
            const auto progress = multichannel.Process({inputs, 512, false}, {outputs, Frames});
            const auto allocated = allocations.load() - before;
            CHECK(allocated == 0);
            REQUIRE(progress.produced == Frames);
            CHECK(progress.sanitizedSamples == 0);
            for (std::size_t channel = 0; channel < Channels; channel += 2) {
                auto stereo = Create(Plan(quality, 1.0, rate));
                std::array<Block, 2> reference{};
                const std::array<std::span<float>, 2> pair{reference[0].values, reference[1].values};
                const auto expected = stereo.Process({std::span{inputs}.subspan(channel, 2), 512, false}, {pair, Frames});
                REQUIRE(expected.produced == Frames);
                CHECK(expected.consumed == progress.consumed);
                for (std::size_t side = 0; side < pair.size(); ++side) {
                    const auto &actual = output[channel + side].values;
                    CHECK(actual[Frames] == -9.0F);
                    for (std::size_t frame = 0; frame < Frames; ++frame) {
                        CHECK(std::abs(actual[frame] - pair[side][frame]) <= 3e-6F);
                        if (quality == AudioResamplerQuality::Linear) {
                            const auto position = frame * rate;
                            const auto index = position / descriptor.outputRate;
                            const auto fraction = static_cast<double>(position % descriptor.outputRate) / descriptor.outputRate;
                            const auto samples = inputs[channel + side];
                            const double referenceSample =
                                std::lerp(static_cast<double>(samples[index]), static_cast<double>(samples[index + 1]), fraction);
                            CHECK(std::abs(actual[frame] - referenceSample) <= 1e-7);
                        }
                    }
                }
            }
        }

        TEST_CASE("Reference metrics reject incomplete and non-finite PCM and locate the largest error", "[unit][audio][reference]") {
            const std::array<float, 4> silence{};
            auto samples = silence;
            samples[2] = -0.5F;
            const auto error = Reference::Measure(samples, silence);
            REQUIRE(error.has_value());
            CHECK(error->worst == 2);
            CHECK(error->peak == 0.5);
            CHECK(error->rms == 0.25);
            CHECK_FALSE(Reference::Measure({}, {}).has_value());
            CHECK_FALSE(Reference::Measure(samples, std::span{silence}.first(3)).has_value());
            samples[1] = std::numeric_limits<float>::quiet_NaN();
            CHECK_FALSE(Reference::Measure(samples, silence).has_value());
            samples[1] = std::numeric_limits<float>::infinity();
            CHECK_FALSE(Reference::Measure(silence, samples).has_value());
        }

        TEST_CASE("48 kHz mono reference sweep integrates frequency over time", "[unit][audio][reference]") {
            std::array<float, 4> sweep{};
            Reference::Sweep(sweep, 48'000, 0, 12'000);
            // At two frames the average frequency is 3 kHz, exactly an eighth of a cycle.
            REQUIRE(std::abs(sweep[2] - std::sqrt(0.5)) <= 1e-7);
        }

        /** @brief Equal 100 ms stereo clips sampled directly on each clock, with no resampler in the reference path. */
        Signal StereoSweep(const std::uint32_t rate) {
            Signal signal;
            for (auto &plane : signal)
                plane.resize(rate / 10);
            Reference::Sweep(signal[0], rate, 1'000, 1'000);
            Reference::Sweep(signal[1], rate, 200, 4'000);
            return signal;
        }

        TEST_CASE("Sinc64 preserves stereo tone and sweep timing across 44.1 and 48 kHz clocks", "[unit][audio][resampler][reference]") {
            const auto inputRate = GENERATE(44'100U, 48'000U);
            const auto outputRate = inputRate == 48'000 ? 44'100U : 48'000U;
            const auto stereo = MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo);
            const auto plan = Plan(AudioResamplerQuality::Sinc64, 1.0, inputRate, outputRate);
            REQUIRE(stereo.orderedChannels.size() == plan.Descriptor().channels);
            auto processor = Create(plan);
            const auto source = StereoSweep(inputRate);
            const auto expected = StereoSweep(outputRate);
            const auto actual = Render(processor, source, 37, 17);
            processor.Reset();
            const auto whole = Render(processor, source, 128, 128);
            for (std::size_t channel = 0; channel < actual.size(); ++channel) {
                CAPTURE(inputRate, outputRate, channel);
                Reference::RequireSamples(actual[channel], whole[channel], Reference::Exact);
                // Exclude the zero-padded FIR boundaries only from the analytic passband comparison.
                const std::size_t margin = plan.Taps();
                REQUIRE(actual[channel].size() >= expected[channel].size());
                REQUIRE(expected[channel].size() > 2 * margin);
                const auto frames = expected[channel].size() - 2 * margin;
                Reference::RequireSamples(std::span{actual[channel]}.subspan(margin, frames),
                                          std::span{expected[channel]}.subspan(margin, frames), {.peak = 2e-4, .rms = 5e-5});
            }
        }

        TEST_CASE("48 kHz stereo unity preserves seeded noise and partial impulse loops", "[unit][audio][resampler][reference]") {
            std::array<float, 31> period{};
            Signal source;
            for (auto &plane : source)
                plane.resize(257);
            Reference::Noise(period, 632);
            Reference::Loop(source[0], period);
            Reference::Impulse(period, 3);
            Reference::Loop(source[1], period);
            CHECK(source[0][0] != source[0][1]);
            CHECK(source[0][248] == source[0][0]);
            CHECK(source[1][251] == 1.0F);
            CHECK(source[1][252] == 0.0F);
            auto processor = Create(Plan());
            const auto actual = Render(processor, source, 19, 7);
            for (std::size_t channel = 0; channel < actual.size(); ++channel)
                Reference::RequireSamples(actual[channel], source[channel], Reference::Exact);
        }

        TEST_CASE("Stereo conversion ends exactly on a shared rate boundary including the FIR tail", "[audio][resampler][reference]") {
            const auto inputRate = GENERATE(32'000U, 44'100U, 48'000U, 96'000U);
            const auto outputRate = inputRate == 48'000 ? 44'100U : 48'000U;
            const auto quality = GENERATE(AudioResamplerQuality::Linear, AudioResamplerQuality::Sinc32, AudioResamplerQuality::Sinc64);
            const auto plan = Plan(quality, 1.0, inputRate, outputRate);
            // The final nonempty window extends taps/2 - 1 source frames past the media.
            const auto frames = inputRate / 100 - (plan.Taps() / 2 - 1);
            const Signal stereo{std::vector<float>(frames, 1.0F), std::vector<float>(frames, -0.5F)};
            auto processor = Create(plan);
            const auto split = Render(processor, stereo, 7, 13);
            processor.Reset();
            if (quality == AudioResamplerQuality::Linear)
                REQUIRE(processor.SetLinearPitch(1.0, 17));
            const auto whole = Render(processor, stereo, 128, 128);
            CAPTURE(inputRate, outputRate, plan.Taps());
            REQUIRE(split == whole);
            for (const auto &channel : whole)
                REQUIRE(channel.size() == outputRate / 100);
        }

        TEST_CASE("Streaming linear unity conversion preserves samples and channel headroom", "[unit][audio][resampler]") {
            auto processor = Create(Plan());
            const auto source = Source();
            REQUIRE(Render(processor, source, 17, 7) == source);
            processor.Reset();
            REQUIRE(Render(processor, source, 128, 128) == source);
        }

        TEST_CASE("Streaming phases tails and output are invariant to block partitioning", "[unit][audio][resampler]") {
            const auto source = Source();
            const auto quality = GENERATE(AudioResamplerQuality::Linear, AudioResamplerQuality::Sinc32, AudioResamplerQuality::Sinc64);
            const double pitch = GENERATE(0.125, 0.91875, 1.0, 2.0, 8.0);
            auto processor = Create(Plan(quality, pitch));
            const auto reference = Render(processor, source, 128, 128);
            processor.Reset();
            REQUIRE(Render(processor, source, 1, 1) == reference);
            processor.Reset();
            REQUIRE(Render(processor, source, 37, 7) == reference);
            REQUIRE(reference[0].size() == reference[1].size());
            REQUIRE(reference[0].size() <= (source[0].size() + 512) * 8);
        }

        TEST_CASE("SIMD streaming matches scalar output and keeps partition invariant state", "[unit][audio][resampler]") {
            if (!AudioResampler::SupportsSimd()) {
                REQUIRE(AudioResampler::Create(Plan(), 32ULL << 20, AudioResamplerExecution::Simd).HasError());
                return;
            }
            const auto source = Source();
            const auto quality = GENERATE(AudioResamplerQuality::Linear, AudioResamplerQuality::Sinc32, AudioResamplerQuality::Sinc64);
            const double pitch = GENERATE(0.125, 0.91875, 1.0, 2.0, 8.0);
            auto scalar = Create(Plan(quality, pitch));
            auto native = Create(Plan(quality, pitch), AudioResamplerExecution::Simd);
            const auto reference = Render(scalar, source, 128, 128);
            const auto actual = Render(native, source, 37, 7);
            native.Reset();
            REQUIRE(Render(native, source, 1, 1) == actual);
            for (std::size_t channel = 0; channel < actual.size(); ++channel)
                Reference::RequireSamples(actual[channel], reference[channel], {.peak = 3e-6, .rms = 3e-6});
        }

        TEST_CASE("Empty stream finishes without samples and reset and move preserve ownership", "[unit][audio][resampler]") {
            auto original = Create(Plan());
            REQUIRE(Render(original, {}, 1, 1)[0].empty());
            auto moved = std::move(original);
            original.Reset();
            REQUIRE(original.Process({}, {}).status == AudioResamplerStatus::InvalidState);
            moved.Reset();
            auto destination = Create(Plan());
            destination = std::move(moved);
            REQUIRE(Render(destination, Source(), 13, 5) == Source());
            REQUIRE(AudioResampler::Create(Plan(), 0).HasError());
        }

        TEST_CASE("Malformed spans overlap alignment and limits leave state and output unchanged", "[unit][audio][resampler]") {
            auto processor = Create(Plan());
            std::array<Block, 2> input;
            std::array<Block, 2> output;
            output[0].values.fill(99.0F);
            std::array<std::span<const float>, 2> sources{input[0].values, input[1].values};
            std::array<std::span<float>, 2> destinations{output[0].values, output[1].values};
            REQUIRE(processor.Process({{}, 1}, {destinations, 1}).status == AudioResamplerStatus::InvalidBuffer);
            REQUIRE(processor.Process({sources, 1}, {{}, 1}).status == AudioResamplerStatus::InvalidBuffer);
            REQUIRE(processor.Process({sources, 100'000}, {destinations, 1}).status == AudioResamplerStatus::InvalidBuffer);
            REQUIRE(processor.Process({sources, 1}, {destinations, 129}).status == AudioResamplerStatus::InvalidBuffer);
            sources[0] = std::span{input[0].values}.subspan(1);
            REQUIRE(processor.Process({sources, 1}, {destinations, 1}).status == AudioResamplerStatus::InvalidBuffer);
            sources[0] = {};
            REQUIRE(processor.Process({sources, 1}, {destinations, 1}).status == AudioResamplerStatus::InvalidBuffer);
            sources[0] = output[0].values;
            REQUIRE(processor.Process({sources, 1}, {destinations, 1}).status == AudioResamplerStatus::InvalidBuffer);
            sources[0] = input[0].values;
            destinations[1] = destinations[0];
            REQUIRE(processor.Process({sources, 1}, {destinations, 1}).status == AudioResamplerStatus::InvalidBuffer);
            REQUIRE(output[0].values[0] == 99.0F);
            REQUIRE(Render(processor, Source(), 13, 5) == Source());
        }

        TEST_CASE("Callback process and reset allocate nothing including starvation and fault sanitization", "[unit][audio][resampler]") {
            auto processor = Create(Plan());
            std::array<Block, 2> input;
            std::array<Block, 2> output;
            const std::array<std::span<const float>, 2> sources{input[0].values, input[1].values};
            const std::array<std::span<float>, 2> destinations{output[0].values, output[1].values};
            input[0].values[0] = std::numeric_limits<float>::quiet_NaN();
            input[0].values[1] = std::numeric_limits<float>::infinity();
            input[1].values[0] = std::numeric_limits<float>::denorm_min();
            input[1].values[1] = -0.0F;
            const auto before = allocations.load(std::memory_order_relaxed);
            const auto emptyOutput = processor.Process({sources, 2, true}, {destinations, 0});
            const auto starved = processor.Process({sources, 0, false}, {destinations, 128});
            const auto result = processor.Process({sources, 2, true}, {destinations, 128});
            const auto terminal = processor.Process({sources, 0, false}, {destinations, 0});
            const auto rejected = processor.Process({sources, 1, false}, {destinations, 128});
            processor.Reset();
            const auto after = allocations.load(std::memory_order_relaxed);
            REQUIRE(before == after);
            REQUIRE(emptyOutput.consumed == 0);
            REQUIRE(starved.status == AudioResamplerStatus::InputNeeded);
            REQUIRE(result.status == AudioResamplerStatus::Complete);
            REQUIRE(terminal.status == AudioResamplerStatus::Complete);
            REQUIRE(result.produced == 2);
            REQUIRE(result.sanitizedSamples == 2);
            REQUIRE(rejected.status == AudioResamplerStatus::InvalidState);
            REQUIRE(rejected.consumed == 0);
            REQUIRE(rejected.produced == 0);
            REQUIRE(rejected.sanitizedSamples == 0);
            REQUIRE(output[0].values[0] == 0.0F);
            REQUIRE_FALSE(std::signbit(output[1].values[0]));
            REQUIRE_FALSE(std::signbit(output[1].values[1]));
        }
    }  // namespace
}  // namespace Horo::Audio
