#include "AllocationProbe.h"
#include "Horo/Audio/SpatialVoiceProvider.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>
#include <utility>

namespace Horo::Audio {
    namespace {
        SpatialVoiceRequest Request() {
            return {.requested = CoreStereoProviderId(),
                    .conversion = {AudioResamplerStage::ClipToMix, AudioResamplerQuality::Linear, 48'000, 48'000, 1, 16}};
        }

        CoreStereoSpatialRenderer PrepareVoice() {
            const auto admitted = SpatialVoicePlan::Preflight(Request());
            REQUIRE(admitted.HasValue());
            auto prepared = admitted.Value().Prepare(admitted.Value().Descriptor().stateBytes);
            REQUIRE(prepared.HasValue());
            return std::move(prepared).Value();
        }

        struct Blocks final {
            alignas(64) std::array<float, 32> source{};
            alignas(64) std::array<float, 32> left{};
            alignas(64) std::array<float, 32> right{};
            std::array<std::span<const float>, 1> inputs{source};
            std::array<std::span<float>, 2> outputs{left, right};

            Blocks() {
                source.fill(1.0F);
                left.fill(9.0F);
                right.fill(9.0F);
            }

            SpatialVoiceResult Render(CoreStereoSpatialRenderer &voice, const std::uint32_t frames = 17) {
                return voice.ProcessSpatial({inputs, frames, false}, {outputs, 16});
            }

            void CheckSilence(const std::size_t first = 0) const {
                for (std::size_t i = first; i < 16; ++i) {
                    REQUIRE(left[i] == 0.0F);
                    REQUIRE_FALSE(std::signbit(left[i]));
                    REQUIRE(right[i] == 0.0F);
                    REQUIRE_FALSE(std::signbit(right[i]));
                }
                REQUIRE(left[16] == 9.0F);
                REQUIRE(right[16] == 9.0F);
            }
        };

        TEST_CASE("Spatial voice preflight exposes exact fixed resources before activation", "[audio][spatial][provider]") {
            auto request = Request();
            const auto admitted = SpatialVoicePlan::Preflight(request);
            REQUIRE(admitted.HasValue());
            const auto &facts = admitted.Value().Descriptor();
            REQUIRE(facts.selected == CoreStereoProviderId());
            REQUIRE_FALSE(facts.fallback);
            REQUIRE(facts.input == AudioSpeakerPreset::Mono);
            REQUIRE(facts.Output == AudioSpeakerPreset::Stereo);
            REQUIRE(facts.conversion.quality == AudioResamplerQuality::Linear);
            REQUIRE(facts.ScratchBytes == 0);
            REQUIRE(facts.ObjectCapacity == 0);
            REQUIRE(facts.lookAheadFrames == 1);
            REQUIRE(facts.tailPaddingFrames == 2);
            REQUIRE(facts.stateBytes > sizeof(CoreStereoSpatialRenderer));
            REQUIRE(facts.SupportsReset);
            REQUIRE(facts.AllocationFreeProcessing);
            REQUIRE_FALSE(facts.RequiresHostQueries);
            REQUIRE(admitted.Value().Prepare(0).HasError());
            request.maximumStateBytes = facts.stateBytes - 1;
            REQUIRE(SpatialVoicePlan::Preflight(request).HasError());
            request.maximumStateBytes = facts.stateBytes;
            REQUIRE(SpatialVoicePlan::Preflight(request).HasValue());
            request.input = AudioSpeakerPreset::Stereo;
            request.conversion.channels = 2;
            REQUIRE(SpatialVoicePlan::Preflight(request).HasError());
            request.maximumStateBytes += 2 * sizeof(float);
            REQUIRE(SpatialVoicePlan::Preflight(request).HasValue());
        }

        TEST_CASE("Optional spatial fallback preserves identity and never weakens hard constraints", "[audio][spatial][provider]") {
            auto request = Request();
            request.requested = SpatialProviderId::Create(42).Value();
            REQUIRE(SpatialVoicePlan::Preflight(request).HasError());
            request.policy = SpatialVoicePolicy::AllowCoreStereoFallback;
            const auto fallback = SpatialVoicePlan::Preflight(request);
            REQUIRE(fallback.HasValue());
            const auto &facts = fallback.Value().Descriptor();
            REQUIRE(facts.fallback);
            REQUIRE(facts.requested == request.requested);
            REQUIRE(facts.selected == CoreStereoProviderId());
            SECTION("Object metadata") {
                request.requiredObjects = 1;
            }
            SECTION("HRTF") {
                request.required = SpatialVoiceCapability::BinauralHrtf;
            }
            SECTION("Output layout") {
                request.output = AudioSpeakerPreset::FivePointOne;
            }
            SECTION("Input layout") {
                request.input = AudioSpeakerPreset::Stereo;
            }
            SECTION("Quality") {
                request.conversion.quality = AudioResamplerQuality::Sinc64;
            }
            SECTION("Latency") {
                request.maximumLookAheadFrames = 0;
            }
            SECTION("Invalid policy") {
                request.policy = static_cast<SpatialVoicePolicy>(255);
            }
            SECTION("Missing identity") {
                request.requested = {};
            }
            REQUIRE(SpatialVoicePlan::Preflight(request).HasError());
        }

        TEST_CASE("Prepared spatial owners consume independent copied targets without callback allocations", "[audio][spatial][provider]") {
            auto left = PrepareVoice();
            auto right = PrepareVoice();
            Blocks a;
            Blocks b;
            AudioStereoSpatialTarget target{.matrix = {1, 0, 0, 0}};
            const auto before = Tests::AllocationProbe::Count();
            const bool appliedLeft = left.ApplyPreparedTarget(target, 0, true);
            target.matrix = {0, 0, 1, 0};
            const bool appliedRight = right.ApplyPreparedTarget(target, 0, true);
            const auto first = a.Render(left);
            const auto second = b.Render(right, 4);
            right.Reset();
            const auto after = Tests::AllocationProbe::Count();
            REQUIRE(before == after);
            REQUIRE(appliedLeft);
            REQUIRE(appliedRight);
            REQUIRE(first.fault == SpatialVoiceFault::None);
            REQUIRE(first.progress.produced == 16);
            REQUIRE(a.left[0] == 1.0F);
            REQUIRE(a.right[0] == 0.0F);
            REQUIRE(second.fault == SpatialVoiceFault::None);
            REQUIRE(second.progress.status == AudioResamplerStatus::InputNeeded);
            REQUIRE(second.progress.produced == 3);
            REQUIRE(b.left[0] == 0.0F);
            REQUIRE(b.right[0] == 1.0F);
            b.CheckSilence(3);
            REQUIRE(b.Render(right, 1).progress.produced == 0);
            b.CheckSilence();
        }

        TEST_CASE("Spatial fault silence is bounded and malformed blocks remain untouched", "[audio][spatial][provider]") {
            auto voice = PrepareVoice();
            Blocks block;
            block.outputs[1] = block.left;
            REQUIRE(block.Render(voice).fault == SpatialVoiceFault::InvalidBuffer);
            REQUIRE(block.left[0] == 9.0F);
            block.outputs[1] = block.right;
            REQUIRE(block.Render(voice).fault == SpatialVoiceFault::InvalidState);
            block.CheckSilence();
            REQUIRE(voice.ApplyPreparedTarget({.matrix = {1, 0, 1, 0}}, 0, true));
            block.source[8] = std::numeric_limits<float>::quiet_NaN();
            const auto result = block.Render(voice);
            REQUIRE(result.fault == SpatialVoiceFault::NonFiniteSignal);
            REQUIRE(result.progress.sanitizedSamples == 1);
            REQUIRE(result.progress.consumed == 17);
            block.CheckSilence();
            block.source[8] = 1.0F;
            voice.Reset();
            REQUIRE(block.Render(voice).fault == SpatialVoiceFault::None);
            REQUIRE(block.left[0] == 1.0F);
            REQUIRE(block.right[0] == 1.0F);
        }
    }  // namespace
}  // namespace Horo::Audio
