#include "AllocationProbe.h"
#include "Horo/Audio/SidechainDuckNode.h"

#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>

namespace Horo::Audio {
    namespace {
        constexpr std::uint32_t Frames = 64;
        constexpr double Tolerance = 2e-6;
        constexpr SidechainDuckSettings Instant{.thresholdDb = 0.0F, .duckAmountDb = 20.0F, .attackMs = 0.0F, .releaseMs = 0.0F};

        struct StereoBlock final {
            alignas(64) std::array<float, Frames> left{};
            alignas(64) std::array<float, Frames> right{};
            std::array<float *, 2> planes{left.data(), right.data()};

            AudioDSPPortBuffer Port(const AudioProcessingFormat &format) const {
                return {true, {ViewAudioChannelLayout(format.layout), format.sampleRate, planes, Frames, Frames}};
            }
        };

        struct DuckFixture final {
            alignas(64) std::array<std::byte, 64> state{};
            SidechainDuckNode node;
            StereoBlock main;
            StereoBlock detector;
            StereoBlock output;
            std::array<AudioDSPPortBuffer, 2> inputs;
            std::array<AudioDSPPortBuffer, 1> outputs;
            AudioDSPProcessContext context;

            explicit DuckFixture(const SidechainDuckSettings settings = Instant, const std::uint32_t sampleRate = 48'000)
                : node({sampleRate, MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo)}, settings, Frames),
                  inputs{main.Port(node.Descriptor().inputs[0].format), detector.Port(node.Descriptor().inputs[1].format)},
                  outputs{output.Port(node.Descriptor().outputs[0].format)},
                  context{.inputs = inputs, .outputs = outputs, .stateStorage = state, .frames = Frames} {
                REQUIRE(node.Prepare({Frames, state, {}}).HasValue());
                main.left.fill(1.0F);
                main.right.fill(-0.5F);
            }

            void Render(const std::uint32_t frames) {
                context.frames = frames;
                const auto result = node.Process(context);
                REQUIRE(result.status == AudioDSPProcessStatus::Processed);
                REQUIRE(result.processedFrames == frames);
                REQUIRE(outputs.front().block.validFrames == frames);
            }
        };

        TEST_CASE("Sidechain peak links the current frame across channels without leaking detector samples", "[audio][dsp][sidechain]") {
            DuckFixture f;
            f.detector.left[0] = 1.0F;
            f.detector.right[1] = -1.1F;
            f.detector.left[3] = std::numeric_limits<float>::max();
            f.main.left[4] = -std::numeric_limits<float>::denorm_min();
            f.output.left[5] = 9.0F;
            f.detector.right[5] = std::numeric_limits<float>::infinity();
            f.Render(5);
            REQUIRE(f.output.left[0] == 1.0F);
            REQUIRE(f.output.left[1] == Catch::Approx(0.1));
            REQUIRE(f.output.right[1] == Catch::Approx(-0.05));
            REQUIRE(f.output.left[2] == 1.0F);
            REQUIRE(f.output.left[3] == Catch::Approx(0.1));
            REQUIRE(f.output.left[4] == 0.0F);
            REQUIRE_FALSE(std::signbit(f.output.left[4]));
            REQUIRE(f.output.left[5] == 9.0F);
            REQUIRE(f.detector.right[1] == -1.1F);
        }

        TEST_CASE("Duck time constants follow sample rate across arbitrary callback partitions", "[audio][dsp][sidechain]") {
            const SidechainDuckSettings settings{.thresholdDb = -6.0F, .duckAmountDb = 20.0F, .attackMs = 1.0F, .releaseMs = 2.0F};
            for (const auto rate : {48'000U, 96'000U}) {
                DuckFixture whole(settings, rate);
                DuckFixture split(settings, rate);
                for (std::size_t i = 0; i < 21; ++i)
                    whole.detector.right[i] = -0.75F;
                whole.Render(Frames);
                const double attacked = 0.1 + 0.9 * std::exp(-21'000.0 / rate);
                REQUIRE(whole.output.left[20] == Catch::Approx(attacked).margin(Tolerance));
                REQUIRE(whole.output.left[63] == Catch::Approx(1 + (attacked - 1) * std::exp(-21'500.0 / rate)).margin(Tolerance));

                std::size_t offset{};
                for (const auto count : {3U, 29U, 1U, 31U}) {
                    for (std::size_t i = 0; i < count; ++i)
                        split.detector.right[i] = whole.detector.right[offset + i];
                    split.Render(count);
                    for (std::size_t i = 0; i < count; ++i)
                        REQUIRE(split.output.left[i] == whole.output.left[offset + i]);
                    offset += count;
                }
            }
        }

        TEST_CASE("Duck bypass freezes history and reset restores unity without callback allocation", "[audio][dsp][sidechain]") {
            DuckFixture f({.duckAmountDb = 20.0F, .attackMs = 0.0F, .releaseMs = 1.0F});
            f.detector.left[0] = 1.0F;
            f.Render(1);
            f.detector.left.fill(0.0F);
            f.context.bypass = AudioDSPBypassMode::CopyMainInput;
            REQUIRE(f.node.Process(f.context).status == AudioDSPProcessStatus::Bypassed);
            REQUIRE(f.output.left[0] == 1.0F);
            f.context.bypass = AudioDSPBypassMode::Silence;
            REQUIRE(f.node.Process(f.context).status == AudioDSPProcessStatus::Bypassed);
            REQUIRE(f.output.left[0] == 0.0F);
            f.context.bypass = AudioDSPBypassMode::Process;
            const auto before = Tests::AllocationProbe::Count();
            const auto result = f.node.Process(f.context);
            f.node.Reset();
            const auto after = Tests::AllocationProbe::Count();
            REQUIRE(result.status == AudioDSPProcessStatus::Processed);
            REQUIRE(after == before);
            REQUIRE(f.output.left[0] == Catch::Approx(1.0 - 0.9 * std::exp(-1.0 / 48.0)).margin(Tolerance));
            f.Render(1);
            REQUIRE(f.output.left[0] == 1.0F);
        }

        TEST_CASE("Duck admission rejects invalid settings, storage, ports and aliases before writes", "[audio][dsp][sidechain]") {
            DuckFixture f;
            const auto &format = f.node.Descriptor().inputs.front().format;
            for (const auto settings : {SidechainDuckSettings{.thresholdDb = std::numeric_limits<float>::quiet_NaN()},
                                        SidechainDuckSettings{.duckAmountDb = -1.0F}, SidechainDuckSettings{.attackMs = -1.0F},
                                        SidechainDuckSettings{.releaseMs = std::numeric_limits<float>::infinity()}}) {
                SidechainDuckNode invalid(format, settings);
                REQUIRE(invalid.Prepare({Frames, f.state, {}}).HasError());
            }
            f.output.left[0] = 42.0F;
            f.inputs[1].connected = false;
            REQUIRE(f.node.Process(f.context).status == AudioDSPProcessStatus::Rejected);
            f.inputs[1].connected = true;
            f.inputs[1].block.validFrames = Frames - 1;
            REQUIRE(f.node.Process(f.context).status == AudioDSPProcessStatus::Rejected);
            f.inputs[1].block.validFrames = Frames;
            f.detector.planes[1] = f.output.left.data();
            REQUIRE(f.node.Process(f.context).status == AudioDSPProcessStatus::Rejected);
            f.detector.planes[1] = f.detector.right.data();
            alignas(64) std::array<std::byte, 64> foreign{};
            f.context.stateStorage = foreign;
            REQUIRE(f.node.Process(f.context).status == AudioDSPProcessStatus::Rejected);
            f.context.stateStorage = f.state;
            REQUIRE(f.node.Prepare({1, f.state, {}}).HasValue());
            REQUIRE(f.node.Prepare({Frames, {}, {}}).HasError());
            REQUIRE(f.node.Process(f.context).status == AudioDSPProcessStatus::Rejected);
            REQUIRE(f.output.left[0] == 42.0F);
            f.Render(1);
        }

        TEST_CASE("Nonfinite duck inputs silence exactly the requested range and clear history", "[audio][dsp][sidechain]") {
            for (const bool detectorFault : {true, false}) {
                DuckFixture f({.attackMs = 0.0F});
                f.detector.left[0] = 1.0F;
                f.output.left.fill(5.0F);
                auto &bad = detectorFault ? f.detector : f.main;
                bad.right[2] = std::numeric_limits<float>::quiet_NaN();
                f.context.frames = 3;
                const auto result = f.node.Process(f.context);
                REQUIRE(result.status == AudioDSPProcessStatus::Fault);
                REQUIRE(result.fault == AudioDSPFault::InvalidInput);
                for (std::size_t i = 0; i < 3; ++i) {
                    REQUIRE(f.output.left[i] == 0.0F);
                    REQUIRE(f.output.right[i] == 0.0F);
                }
                REQUIRE(f.output.left[3] == 5.0F);
                f.detector.left[0] = 0.0F;
                f.Render(1);
                REQUIRE(f.output.left[0] == 1.0F);
            }
        }
    }  // namespace
}  // namespace Horo::Audio
