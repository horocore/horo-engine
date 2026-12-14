#include "AllocationProbe.h"
#include "Horo/Audio/ConvolutionReverbNode.h"
#include "Horo/Audio/Internal/AudioCallbackSafetyHooks.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>

namespace Horo::Audio {
    namespace {
        using Status = AudioDSPProcessStatus;
        constexpr std::uint32_t Frames = 16;
        constexpr std::array Impulse{1.0F, 0.5F, -0.25F, 0.125F, 0.0F};

        /** @brief Stereo processing with disjoint 64-byte-aligned planes and explicit host storage. */
        struct Fixture final {
            AudioProcessingFormat format{48'000, MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo)};
            ConvolutionReverbNode node;
            alignas(64) std::array<std::byte, 2 * MaximumConvolutionReverbTaps * sizeof(float)> state{};
            alignas(64) std::array<std::byte, (MaximumConvolutionReverbTaps + Frames) * sizeof(float)> scratch{};
            alignas(64) std::array<float, 2 * Frames> input{};
            alignas(64) std::array<float, 2 * Frames> output{};
            std::array<float *, 2> sources{input.data(), input.data() + Frames};
            std::array<float *, 2> destinations{output.data(), output.data() + Frames};
            std::array<AudioDSPPortBuffer, 1> inputs{{{true, {ViewAudioChannelLayout(format.layout), 48'000, sources, Frames, Frames}}}};
            std::array<AudioDSPPortBuffer, 1> outputs{{{true, {ViewAudioChannelLayout(format.layout), 48'000, destinations, 0, Frames}}}};
            std::array<AudioDSPParameterValue, 1> parameters{{{AudioParameterId::Create(1).Value(), 1, 1, 0}}};
            AudioDSPProcessContext context{inputs, outputs, parameters, state, scratch, Frames};

            explicit Fixture(const std::span<const float> response = Impulse) : node(format, {48'000, response}, Frames, 1'000'000) {
                REQUIRE(node.Prepare({Frames, state, scratch}).HasValue());
            }

            /** @brief Assert real callback counters after leaving the instrumented scope. */
            AudioDSPProcessResult Run(const std::uint32_t frames) {
                context.frames = frames;
                std::uint32_t attempts{};
                const auto count = [](void *ctx, Safety::AudioCallbackAttempt) noexcept {
                    ++*static_cast<std::uint32_t *>(ctx);
                };
                const auto allocations = Tests::AllocationProbe::Count();
                const auto frees = Tests::AllocationProbe::FreeCount();
                AudioDSPProcessResult result;
                {
                    Safety::AudioCallbackSafetyScope scope{&attempts, count};
                    result = node.Process(context);
                }
                const auto acquired = Tests::AllocationProbe::Count() - allocations;
                const auto released = Tests::AllocationProbe::FreeCount() - frees;
                CHECK(acquired == 0);
                CHECK(released == 0);
                CHECK(attempts == 0);
                return result;
            }
        };

        TEST_CASE("Short convolution owns the impulse and preserves stereo headroom through its exact last tap", "[audio][dsp][fir]") {
            auto response = Impulse;
            Fixture f(response);
            response.fill(0);
            const auto &descriptor = f.node.Descriptor();
            CHECK(descriptor.inputs.front().format.layout == f.format.layout);
            CHECK(descriptor.outputs.front().format.layout == f.format.layout);
            CHECK_FALSE(descriptor.inPlace);
            CHECK(descriptor.latencyFrames == 0);
            CHECK(descriptor.tailFrames == 3);
            CHECK(descriptor.memory.stateBytes == 6 * sizeof(float));
            CHECK(descriptor.memory.scratchBytes == (Frames + 3) * sizeof(float));
            f.input[0] = 2;
            f.input[Frames + 1] = -1;
            f.output.fill(9);
            REQUIRE(f.Run(2).remainingTailFrames == 3);
            CHECK(f.output[0] == 2);
            CHECK(f.output[1] == 1);
            CHECK(f.output[Frames] == 0);
            CHECK(f.output[Frames + 1] == -1);
            CHECK(f.output[Frames + 2] == 9);
            f.input.fill(0);
            REQUIRE(f.Run(1).remainingTailFrames == 2);
            CHECK(f.output[0] == -0.5F);
            CHECK(f.output[Frames] == -0.5F);
            REQUIRE(f.Run(2).remainingTailFrames == 0);
            CHECK(f.output[0] == 0.25F);
            CHECK(f.output[1] == 0);
            CHECK(f.output[Frames] == 0.25F);
            CHECK(f.output[Frames + 1] == -0.125F);
            REQUIRE(f.Run(Frames).status == Status::Processed);
            CHECK(std::ranges::all_of(f.output, [](float value) {
                return value == 0 && !std::signbit(value);
            }));
        }

        TEST_CASE("Maximum FIR matches direct convolution under irregular block partitions", "[audio][dsp][fir]") {
            std::array<float, MaximumConvolutionReverbTaps> response;
            for (std::size_t tap = 0; tap < response.size(); ++tap)
                response[tap] = static_cast<float>(static_cast<int>(tap % 7) - 3) / 32.0F;
            response.back() = 0.25F;
            Fixture f(response);
            constexpr std::array blocks{1U, 15U, 3U, 16U, 7U};
            constexpr std::array source{0.25F, 1.0F, -0.5F, -0.75F, 0.125F};
            constexpr auto length = response.size() + source.size() - 1;
            std::size_t first{};
            for (std::size_t index = 0; first < length; ++index) {
                const auto frames = blocks[index % blocks.size()];
                f.input.fill(0);
                for (std::size_t i = 0; i < frames && first + i < source.size(); ++i)
                    f.input[i] = source[first + i];
                const auto result = f.Run(frames);
                REQUIRE(result.status == Status::Processed);
                CHECK(result.processedFrames == frames);
                for (std::size_t i = 0; i < frames; ++i) {
                    const auto time = first + i;
                    double expected{};
                    for (std::size_t k = 0; k < source.size() && k <= time; ++k)
                        if (time - k < response.size())
                            expected += source[k] * response[time - k];
                    CHECK(f.output[i] == expected);
                    CHECK(f.output[Frames + i] == 0);
                }
                first += frames;
                CHECK(result.remainingTailFrames == std::min(response.size() - 1, length - std::min(first, length)));
            }
        }

        TEST_CASE("Wet ramps and bypass preserve the FIR timeline until reset", "[audio][dsp][fir]") {
            constexpr std::array response{0.0F, 1.0F};
            Fixture f(response);
            f.parameters[0].value = 0;
            f.parameters[0].rampFrames = 2;
            f.input[0] = 1;
            f.input[1] = -1;
            REQUIRE(f.Run(2).remainingTailFrames == 1);
            CHECK(f.output[0] == 0.5F);
            CHECK(f.output[1] == 1);
            f.context.bypass = AudioDSPBypassMode::CopyMainInput;
            REQUIRE(f.Run(1).status == Status::Bypassed);
            CHECK(f.output[0] == 1);
            f.context.bypass = AudioDSPBypassMode::Silence;
            REQUIRE(f.Run(1).remainingTailFrames == 1);
            CHECK(f.output[0] == 0);
            f.context.bypass = AudioDSPBypassMode::Process;
            f.parameters[0].rampFrames = 0;
            REQUIRE(f.Run(1).remainingTailFrames == 1);
            CHECK(f.output[0] == -1);
            f.node.Reset();
            f.input.fill(0);
            REQUIRE(f.Run(1).remainingTailFrames == 0);
            CHECK(f.output[0] == 0);
        }

        TEST_CASE("Prepared FIR rejects aliased or shifted storage without consuming the pending tail", "[audio][dsp][fir]") {
            Fixture f;
            f.input[0] = 1;
            REQUIRE(f.Run(1).remainingTailFrames == 3);
            f.input.fill(0);
            f.output.fill(7);
            const auto previous = f.context;
            SECTION("same signal plane") {
                f.destinations[0] = f.sources[1];
            }
            SECTION("state in input") {
                f.sources[0] = reinterpret_cast<float *>(f.state.data());
            }
            SECTION("scratch in output") {
                f.destinations[0] = reinterpret_cast<float *>(f.scratch.data());
            }
            SECTION("overlapping history and scratch") {
                f.context.scratchStorage = f.state;
            }
            SECTION("foreign prepared history") {
                f.context.stateStorage = std::span{f.state}.subspan(64);
            }
            SECTION("short scratch") {
                f.context.scratchStorage = std::span{f.scratch}.first(f.node.Descriptor().memory.scratchBytes - 1);
            }
            SECTION("missing input port") {
                f.context.inputs = {};
            }
            CHECK(f.Run(1).status == Status::Rejected);
            CHECK(f.output[0] == 7);
            f.context = previous;
            f.sources[0] = f.input.data();
            f.destinations[0] = f.output.data();
            REQUIRE(f.Run(1).remainingTailFrames == 2);
            CHECK(f.output[0] == 0.5F);
        }

        TEST_CASE("FIR admission enforces declared tap, memory and scalar work limits", "[audio][dsp][fir]") {
            Fixture f;
            const auto cost = f.node.MaximumOperationsPerFrame();
            const auto memory = f.node.Descriptor().memory;
            const ConvolutionReverbSettings settings{48'000, Impulse};
            const auto state = std::span{f.state}.first(memory.stateBytes);
            const auto scratch = std::span{f.scratch}.first(memory.scratchBytes);
            ConvolutionReverbNode exact(f.format, settings, Frames, cost * Frames);
            CHECK(exact.Prepare({Frames, state, scratch}).HasValue());
            CHECK(exact.Prepare({Frames, state.first(state.size() - 1), scratch}).HasError());
            CHECK(exact.Prepare({Frames, state, f.state}).HasError());
            CHECK(exact.Prepare({Frames, state, scratch.first(scratch.size() - 1)}).HasError());
            ConvolutionReverbNode limited(f.format, settings, Frames, cost * Frames - 1);
            CHECK(limited.Prepare({Frames, state, scratch}).HasError());
            REQUIRE(limited.Prepare({Frames - 1, state, scratch}).HasValue());
            CHECK(limited.Process(f.context).status == Status::Rejected);
            f.context.frames = 1;
            CHECK(limited.Process(f.context).status == Status::Processed);
            std::array<float, MaximumConvolutionReverbTaps + 1> oversized{};
            oversized.front() = 1;
            constexpr std::array bad{std::numeric_limits<float>::quiet_NaN()};
            constexpr std::array silent{0.0F};
            for (const auto invalid : {ConvolutionReverbSettings{44'100, Impulse}, ConvolutionReverbSettings{48'000, oversized},
                                       ConvolutionReverbSettings{48'000, bad}, ConvolutionReverbSettings{48'000, silent},
                                       ConvolutionReverbSettings{48'000, {}}, ConvolutionReverbSettings{48'000, Impulse, 1.5F}}) {
                ConvolutionReverbNode rejected(f.format, invalid, Frames, cost * Frames);
                REQUIRE(rejected.Prepare({Frames, f.state, f.scratch}).HasError());
            }
        }

        TEST_CASE("Single-tap FIR faults silence both channels and normal low levels survive", "[audio][dsp][fir]") {
            constexpr std::array response{2.0F};
            Fixture f(response);
            REQUIRE(f.node.Descriptor().memory.stateBytes == 0);
            f.context.stateStorage = {};
            f.input.fill(1);
            f.output.fill(7);
            SECTION("input") {
                f.input[Frames + 1] = std::numeric_limits<float>::infinity();
                CHECK(f.Run(2).fault == AudioDSPFault::InvalidInput);
            }
            SECTION("output") {
                f.input[Frames + 1] = std::numeric_limits<float>::max();
                CHECK(f.Run(2).fault == AudioDSPFault::NonFiniteOutput);
            }
            for (const auto *plane : f.destinations) {
                CHECK(plane[0] == 0);
                CHECK(plane[1] == 0);
                CHECK(plane[2] == 7);
            }
            f.input.fill(0);
            f.input[0] = std::numeric_limits<float>::min();
            f.input[1] = -std::numeric_limits<float>::denorm_min();
            REQUIRE(f.Run(2).status == Status::Processed);
            CHECK(f.output[0] == 2 * std::numeric_limits<float>::min());
            CHECK(f.output[1] == 0);
            CHECK_FALSE(std::signbit(f.output[1]));
        }

        TEST_CASE("A mono sample fault clears prior FIR history and a rejected reprepare preserves it", "[audio][dsp][fir]") {
            const AudioProcessingFormat format{48'000, MakeAudioSpeakerLayout(AudioSpeakerPreset::Mono)};
            ConvolutionReverbNode node(format, {48'000, Impulse}, Frames, 1'000'000);
            alignas(64) std::array<std::byte, 3 * sizeof(float)> state{};
            alignas(64) std::array<std::byte, (Frames + 3) * sizeof(float)> scratch{};
            alignas(64) std::array<float, Frames> input{}, output{};
            std::array source{input.data()};
            std::array destination{output.data()};
            std::array<AudioDSPPortBuffer, 1> inputs{{{true, {ViewAudioChannelLayout(format.layout), 48'000, source, Frames, Frames}}}};
            std::array<AudioDSPPortBuffer, 1> outputs{{{true, {ViewAudioChannelLayout(format.layout), 48'000, destination, 0, Frames}}}};
            const std::array mix{AudioDSPParameterValue{AudioParameterId::Create(1).Value(), 1, 1, 0}};
            AudioDSPProcessContext context{inputs, outputs, mix, state, scratch, 1};
            CHECK(node.Process(context).status == Status::Rejected);
            REQUIRE(node.Prepare({Frames, state, scratch}).HasValue());
            input[0] = 1;
            REQUIRE(node.Process(context).remainingTailFrames == 3);
            REQUIRE(node.Prepare({Frames, state, {}}).HasError());
            input[0] = 0;
            CHECK(node.Process(context).remainingTailFrames == 2);
            CHECK(output[0] == 0.5F);
            input[0] = std::numeric_limits<float>::quiet_NaN();
            CHECK(node.Process(context).status == Status::Fault);
            input[0] = 0;
            CHECK(node.Process(context).remainingTailFrames == 0);
            CHECK(output[0] == 0);
        }
    }  // namespace
}  // namespace Horo::Audio
