#include "AllocationProbe.h"
#include "AudioReferenceSignal.h"
#include "Horo/Audio/SpatialVoiceDebug.h"
#include "Horo/Audio/SpeakerLayoutConverter.h"

#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <numbers>
#include <utility>

namespace Horo::Audio {
    namespace {
        using enum AudioSpeakerPreset;
        constexpr std::uint32_t Frames = 32;
        constexpr std::uint32_t Rate = 48'000;

        SpatialVoicePlan Plan(const AudioSpeakerPreset preset = Mono) {
            SpatialVoiceRequest request{.requested = SpatialProviderId::Create(42).Value(),
                                        .policy = SpatialVoicePolicy::AllowCoreStereoFallback,
                                        .input = preset,
                                        .conversion = {AudioResamplerStage::ClipToMix, AudioResamplerQuality::Linear, Rate, Rate,
                                                       preset == Mono ? 1U : 2U, Frames}};
            auto plan = SpatialVoicePlan::Preflight(request);
            REQUIRE(plan.HasValue());
            return std::move(plan).Value();
        }

        struct OverlayScene final {
            AudioSpatialFrame frame;
            SpatialVoiceDebugRequest request;

            OverlayScene() {
                frame.context = {AudioRuntimeId::Create(1).Value(), 1, 1};
                frame.sequence = 1;
                frame.sourceCount = frame.listenerCount = 1;
                auto &source = frame.sources[0];
                auto &listener = frame.listeners[0];
                request.source = source.identity = {frame.context, 1, 1};
                request.listener = listener.identity = {frame.context, 2, 1};
                source.motion.current.position = {3, 0, 0};
                source.motion.discontinuous = listener.motion.discontinuous = false;
                request.settings.maximumDistance = 5.0F;
                request.settings.innerConeRadians = 0.0F;
                request.settings.outerConeRadians = Math::Pi;
                request.settings.outerConeGain = 0.25F;
                request.settings.width = 0.0F;
                request.settings.smoothingFrames = 0;
            }
        };

        struct OutputBlock final {
            AudioProcessingFormat format;
            alignas(64) std::array<std::array<float, Frames>, 8> samples{};
            std::array<float *, 8> planes{};
            AudioPlanarBlockView view;

            explicit OutputBlock(const AudioSpeakerPreset preset) : format{Rate, MakeAudioSpeakerLayout(preset)} {
                const auto count = format.layout.orderedChannels.size();
                for (std::size_t channel = 0; channel < count; ++channel) {
                    samples[channel].fill(-9.0F);
                    planes[channel] = samples[channel].data();
                }
                view = {ViewAudioChannelLayout(format.layout), Rate, std::span(planes).first(count), Frames, Frames};
            }
        };

        TEST_CASE("Spatial overlays predict prepared voice PCM through every supported speaker output", "[audio][spatial][debug]") {
            for (const auto input : {Mono, Stereo}) {
                const auto plan = Plan(input);
                for (const auto output : {Mono, Stereo, FivePointOne, SevenPointOne}) {
                    CAPTURE(input, output);
                    OverlayScene scene;
                    scene.request.output = output;
                    const auto overlay = ExtractSpatialVoiceDebug(scene.frame, scene.request, plan);
                    REQUIRE(overlay.HasValue());
                    const auto &facts = overlay.Value();
                    REQUIRE(facts.distanceMetres == 3.0);
                    REQUIRE(facts.distanceGain == 0.5F);
                    REQUIRE(facts.directivityGain == Catch::Approx(0.25));
                    REQUIRE(facts.target.attenuation == Catch::Approx(0.125));
                    REQUIRE(facts.target.pan == 1.0F);
                    REQUIRE(facts.provider.fallback);
                    REQUIRE(facts.provider.requested.Value() == 42);
                    REQUIRE(facts.provider.selected == CoreStereoProviderId());
                    REQUIRE(facts.provider.input == input);
                    REQUIRE(facts.request.output == output);

                    auto prepared = plan.Prepare(facts.provider.stateBytes);
                    REQUIRE(prepared.HasValue());
                    auto renderer = std::move(prepared).Value();
                    REQUIRE(renderer.Update(scene.frame.sources[0], &scene.frame.listeners[0], scene.request.settings).HasValue());
                    REQUIRE(renderer.Target().matrix == facts.target.matrix);
                    OutputBlock stereo(Stereo);
                    OutputBlock destination(output);
                    const auto mapping = SpeakerLayoutConverter::Create(stereo.format, destination.format);
                    REQUIRE(mapping.HasValue());

                    alignas(64) std::array<float, Frames + 1> source{};
                    Tests::AudioReference::Impulse(source, 7);
                    std::array<std::span<const float>, 2> inputs{source, source};
                    std::array<std::span<float>, 2> outputs{stereo.samples[0], stereo.samples[1]};
                    const auto before = Tests::AllocationProbe::Count();
                    const auto rendered = renderer.ProcessSpatial({std::span(inputs).first(facts.provider.conversion.channels), Frames + 1},
                                                                  {outputs, Frames});
                    const auto mapped = mapping.Value().Process(stereo.view, destination.view);
                    const auto after = Tests::AllocationProbe::Count();
                    REQUIRE(after == before);
                    REQUIRE(rendered.fault == SpatialVoiceFault::None);
                    REQUIRE(rendered.progress.produced == Frames);
                    REQUIRE(mapped.accepted);
                    REQUIRE(mapped.sanitizedSamples == 0);
                    // Two coherent, zero-width channels each contribute 1/sqrt(2) at hard right.
                    const float right = 0.125F * (input == Stereo ? std::numbers::sqrt2_v<float> : 1.0F);
                    for (std::size_t channel = 0; channel < destination.view.planes.size(); ++channel) {
                        std::array<float, Frames> expected{};
                        if (output == Mono)
                            expected[7] = right * 0.5F;
                        else if (channel == 1)
                            expected[7] = right;
                        Tests::AudioReference::RequireSamples(destination.samples[channel], expected, {2e-6, 2e-6});
                    }
                }
            }
        }

        TEST_CASE("Overlay continuity matches live target changes through teleport and slot reuse", "[audio][spatial][debug]") {
            OverlayScene scene;
            auto &source = scene.frame.sources[0];
            auto &listener = scene.frame.listeners[0];
            source.playback.enableDoppler = true;
            source.motion.velocity = {-50, 0, 0};
            const auto plan = Plan();
            auto prepared = plan.Prepare(plan.Descriptor().stateBytes);
            REQUIRE(prepared.HasValue());
            auto renderer = std::move(prepared).Value();
            const auto capture = [&](const SpatialVoiceDebugSnapshot *previous = nullptr) {
                const auto snapshot = ExtractSpatialVoiceDebug(scene.frame, scene.request, plan, previous);
                REQUIRE(snapshot.HasValue());
                REQUIRE(renderer.Update(source, &listener, scene.request.settings).HasValue());
                REQUIRE(snapshot.Value().target.pitch == renderer.Target().pitch);
                ++scene.frame.sequence;
                return snapshot.Value();
            };
            const auto first = capture();
            REQUIRE(first.continuity == SpatialVoiceContinuity::First);
            REQUIRE(first.target.pitch == 1.0);
            const auto moving = capture(&first);
            REQUIRE(moving.continuity == SpatialVoiceContinuity::Continuous);
            REQUIRE(moving.target.pitch > 1.0);
            ++listener.motion.discontinuityRevision;
            const auto teleport = capture(&moving);
            REQUIRE(teleport.continuity == SpatialVoiceContinuity::Teleport);
            REQUIRE(teleport.target.pitch == 1.0);
            ++source.identity.generation;
            source.motion.current.position = {-3, 0, 0};
            REQUIRE(ExtractSpatialVoiceDebug(scene.frame, scene.request, plan, &teleport).HasError());
            scene.request.source = source.identity;
            const auto rebound = capture(&teleport);
            REQUIRE(rebound.continuity == SpatialVoiceContinuity::Rebound);
            REQUIRE(rebound.target.pitch == 1.0);
            REQUIRE(rebound.target.pan == -1.0F);
            REQUIRE(first.sourcePose.position.x == 3.0F);
            REQUIRE(first.request.source.generation == 1);
            REQUIRE(first.listenerRevision == 0);
        }

        TEST_CASE("Spatial debug rejects unrenderable pitch without changing the prior snapshot", "[audio][spatial][debug]") {
            OverlayScene scene;
            SpatialVoiceRequest request{.requested = CoreStereoProviderId(),
                                        .conversion = {AudioResamplerStage::ClipToMix, AudioResamplerQuality::Linear, 384'000, 8'000, 1,
                                                       Frames}};
            const auto admitted = SpatialVoicePlan::Preflight(request);
            REQUIRE(admitted.HasValue());
            const auto first = ExtractSpatialVoiceDebug(scene.frame, scene.request, admitted.Value());
            REQUIRE(first.HasValue());
            ++scene.frame.sequence;
            scene.frame.sources[0].playback.pitch = 2.0F;
            REQUIRE(ExtractSpatialVoiceDebug(scene.frame, scene.request, admitted.Value(), &first.Value()).HasError());
            REQUIRE(first.Value().target.pitch == 1.0);
        }

        TEST_CASE("Spatial overlays respect the selected listener policy before resolving an exact identity", "[audio][spatial][debug]") {
            OverlayScene scene;
            const auto plan = Plan();
            const auto prior = ExtractSpatialVoiceDebug(scene.frame, scene.request, plan);
            REQUIRE(prior.HasValue());
            auto &frame = scene.frame;
            ++frame.sequence;
            frame.listenerCount = 2;
            auto &first = frame.listeners[0];
            auto &second = frame.listeners[1];
            second = first;
            ++second.identity.slot;
            first.weight = 0.5F;
            second.weight = 0.5F;
            scene.request.listener = second.identity;

            const auto extract = [&] {
                return ExtractSpatialVoiceDebug(frame, scene.request, plan, &prior.Value());
            };
            CHECK(extract().HasError());
            frame.policy = static_cast<AudioListenerPolicy>(255);
            CHECK(extract().HasError());
            frame.policy = AudioListenerPolicy::WeightedAll;
            REQUIRE(extract().HasValue());
            std::swap(first, second);
            CHECK(extract().HasError());
            std::swap(first, second);
            frame.policy = AudioListenerPolicy::PerView;
            CHECK(extract().HasError());
            first.view = 2;
            second.view = 1;
            CHECK(extract().HasError());
            second.view = MaximumSpatialAudioViews + 1;
            CHECK(extract().HasError());
            second.view = MaximumSpatialAudioViews;
            const auto split = extract();
            REQUIRE(split.HasValue());
            CHECK(split.Value().continuity == SpatialVoiceContinuity::Rebound);
            CHECK(prior.Value().request.listener == first.identity);
        }

        TEST_CASE("Debug extraction rejects malformed frame prefixes and incompatible selections", "[audio][spatial][debug]") {
            OverlayScene scene;
            const auto plan = Plan();
            const auto first = ExtractSpatialVoiceDebug(scene.frame, scene.request, plan);
            REQUIRE(first.HasValue());
            ++scene.frame.sequence;
            SECTION("Source count exceeds storage") {
                scene.frame.sourceCount = scene.frame.sources.size() + 1;
            }
            SECTION("Listener count exceeds storage") {
                scene.frame.listenerCount = scene.frame.listeners.size() + 1;
            }
            SECTION("Duplicate listener identity") {
                scene.frame.policy = AudioListenerPolicy::WeightedAll;
                scene.frame.listeners[1] = scene.frame.listeners[0];
                scene.frame.listenerCount = 2;
            }
            SECTION("Wrong scene generation") {
                ++scene.frame.context.generation;
            }
            SECTION("Stale frame") {
                --scene.frame.sequence;
            }
            SECTION("Nonfinite pose") {
                scene.frame.sources[0].motion.current.position.x = std::numeric_limits<float>::infinity();
            }
            SECTION("No 3D source") {
                scene.frame.sources[0].playback.spatialMode = AudioSpatialMode::TwoD;
            }
            SECTION("Unsupported speaker set") {
                scene.request.output = Quad;
            }
            REQUIRE(ExtractSpatialVoiceDebug(scene.frame, scene.request, plan, &first.Value()).HasError());
        }
    }  // namespace
}  // namespace Horo::Audio
