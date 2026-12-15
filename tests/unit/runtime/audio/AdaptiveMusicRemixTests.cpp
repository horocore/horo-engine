#include "Horo/Audio/AdaptiveMusicRemix.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Audio {
    namespace {
        using Status = AdaptiveMusicRemixStatus;
        using Automation = AudioAutomationStatus;

        template <class Id> Id Stable(const std::uint64_t number) {
            return Id::Create(number).Value();
        }

        template <class Id> Id Asset(const std::uint8_t marker) {
            std::array<std::uint8_t, 16> bytes{};
            bytes.back() = marker;
            return Id::Create(Assets::AssetId::FromBytes(bytes)).Value();
        }

        struct RemixRig final {
            AudioRuntimeId owner = Stable<AudioRuntimeId>(1);
            AudioCommandScope scope{owner, 7, {owner, 1, 3}};
            AudioMusicTimeline timeline{{owner, 2, 4}, 12, scope, 8, 6, 48'000};
            AudioSampleClock clock{owner, 7, 8, 6, 100, 48'000, {1, 0}};
            AdaptiveMusicStateId state = Stable<AdaptiveMusicStateId>(3);
            AdaptiveMusicSegmentId segment = Stable<AdaptiveMusicSegmentId>(7);
            AdaptiveMusicStemId melody = Stable<AdaptiveMusicStemId>(12);
            AdaptiveMusicStemId rhythm = Stable<AdaptiveMusicStemId>(13);
            AudioParameterId intensity = Stable<AudioParameterId>(24);
            AudioParameterId tension = Stable<AudioParameterId>(25);
            AudioParameterId gain = Stable<AudioParameterId>(26);
            AudioParameterAddress voice{AudioParameterTargetKind::Voice, owner, {owner, 3, 5}, {}, {}, {}, 7, gain};
            AudioParameterAddress bus{AudioParameterTargetKind::Bus, owner, {}, Stable<AudioBusId>(8), {}, {}, 7, gain};
            AdaptiveMusicDefinition definition{Asset<AdaptiveMusicDefinitionId>(1),
                                               12,
                                               state,
                                               {{state, segment}},
                                               {{segment,
                                                 {{melody, Asset<AudioClipId>(2), 0, 60, 0.8F},
                                                  {rhythm, Asset<AudioClipId>(3), 10, 70, 0.5F}}}},
                                               {{intensity, -1, 1, 0}, {tension, 0, 1, 0.5F}},
                                               {}};
            AdaptiveMusicRemix remix{definition.id,
                                     timeline,
                                     state,
                                     100,
                                     106,
                                     2,
                                     {{rhythm, bus, {}, {{tension, 0.5F, 1}}, 4, AudioAutomationCurve::Smoothstep},
                                      {melody, voice, intensity, {}, 4}}};
            AdaptiveMusicRemixRequest request{timeline, state, 100, 1};
            ScheduledAudioCommandBatch batch{};

            Status Build(const std::span<const AdaptiveMusicValue> values = {}) {
                return BuildAdaptiveMusicRemix(definition, remix, request, values, batch);
            }

            void Bind(AudioParameterAutomation &engine) const {
                REQUIRE(engine.Bind({voice, 0, 1, 0, 0.5F}) == Automation::Ok);
                REQUIRE(engine.Bind({bus, 0, 1, 0, 0.5F}) == Automation::Ok);
                REQUIRE(engine.Seal() == Automation::Ok);
            }

            const AudioParameterAutomationRequest &Ramp(const std::size_t index) const {
                return std::get<AudioAutomateParameterCommand>(batch.commands[index].payload).request;
            }
        };

        using History = std::array<std::array<float, 2>, 7>;

        /** @brief Sample the real sealed automation engine before and after a mid-ramp intensity change. */
        History RenderHistory(const bool reverse) {
            RemixRig rig;
            std::array axes{AdaptiveMusicValue{rig.intensity, 1.0F}, AdaptiveMusicValue{rig.tension, 0.25F}};
            if (reverse) {
                std::ranges::reverse(rig.remix.layers);
                std::ranges::reverse(rig.definition.segments.front().stems);
                std::ranges::reverse(rig.definition.parameters);
                std::ranges::reverse(axes);
            }
            AudioParameterAutomation engine(rig.clock, rig.scope.scene);
            rig.Bind(engine);
            REQUIRE(rig.Build() == Status::Ready);
            REQUIRE(rig.batch.commandCount == 2);
            REQUIRE(rig.batch.target.kind == AudioCommandTargetKind::ExactSampleFrame);
            REQUIRE(rig.Ramp(0).address == rig.voice);
            REQUIRE(rig.Ramp(1).address == rig.bus);
            REQUIRE(engine.ApplyBatch(rig.batch) == Automation::Ok);
            History history{};
            for (std::size_t index = 0; index < history.size(); ++index) {
                rig.clock.sampleFrame = 100 + index;
                REQUIRE(engine.Advance(rig.clock) == Automation::Ok);
                if (index == 2) {
                    rig.request.sampleFrame = 102;
                    rig.request.firstRequestId = 3;
                    REQUIRE(rig.Build(axes) == Status::Ready);
                    REQUIRE(rig.Ramp(1).targetValue == 0.0F);
                    REQUIRE(engine.ApplyBatch(rig.batch) == Automation::Ok);
                    REQUIRE(engine.Advance(rig.clock) == Automation::Ok);
                }
                REQUIRE(engine.Value(rig.voice, history[index][0]) == Automation::Ok);
                REQUIRE(engine.Value(rig.bus, history[index][1]) == Automation::Ok);
            }
            return history;
        }

        TEST_CASE("Vertical remix uses exact automation ramps and stable layer order", "[audio][commands][music][remix]") {
            const auto history = RenderHistory(false);
            REQUIRE(RenderHistory(true) == history);
            REQUIRE(history[0][0] == 0.0F);
            REQUIRE(history[1][0] == Catch::Approx(0.1F));
            REQUIRE(history[1][1] == 0.078125F);
            REQUIRE(history[2][0] == Catch::Approx(0.2F));
            REQUIRE(history[2][1] == 0.25F);
            REQUIRE(history[4][0] == Catch::Approx(0.5F));
            REQUIRE(history[4][1] == 0.125F);
            REQUIRE(history[6][0] == 0.8F);
            REQUIRE(history[6][1] == 0.0F);
        }

        TEST_CASE("Layer admission cannot bypass automation continuity or stale gain bindings", "[audio][commands][music][remix]") {
            RemixRig rig;
            AudioParameterAutomation engine(rig.clock, rig.scope.scene);
            rig.Bind(engine);
            rig.remix.layers.front().rampFrames = 1;
            REQUIRE(rig.Build() == Status::Ready);
            REQUIRE(engine.ApplyBatch(rig.batch) == Automation::ContinuityLimit);
            REQUIRE_FALSE(engine.HasRequest(1));
            rig.remix.layers.front().rampFrames = 4;
            ++rig.remix.layers.front().gain.bindingGeneration;
            REQUIRE(rig.Build() == Status::Ready);
            REQUIRE(engine.ApplyBatch(rig.batch) == Automation::MissingParameter);
            REQUIRE_FALSE(engine.HasRequest(1));
            rig.remix.layers.front().gain = rig.bus;
            REQUIRE(rig.Build() == Status::Ready);
            REQUIRE(engine.ApplyBatch(rig.batch) == Automation::Ok);
            REQUIRE(engine.ApplyBatch(rig.batch) == Automation::Duplicate);
            REQUIRE(engine.HasRequest(1));
            REQUIRE(engine.HasRequest(2));
        }

        TEST_CASE("Intensity budget includes all audible targets and never drops a mute", "[audio][commands][music][remix]") {
            RemixRig rig;
            rig.remix.maximumActiveLayers = 1;
            REQUIRE(rig.Build() == Status::BudgetExceeded);
            REQUIRE(rig.batch.commandCount == 0);
            const std::array values{AdaptiveMusicValue{rig.intensity, -1}};
            REQUIRE(rig.Build(values) == Status::Ready);
            REQUIRE(rig.batch.commandCount == 2);
            REQUIRE(rig.Ramp(0).targetValue == 0.0F);
            REQUIRE(rig.Ramp(1).targetValue == 0.5F);
            rig.remix.maximumActiveLayers = 0;
            REQUIRE(rig.Build(values) == Status::BudgetExceeded);
            REQUIRE(rig.Ramp(1).targetValue == 0.5F);
        }

        TEST_CASE("Malformed intensity updates cannot replace an already prepared mix", "[audio][commands][music][remix]") {
            RemixRig rig;
            REQUIRE(rig.Build() == Status::Ready);
            const std::array duplicates{AdaptiveMusicValue{rig.tension, 0.0F}, AdaptiveMusicValue{rig.tension, 1.0F}};
            REQUIRE(rig.Build(duplicates) == Status::InvalidValues);
            const std::array invalid{AdaptiveMusicValue{rig.intensity, std::numeric_limits<float>::quiet_NaN()}};
            REQUIRE(rig.Build(invalid) == Status::InvalidValues);
            REQUIRE(rig.Ramp(0).targetValue == 0.4F);
            REQUIRE(rig.Ramp(1).targetValue == 0.5F);
        }

        TEST_CASE("Transition windows and timeline generations fence delayed layer updates", "[audio][commands][music][remix]") {
            RemixRig rig;
            rig.request.sampleFrame = 99;
            REQUIRE(rig.Build() == Status::TransitionConflict);
            rig.request.sampleFrame = 102;
            REQUIRE(rig.Build() == Status::Ready);
            rig.request.sampleFrame = 103;
            REQUIRE(rig.Build() == Status::TransitionConflict);
            REQUIRE(rig.batch.target.sampleFrame == 102);
            rig.request.sampleFrame = 106;
            REQUIRE(rig.Build() == Status::TransitionConflict);
            rig.remix.transitionFrame.reset();
            REQUIRE(rig.Build() == Status::Ready);
            ++rig.request.timeline.discontinuityRevision;
            REQUIRE(rig.Build() == Status::Stale);
            rig.request.timeline = rig.timeline;
            rig.request.state = Stable<AdaptiveMusicStateId>(33);
            REQUIRE(rig.Build() == Status::Stale);
            rig.request.state = rig.state;
            ++rig.definition.revision;
            REQUIRE(rig.Build() == Status::Stale);
        }

        TEST_CASE("Invalid layer snapshots fail as a whole before publication", "[audio][commands][music][remix]") {
            RemixRig rig;
            REQUIRE(rig.Build() == Status::Ready);
            auto &layer = rig.remix.layers.front();
            auto expected = Status::InvalidLayer;
            SECTION("missing layer") {
                rig.remix.layers.pop_back();
            }
            SECTION("duplicate ID") {
                layer.id = rig.melody;
            }
            SECTION("invalid axis") {
                layer.intensity = rig.gain;
            }
            SECTION("zero range intensity") {
                rig.definition.parameters.front() = {rig.intensity, 0, 0, 0};
            }
            SECTION("unknown condition reference") {
                layer.conditions.front().id = rig.gain;
            }
            SECTION("same physical target under two parameter labels") {
                layer.gain = rig.voice;
                layer.gain.parameter = rig.tension;
                expected = Status::InvalidBinding;
            }
            SECTION("immediate curve") {
                layer.curve = AudioAutomationCurve::Immediate;
                expected = Status::InvalidRamp;
            }
            SECTION("request ID overflow") {
                rig.request.firstRequestId = std::numeric_limits<std::uint64_t>::max();
                expected = Status::InvalidRequest;
            }
            SECTION("trajectory endpoint overflow") {
                rig.remix.transitionFrame.reset();
                rig.request.sampleFrame = std::numeric_limits<std::uint64_t>::max();
                expected = Status::InvalidRamp;
            }
            REQUIRE(rig.Build() == expected);
            REQUIRE(rig.batch.commandCount == 2);
            REQUIRE(rig.Ramp(0).requestId == 1);
            REQUIRE(rig.Ramp(1).requestId == 2);
        }
    }  // namespace
}  // namespace Horo::Audio
