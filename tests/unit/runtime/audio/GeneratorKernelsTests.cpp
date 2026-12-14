#include "AllocationProbe.h"
#include "Horo/Audio/GeneratorKernels.h"

#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>
#include <type_traits>

namespace Horo::Audio {
    namespace {
        constexpr std::uint64_t Seed = UINT64_C(0x123456789abcdef0);
        constexpr std::uint64_t Stream = UINT64_C(0x8000000000000005);

        TEST_CASE("Generator waveforms read before advancing and wrap at the exact period", "[audio][generator][kernels]") {
            using enum GeneratorWaveform;

            struct Reference final {
                GeneratorWaveform waveform;
                std::array<float, 4> samples;
            };

            constexpr std::array references{Reference{Sine, {0, 1, 0, -1}}, Reference{Triangle, {-1, 0, 1, 0}},
                                            Reference{Saw, {-1, -0.5F, 0, 0.5F}}, Reference{Square, {1, 1, -1, -1}}};
            for (const auto &reference : references) {
                GeneratorOscillator oscillator;
                for (std::size_t sample = 0; sample < 8; ++sample)
                    REQUIRE(oscillator.Next(reference.waveform, 0.25) == Catch::Approx(reference.samples[sample % 4]).margin(1e-6));
            }
        }

        TEST_CASE("Oscillator half cycles and wraps stay on the reference sample at 48 kHz", "[audio][generator][kernels]") {
            for (const unsigned period : {24U, 48U, 96U}) {
                GeneratorOscillator square, saw;
                const double step = 1.0 / period;
                for (unsigned frame = 0; frame < 8 * period; ++frame) {
                    const unsigned offset = frame % period;
                    CAPTURE(period, frame);
                    REQUIRE(square.Next(GeneratorWaveform::Square, step) == (offset < period / 2 ? 1.0F : -1.0F));
                    REQUIRE(saw.Next(GeneratorWaveform::Saw, step) == Catch::Approx(2.0 * offset / period - 1.0).margin(1e-6));
                }
            }
        }

        TEST_CASE("Oscillator phase survives parameter changes and rejected controls", "[audio][generator][kernels]") {
            using enum GeneratorWaveform;
            GeneratorOscillator oscillator;
            oscillator.Reset(0.75);
            REQUIRE(oscillator.Next(Saw, 0.5) == 0.5F);
            oscillator.Reset(1.0);
            REQUIRE(oscillator.Next(Saw, -0.01) == 0.0F);
            REQUIRE(oscillator.Next(Saw, 0.501) == 0.0F);
            REQUIRE(oscillator.Next(Saw, std::numeric_limits<double>::quiet_NaN()) == 0.0F);
            REQUIRE(oscillator.Next(static_cast<GeneratorWaveform>(255), 0.5) == 0.0F);
            REQUIRE(oscillator.Next(Sine, 0.0) == Catch::Approx(1.0).margin(1e-6));
            REQUIRE(oscillator.Next(Saw, 0.25) == -0.5F);
            REQUIRE(oscillator.Next(Square, 0.125) == -1.0F);
            oscillator.Reset();
            REQUIRE(oscillator.Next(Saw, 0.5) == -1.0F);
        }

        TEST_CASE("Generator noise pins the seeded stream including the high identity bit", "[audio][generator][kernels]") {
            constexpr std::array numerators{-7'668'577, -3'981'452, 4'925'115, 4'620'311, 822'570, 692'156, -6'950'195, -6'575'112};
            GeneratorNoise noise;
            REQUIRE(noise.Next() == 0.0F);
            for (int repeat = 0; repeat < 2; ++repeat) {
                noise.Reset(Seed, Stream);
                for (const int numerator : numerators)
                    REQUIRE(noise.Next() == static_cast<float>(numerator) * 0x1p-23F);
            }
            noise.Reset(Seed, 5);
            REQUIRE(noise.Next() != static_cast<float>(numerators[0]) * 0x1p-23F);
            noise.Reset(Seed + 1, Stream);
            REQUIRE(noise.Next() != static_cast<float>(numerators[0]) * 0x1p-23F);
            noise.Reset(0, 0);
            REQUIRE(noise.Next() == 3'076'469 * 0x1p-23F);
        }

        TEST_CASE("Generator ADSR honors sample-boundary gate, release and retrigger", "[audio][generator][kernels]") {
            GeneratorEnvelope envelope;
            constexpr GeneratorADSR shape{2, 2, 0.25F, 2};
            REQUIRE(envelope.Next(shape, false) == 0.0F);
            for (const float expected : {0.5F, 1.0F, 0.625F, 0.25F, 0.25F})
                REQUIRE(envelope.Next(shape, true) == expected);
            REQUIRE(envelope.Next(shape, false) == 0.125F);
            REQUIRE(envelope.Next(shape, true) == 0.5625F);
            REQUIRE(envelope.Next(shape, false) == 0.28125F);
            REQUIRE(envelope.Next(shape, false) == 0.0F);
            REQUIRE(envelope.Next(shape, false) == 0.0F);
            REQUIRE(envelope.Next(shape, true) == 0.5F);
            envelope.Reset();
            REQUIRE(envelope.Next(shape, true) == 0.5F);
            REQUIRE(envelope.Next({.sustain = 2.0F}, false) == 0.0F);
            REQUIRE(envelope.Next(shape, true) == 1.0F);
        }

        TEST_CASE("Zero-length ADSR stages and shortened durations skip without extra frames", "[audio][generator][kernels]") {
            GeneratorEnvelope envelope;
            REQUIRE(envelope.Next({0, 0, 0.75F, 0}, true) == 0.75F);
            REQUIRE(envelope.Next({}, false) == 0.0F);
            REQUIRE(envelope.Next({0, 2, 0.5F, 1}, true) == 0.75F);
            REQUIRE(envelope.Next({0, 1, 0.25F, 1}, true) == 0.25F);
            REQUIRE(envelope.Next({0, 1, 0.25F, 1}, false) == 0.0F);
            REQUIRE(envelope.Next({std::numeric_limits<std::uint32_t>::max(), 0, 1.0F, 1}, true) > 0.0F);
            REQUIRE(envelope.Next({1, 0, 1.0F, 1}, true) == 1.0F);
            REQUIRE(envelope.Next({}, false) == 0.0F);
        }

        TEST_CASE("Generator sampler consumes one frame per plane with exact end and loop boundaries", "[audio][generator][kernels]") {
            constexpr std::array leftPCM{0.25F, -2.0F, 0.75F};
            constexpr std::array rightPCM{-0.5F, 1.0F, -0.75F};
            GeneratorSampler left;
            GeneratorSampler right;
            for (std::size_t index = 0; index < leftPCM.size(); ++index) {
                REQUIRE_FALSE(left.Finished());
                REQUIRE(left.Next(leftPCM) == leftPCM[index]);
                REQUIRE(right.Next(rightPCM, true) == rightPCM[index]);
            }
            REQUIRE(left.Finished());
            REQUIRE_FALSE(right.Finished());
            REQUIRE(left.Next(leftPCM, true) == 0.0F);
            REQUIRE(right.Next(rightPCM, true) == rightPCM.front());
            left.Reset();
            REQUIRE(left.Next(leftPCM) == leftPCM.front());
            REQUIRE(right.Next(rightPCM, true) == rightPCM[1]);
            left.Reset();
            REQUIRE(left.Next({}, true) == 0.0F);
            REQUIRE(left.Finished());
            REQUIRE(left.Next(leftPCM) == 0.0F);
        }

        TEST_CASE("Generator sampler canonicalizes corrupt data without stalling playback", "[audio][generator][kernels]") {
            constexpr std::array pcm{std::numeric_limits<float>::quiet_NaN(), -std::numeric_limits<float>::infinity(),
                                     -std::numeric_limits<float>::denorm_min(), -0.0F, 0.5F};
            GeneratorSampler sampler;
            for (std::size_t index = 0; index < pcm.size() - 1; ++index) {
                const float sample = sampler.Next(pcm);
                REQUIRE(sample == 0.0F);
                REQUIRE_FALSE(std::signbit(sample));
            }
            REQUIRE(sampler.Next(pcm) == 0.5F);
            REQUIRE(sampler.Finished());
        }

        template <class Kernel> constexpr bool FixedCost() {
            constexpr auto cost = Kernel::Cost();
            return std::is_trivially_copyable_v<Kernel> && cost.stateBytes == sizeof(Kernel) && cost.scratchBytes == 0 &&
                   cost.operationsPerSample > 0;
        }

        TEST_CASE("Generator kernels compose with declared fixed storage and no allocation", "[audio][generator][kernels]") {
            STATIC_REQUIRE(FixedCost<GeneratorOscillator>());
            STATIC_REQUIRE(FixedCost<GeneratorNoise>());
            STATIC_REQUIRE(FixedCost<GeneratorEnvelope>());
            STATIC_REQUIRE(FixedCost<GeneratorSampler>());
            constexpr std::array pcm{1.0F, 0.5F, -0.5F};
            GeneratorOscillator oscillator;
            GeneratorNoise noise;
            GeneratorEnvelope envelope;
            GeneratorSampler sampler;
            const auto allocations = Tests::AllocationProbe::Count();
            const auto frees = Tests::AllocationProbe::FreeCount();
            std::array<float, 64> result{};
            for (int repeat = 0; repeat < 2; ++repeat) {
                oscillator.Reset();
                noise.Reset(Seed, Stream);
                envelope.Reset();
                sampler.Reset();
                for (std::size_t frame = 0; frame < 32; ++frame) {
                    const float source = oscillator.Next(GeneratorWaveform::Sine, 0.125) + 0.25F * noise.Next();
                    const float gain = envelope.Next({3, 5, 0.5F, 4}, frame < 25);
                    result[repeat * 32 + frame] = source * gain * sampler.Next(pcm, true);
                }
            }
            REQUIRE(Tests::AllocationProbe::Count() == allocations);
            REQUIRE(Tests::AllocationProbe::FreeCount() == frees);
            for (std::size_t index = 0; index < 32; ++index)
                REQUIRE(result[index] == result[index + 32]);
            REQUIRE(result[1] != 0.0F);
            REQUIRE(result[31] == 0.0F);
        }
    }  // namespace
}  // namespace Horo::Audio
