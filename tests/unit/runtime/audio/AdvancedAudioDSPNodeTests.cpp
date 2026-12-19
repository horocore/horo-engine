#include "AllocationProbe.h"
#include "Horo/Audio/AdvancedAudioDSPNode.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>
#include <numbers>

namespace Horo::Audio {
    namespace {
        constexpr std::uint32_t Frames = 96;
        constexpr double Tolerance = 2e-6;

        struct EffectFixture final {
            AudioProcessingFormat format{48'000, MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo)};
            AdvancedAudioDSPNode node;
            alignas(64) std::array<std::byte, 24'576> storage{};
            alignas(64) std::array<float, 2 * Frames> input{};
            alignas(64) std::array<float, 2 * Frames> output{};
            std::array<float *, 2> sources{input.data(), input.data() + Frames};
            std::array<float *, 2> destinations{output.data(), output.data() + Frames};
            std::array<AudioDSPPortBuffer, 1> inputs{{{true, {ViewAudioChannelLayout(format.layout), 48'000, sources, Frames, Frames}}}};
            std::array<AudioDSPPortBuffer, 1> outputs{{{true, {ViewAudioChannelLayout(format.layout), 48'000, destinations, 0, Frames}}}};
            AudioDSPProcessContext context{inputs, outputs, {}, storage, {}, Frames};

            explicit EffectFixture(const AdvancedAudioDSPSettings settings) : node(format, settings, Frames) {
                REQUIRE(node.Prepare({Frames, storage, {}}).HasValue());
            }

            std::uint32_t Run(const std::uint32_t frames = Frames) {
                context.frames = frames;
                const auto result = node.Process(context);
                REQUIRE(result.status == AudioDSPProcessStatus::Processed);
                REQUIRE(result.processedFrames == frames);
                return result.remainingTailFrames;
            }
        };

        TEST_CASE("Parametric EQ reaches its center gain and expires without channel leakage", "[audio][dsp][advanced]") {
            for (float db : {-12.0F, 0.0F, 12.0F}) {
                EffectFixture effect(ParametricEQSettings{1'000.0F, 1.0F, db});
                for (std::size_t frame = 0; frame < Frames; ++frame)
                    effect.input[frame] = static_cast<float>(std::sin(2.0 * std::numbers::pi * frame / 48.0));
                std::uint32_t remaining{};
                for (int block = 0; block < 10; ++block)
                    remaining = effect.Run();
                REQUIRE(remaining == effect.node.Descriptor().tailFrames);
                if (db == 0.0F) {
                    REQUIRE(remaining == 0);
                    REQUIRE(effect.output == effect.input);
                }
                REQUIRE(effect.output[12] == Catch::Approx(std::pow(10.0, db / 20.0)).margin(Tolerance));
                REQUIRE(effect.output[Frames + 12] == 0.0F);
                effect.input.fill(0.0F);
                while (remaining > 0) {
                    const auto frames = std::min(Frames, remaining);
                    remaining -= frames;
                    REQUIRE(effect.Run(frames) == remaining);
                }
                REQUIRE(effect.Run() == 0);
                REQUIRE(std::ranges::all_of(effect.output, [](float sample) {
                    return sample == 0.0F;
                }));
            }
        }

        TEST_CASE("Linked expander and gate distinguish below-threshold slope and smoothing", "[audio][dsp][advanced]") {
            EffectFixture expander(ExpanderSettings{0.0F, 2.0F, 0.0F, 0.0F, false});
            expander.input[0] = 0.25F;
            expander.input[Frames] = -0.5F;
            expander.input[1] = -0.25F;
            expander.input[Frames + 1] = 1.0F;
            REQUIRE(expander.Run(2) == 0);
            REQUIRE(expander.output[0] == 0.125F);
            REQUIRE(expander.output[Frames] == -0.25F);
            REQUIRE(expander.output[1] == -0.25F);
            EffectFixture gate(ExpanderSettings{0.0F, 2.0F, 1.0F, 0.0F, true});
            gate.input = expander.input;
            REQUIRE(gate.Run(2) == 0);
            REQUIRE(gate.output[0] == 0.0F);
            REQUIRE(gate.output[Frames] == 0.0F);
            REQUIRE(gate.output[Frames + 1] == Catch::Approx(1.0 - std::exp(-1.0 / 48)).margin(Tolerance));
        }

        TEST_CASE("Signed delay repeats across blocks and stops at the declared feedback deadline", "[audio][dsp][advanced]") {
            EffectFixture effect(FeedbackDelaySettings{3, -0.5F, 0.75F});
            effect.input[0] = 1.0F;
            REQUIRE(effect.Run(1) == 60);
            REQUIRE(effect.output[0] == 0.25F);
            effect.input.fill(0.0F);
            effect.context.bypass = AudioDSPBypassMode::Silence;
            REQUIRE(effect.node.Process(effect.context).remainingTailFrames == 60);
            effect.context.bypass = AudioDSPBypassMode::Process;
            REQUIRE(effect.Run() == 0);
            for (std::uint32_t index = 1; index <= Frames; ++index) {
                const double expected = index <= 60 && index % 3 == 0 ? 0.75 * std::pow(-0.5, index / 3 - 1) : 0.0;
                REQUIRE(effect.output[index - 1] == expected);
            }
            effect.input[0] = 1.0F;
            REQUIRE(effect.Run(1) == 60);
            effect.node.Reset();
            effect.input.fill(0.0F);
            REQUIRE(effect.Run() == 0);
            REQUIRE(std::ranges::all_of(effect.output, [](float sample) {
                return sample == 0.0F;
            }));
        }

        TEST_CASE("A second channel cannot extend the first channel's delay tail", "[audio][dsp][advanced]") {
            EffectFixture effect(FeedbackDelaySettings{3, -0.5F, 0.75F});
            effect.input[0] = 1.0F;
            effect.input[Frames + 60] = 1.0F;
            REQUIRE(effect.Run(61) == 60);
            REQUIRE(effect.output[60] == 0.75F * std::pow(-0.5F, 19));
            effect.input.fill(0.0F);
            REQUIRE(effect.Run(3) == 57);
            REQUIRE(effect.output[Frames + 2] == 0.75F);
            REQUIRE(effect.output[2] == 0.0F);
        }

        TEST_CASE("Filter history expires independently while the other channel remains excited", "[audio][dsp][advanced]") {
            const std::array<AdvancedAudioDSPSettings, 2> settings{ParametricEQSettings{1'000, 1, 12}, PhaserSettings{1'000, 1'000}};
            for (const auto &filter : settings) {
                EffectFixture effect(filter);
                const auto deadline = effect.node.Descriptor().tailFrames;
                effect.input[0] = 1.0F;
                std::fill_n(effect.input.data() + Frames, Frames, 1.0F);
                REQUIRE(effect.Run(1) == deadline);
                effect.input[0] = 0.0F;
                for (std::uint32_t elapsed = 0; elapsed < deadline; elapsed += Frames)
                    REQUIRE(effect.Run(std::min(Frames, deadline - elapsed)) == deadline);
                REQUIRE(effect.Run(1) == deadline);
                CHECK(effect.output[0] == 0.0F);
                CHECK(effect.output[Frames] != 0.0F);
            }
        }

        TEST_CASE("Distortion soft clips extreme samples without state or latency", "[audio][dsp][advanced]") {
            EffectFixture effect(DistortionSettings{0.0F, 1.0F});
            REQUIRE(effect.node.Descriptor().memory.stateBytes == 0);
            REQUIRE(effect.node.Prepare({Frames, {}, {}}).HasValue());
            effect.context.stateStorage = {};
            effect.input[0] = 0.5F;
            effect.input[1] = -0.5F;
            effect.input[2] = std::numeric_limits<float>::max();
            effect.input[3] = -std::numeric_limits<float>::max();
            REQUIRE(effect.Run(4) == 0);
            REQUIRE(effect.output[0] == Catch::Approx(1.0 / 3.0).margin(Tolerance));
            REQUIRE(effect.output[1] == -effect.output[0]);
            REQUIRE(effect.output[2] == 1.0F);
            REQUIRE(effect.output[3] == -1.0F);
        }

        TEST_CASE("Chorus and flanger match fractional taps across wraps and expire on silence", "[audio][dsp][advanced]") {
            for (const auto kind : {ModulatedDelayKind::Chorus, ModulatedDelayKind::Flanger}) {
                EffectFixture effect(ModulatedDelaySettings{kind, 10.0F, 1.0F, 0.0F, 1.0F});
                const bool chorus = kind == ModulatedDelayKind::Chorus;
                const auto deadline = chorus ? 1'248U : 180U;
                REQUIRE(effect.node.Descriptor().tailFrames == deadline);
                REQUIRE(effect.node.Descriptor().memory.stateBytes == 2 * (deadline * sizeof(double) + 2 * sizeof(std::uint32_t)));
                const auto signal = [](double position) {
                    return position < 0.0 ? 0.0 : std::cos(position * 0.0625);
                };
                const auto reference = [&](double position) {
                    const double index = std::floor(position);
                    return std::lerp(signal(index), signal(index + 1.0), position - index);
                };
                double maximumError{};
                bool isolated = true;
                for (std::uint32_t start = 0; start < 30 * Frames; start += Frames) {
                    for (std::uint32_t frame = 0; frame < Frames; ++frame)
                        effect.input[frame] = static_cast<float>(signal(start + frame));
                    REQUIRE(effect.Run() == deadline);
                    for (std::uint32_t frame = 0; frame < Frames; ++frame) {
                        const double index = start + frame;
                        const double wave = std::sin(2.0 * std::numbers::pi * index / 4'800.0);
                        const double center = index - (chorus ? 864.0 : 96.0);
                        const double expected = chorus ? 0.5 * (reference(center - 384 * wave) + reference(center + 384 * wave))
                                                       : reference(center - 84 * wave);
                        maximumError = std::max(maximumError, std::abs(effect.output[frame] - expected));
                        isolated = isolated && effect.output[Frames + frame] == 0.0F;
                    }
                }
                REQUIRE(maximumError < Tolerance);
                REQUIRE(isolated);
                effect.input.fill(0.0F);
                for (auto remaining = deadline; remaining > 0;) {
                    const auto frames = std::min(Frames, remaining);
                    remaining -= frames;
                    REQUIRE(effect.Run(frames) == remaining);
                }
                REQUIRE(effect.Run() == 0);
                REQUIRE(std::ranges::all_of(effect.output, [](float sample) {
                    return sample == 0.0F;
                }));
            }
        }

        TEST_CASE("Swept phaser matches the four-stage impulse response and resets its oscillator", "[audio][dsp][advanced]") {
            EffectFixture effect(PhaserSettings{500.0F, 6'000.0F, 10.0F, 1.0F});
            effect.input[0] = 1.0F;
            const auto deadline = effect.node.Descriptor().tailFrames;
            REQUIRE(deadline > 1);
            REQUIRE(effect.Run(2) == deadline - 1);
            const auto coefficient = [](double hz) {
                return std::tan(std::numbers::pi * (hz / 48'000.0 - 0.25));
            };
            const double lower = coefficient(500.0);
            const double upper = coefficient(6'000.0);
            const double first = (lower + upper) * 0.5;
            const double second = first + 0.5 * (upper - lower) * std::sin(2.0 * std::numbers::pi / 4'800);
            const double next = (1.0 - first * first) * (first + second) * (first * first + second * second);
            REQUIRE(effect.output[0] == Catch::Approx(std::pow(first, 4)).margin(Tolerance));
            REQUIRE(effect.output[1] == Catch::Approx(next).margin(Tolerance));
            const auto original = effect.output;
            effect.input.fill(0.0F);
            for (auto remaining = deadline - 1; remaining > 0;) {
                const auto frames = std::min(Frames, remaining);
                remaining -= frames;
                REQUIRE(effect.Run(frames) == remaining);
            }
            REQUIRE(effect.Run() == 0);
            REQUIRE(std::ranges::all_of(effect.output, [](float sample) {
                return sample == 0.0F;
            }));
            effect.node.Reset();
            effect.input[0] = 1.0F;
            REQUIRE(effect.Run(2) == deadline - 1);
            REQUIRE(effect.output == original);
        }

        TEST_CASE("Advanced effects reject invalid controls and unbounded timing before activation", "[audio][dsp][advanced]") {
            const AudioProcessingFormat format{48'000, MakeAudioSpeakerLayout(AudioSpeakerPreset::Mono)};
            const std::array<AdvancedAudioDSPSettings, 9> invalid{ParametricEQSettings{24'000, 1.0F, 0.0F},
                                                                  ParametricEQSettings{440, 0.0F, 0.0F},
                                                                  ExpanderSettings{.ratio = std::numeric_limits<float>::quiet_NaN()},
                                                                  FeedbackDelaySettings{0, 0.5F, 1.0F},
                                                                  FeedbackDelaySettings{96'000, 0.95F, 1.0F},
                                                                  ModulatedDelaySettings{.rateHz = 0.0F},
                                                                  DistortionSettings{.mix = -0.5F},
                                                                  PhaserSettings{.minimumHz = 3'000.0F, .maximumHz = 500.0F},
                                                                  ModulatedDelaySettings{.kind = static_cast<ModulatedDelayKind>(9)}};
            for (const auto &settings : invalid) {
                AdvancedAudioDSPNode node(format, settings);
                REQUIRE(ValidateAudioDSPNodeDescriptor(node.Descriptor()).HasError());
            }
        }

        TEST_CASE("Advanced effects enforce callback memory, alias and sample fault boundaries", "[audio][dsp][advanced]") {
            const std::array<AdvancedAudioDSPSettings, 7> settings{ParametricEQSettings{1'000, 0.5F, 6.0F},
                                                                   ExpanderSettings{},
                                                                   FeedbackDelaySettings{7, 0.2F, 0.6F},
                                                                   DistortionSettings{},
                                                                   ModulatedDelaySettings{},
                                                                   ModulatedDelaySettings{ModulatedDelayKind::Flanger},
                                                                   PhaserSettings{}};
            for (const auto &configuration : settings) {
                EffectFixture effect(configuration);
                auto &node = effect.node;
                REQUIRE(node.Descriptor().latencyFrames == 0);
                REQUIRE(node.Descriptor().memory.scratchBytes == 0);
                REQUIRE(node.MaximumOperationsPerFrame() > 0);
                const auto bytes = node.Descriptor().memory.stateBytes;
                if (bytes > 0)
                    REQUIRE(node.Prepare({Frames, std::span{effect.storage}.first(bytes - 1), {}}).HasError());
                effect.input.fill(0.001F);
                const auto before = Tests::AllocationProbe::Count();
                const auto frees = Tests::AllocationProbe::FreeCount();
                const auto result = node.Process(effect.context);
                node.Reset();
                REQUIRE(Tests::AllocationProbe::Count() == before);
                REQUIRE(Tests::AllocationProbe::FreeCount() == frees);
                REQUIRE(result.status == AudioDSPProcessStatus::Processed);
                effect.context.frames = 2;
                effect.output.fill(3.0F);
                effect.destinations[0] = effect.input.data() + 16;
                REQUIRE(node.Process(effect.context).status == AudioDSPProcessStatus::Rejected);
                if (bytes > 0) {
                    effect.destinations[0] = reinterpret_cast<float *>(effect.storage.data());
                    REQUIRE(node.Process(effect.context).status == AudioDSPProcessStatus::Rejected);
                }
                effect.destinations[0] = effect.output.data();
                effect.input[1] = std::numeric_limits<float>::infinity();
                REQUIRE(node.Process(effect.context).fault == AudioDSPFault::InvalidInput);
                REQUIRE(effect.output[0] == 0.0F);
                REQUIRE(effect.output[2] == 3.0F);
            }
        }
    }  // namespace
}  // namespace Horo::Audio
