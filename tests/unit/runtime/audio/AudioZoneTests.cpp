#include "AudioCommandTestProbe.h"
#include "Horo/Audio/AudioZones.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Audio {
    namespace {
        struct ZoneFixture final {
            AudioRuntimeId owner{AudioRuntimeId::Create(1).Value()};
            AudioSceneContextHandle scene{owner, 1, 1};
            AudioSpatialIdentity source{scene, 2, 1};
            AudioSpatialIdentity listener{scene, 3, 1};
            AudioSampleClock clock{.owner = owner,
                                   .epoch = 1,
                                   .generation = 2,
                                   .discontinuityRevision = 3,
                                   .sampleRate = 48'000,
                                   .observedAt = {}};
            std::array<AudioAutomationParameter, 2> lanes{};
            std::array<AudioZoneTarget, 3> targets{};
            std::array<AudioZoneSample, 3> samples{};
            AudioZoneTransition transition{};
            ScheduledAudioCommandBatch batch{};

            ZoneFixture() {
                const auto bus = AudioBusId::Create(1).Value();
                const auto parameter = AudioParameterId::Create(1).Value();
                auto &send = lanes[0];
                send.address.kind = AudioParameterTargetKind::Send;
                send.address.bus = bus;
                send.address.send = AudioRouteId::Create(9).Value();
                send.maximumSampleDelta = 0.125F;
                auto &filter = lanes[1];
                filter.address.kind = AudioParameterTargetKind::DSP;
                filter.address.bus = bus;
                filter.address.effect = AudioEffectId::Create(3).Value();
                filter.minimum = 1000;
                filter.initialValue = filter.maximum = 9000;
                filter.maximumSampleDelta = 1000;
                for (auto &lane : lanes) {
                    lane.address.owner = owner;
                    lane.address.bindingGeneration = 4;
                    lane.address.parameter = parameter;
                }

                targets = {{{send.address, 0.25F}, {send.address, 1.0F}, {filter.address, 1000.0F}}};
                for (std::uint32_t i = 0; i < samples.size(); ++i) {
                    auto &sample = samples[i];
                    sample.region.id = AudioZoneId::Create(i + 1).Value();
                    sample.shape = sample.region.shape = {owner, i + 1, 1};
                    sample.identity = listener;
                    sample.controlUpdate = 19;
                    sample.region.targets = std::span(targets).subspan(i, 1);
                }
                samples[2].region.subject = samples[2].subject = AudioZoneSubject::Source;
                samples[2].identity = source;
                transition = {.clock = clock,
                              .scene = scene,
                              .source = source,
                              .listener = listener,
                              .graphGeneration = 4,
                              .controlUpdate = 20,
                              .zones = samples,
                              .bindings = lanes,
                              .firstRequestId = 40,
                              .durationFrames = 8,
                              .curve = AudioAutomationCurve::Linear};
            }

            void Prepare() {
                const auto before = Test::allocationCount;
                const auto status = PrepareAudioZoneTransition(transition, batch);
                const auto after = Test::allocationCount;
                REQUIRE(status == AudioZoneStatus::Ok);
                REQUIRE(after == before);
                REQUIRE(batch.commandCount == lanes.size());
            }

            const AudioParameterAutomationRequest &Ramp(const std::size_t i) const {
                return std::get<AudioAutomateParameterCommand>(batch.commands[i].payload).request;
            }
        };

        TEST_CASE("Zone priority and stable IDs give identical commands for every extraction order", "[audio][zones]") {
            ZoneFixture f;
            do {
                f.Prepare();
                REQUIRE(f.Ramp(0).targetValue == 0.25F);
                REQUIRE(f.Ramp(1).targetValue == 1000.0F);
                REQUIRE(f.Ramp(0).requestId == 40);
                REQUIRE(f.Ramp(1).requestId == 41);
                std::ranges::reverse(f.lanes);
            } while (std::ranges::next_permutation(f.samples, {}, [](const AudioZoneSample &sample) {
                return sample.region.id;
            }).found);
            f.samples[1].region.priority = 1;
            f.samples[1].region.blendMetres = 4;
            f.samples[1].signedDistanceMetres = 1;
            f.Prepare();
            REQUIRE(f.Ramp(0).targetValue == 0.8125F);
            f.samples[1].signedDistanceMetres = 4;
            f.Prepare();
            REQUIRE(f.Ramp(0).targetValue == 0.25F);
        }

        TEST_CASE("Overlapping zones may share a shape but cannot mix generations of its slot", "[audio][zones]") {
            ZoneFixture f;
            AudioZoneReport report;
            auto &shared = f.samples[1];
            shared.shape = shared.region.shape = f.samples[0].shape;
            REQUIRE(PrepareAudioZoneTransition(f.transition, f.batch, &report) == AudioZoneStatus::Ok);
            REQUIRE(f.Ramp(0).targetValue == 0.25F);

            ++shared.shape.generation;
            shared.region.shape = shared.shape;
            shared.region.priority = 1;
            f.transition.firstRequestId = 50;
            const auto reject = [&] {
                CHECK(PrepareAudioZoneTransition(f.transition, f.batch, &report) == AudioZoneStatus::StaleObservation);
                CHECK(f.Ramp(0).requestId == 40);
                CHECK(f.Ramp(0).targetValue == 0.25F);
                CHECK(report.targets[0].value == 0.25F);
            };
            reject();
            std::ranges::reverse(f.samples);
            reject();
        }

        TEST_CASE("Zone overlay reports admitted layers and send targets without retaining observations", "[audio][zones]") {
            ZoneFixture f;
            AudioZoneReport report;
            f.samples[1].region.parent = f.samples[0].region.id;
            f.samples[0].region.blendMetres = 4;
            f.samples[0].signedDistanceMetres = 2;
            const auto before = Test::allocationCount;
            const auto status = PrepareAudioZoneTransition(f.transition, f.batch, &report);
            const auto after = Test::allocationCount;
            REQUIRE(status == AudioZoneStatus::Ok);
            REQUIRE(after == before);
            REQUIRE(report.layerCount == 3);
            REQUIRE(report.targetCount == 2);
            REQUIRE(report.layers[2].zone == f.samples[1].region.id);
            REQUIRE(report.layers[2].depth == 1);
            REQUIRE(report.layers[2].coverage == 0.5);
            REQUIRE(report.targets[0].value == f.Ramp(0).targetValue);
            REQUIRE(report.targets[0].value == 0.5625F);
            REQUIRE(report.scene == f.scene);
            f.transition.controlUpdate += 5;
            f.samples[1].region.id = {};
            REQUIRE(PrepareAudioZoneTransition(f.transition, f.batch, &report) != AudioZoneStatus::Ok);
            REQUIRE(report.controlUpdate == 20);
            REQUIRE(report.layers[2].zone.IsValid());
            f.transition.zones = {};
            REQUIRE(PrepareAudioZoneTransition(f.transition, f.batch, &report) == AudioZoneStatus::Ok);
            REQUIRE(report.layerCount == 0);
            REQUIRE_FALSE(report.layers[2].zone.IsValid());
            REQUIRE(report.controlUpdate == 25);
        }

        TEST_CASE("An unobserved zone subject from another scene cannot replace current ramps or overlay", "[audio][zones]") {
            ZoneFixture f;
            AudioZoneReport report;
            REQUIRE(PrepareAudioZoneTransition(f.transition, f.batch, &report) == AudioZoneStatus::Ok);
            f.transition.firstRequestId = 50;
            SECTION("An old listener attempts to restore the outside mix after scene reuse") {
                f.transition.zones = {};
                ++f.transition.scene.generation;
                f.transition.source.context = f.transition.scene;
            }
            SECTION("Source-only observations carry a listener from a different runtime") {
                f.transition.zones = std::span(f.samples).last(1);
                f.transition.listener.context.owner = AudioRuntimeId::Create(2).Value();
            }
            SECTION("Listener-only observations carry a source from another scene") {
                f.transition.zones = std::span(f.samples).first(2);
                ++f.transition.source.context.slot;
            }
            CHECK(PrepareAudioZoneTransition(f.transition, f.batch, &report) == AudioZoneStatus::StaleObservation);
            CHECK(f.Ramp(0).requestId == 40);
            CHECK(f.Ramp(1).requestId == 41);
            CHECK(report.scene == f.scene);
            CHECK(report.source == f.source);
            CHECK(report.listener == f.listener);
            CHECK(report.layerCount == 3);

            // Subjects without regions may be omitted entirely.
            if (f.transition.zones.empty() || f.transition.zones.front().subject == AudioZoneSubject::Source)
                f.transition.listener = {};
            else
                f.transition.source = {};
            f.Prepare();
            CHECK(f.Ramp(0).requestId == 50);
        }

        TEST_CASE("Nested environments clip child coverage to the complete ancestor chain", "[audio][zones]") {
            ZoneFixture f;
            auto &parent = f.samples[0];
            auto &child = f.samples[1];
            child.region.parent = parent.region.id;
            f.Prepare();
            REQUIRE(f.Ramp(0).targetValue == 1.0F);
            parent.region.blendMetres = 4;
            parent.signedDistanceMetres = 2;
            f.Prepare();
            REQUIRE(f.Ramp(0).targetValue == 0.5625F);
            auto &root = f.samples[2];
            root.region.subject = root.subject = AudioZoneSubject::Listener;
            root.identity = f.listener;
            parent.region.parent = root.region.id;
            root.signedDistanceMetres = 0.001F;
            f.Prepare();
            REQUIRE(f.Ramp(0).targetValue == 0);
            REQUIRE(f.Ramp(1).targetValue == 9000);
        }

        TEST_CASE("Source filters and listener sends ramp atomically, reverse continuously and restore outside values", "[audio][zones]") {
            ZoneFixture f;
            AudioParameterAutomation engine(f.clock, f.scene);
            for (const auto &lane : f.lanes)
                REQUIRE(engine.Bind(lane) == AudioAutomationStatus::Ok);
            REQUIRE(engine.Seal() == AudioAutomationStatus::Ok);
            f.samples[1].region.priority = 2;
            f.Prepare();
            const auto before = Test::allocationCount;
            const auto status = engine.ApplyBatch(f.batch);
            const auto after = Test::allocationCount;
            REQUIRE(status == AudioAutomationStatus::Ok);
            REQUIRE(after == before);
            const auto check = [&](const std::uint64_t frame, const float send, const float cutoff) {
                f.clock.sampleFrame = frame;
                REQUIRE(engine.Advance(f.clock) == AudioAutomationStatus::Ok);
                float value{};
                REQUIRE(engine.Value(f.lanes[0].address, value) == AudioAutomationStatus::Ok);
                REQUIRE(value == Catch::Approx(send));
                REQUIRE(engine.Value(f.lanes[1].address, value) == AudioAutomationStatus::Ok);
                REQUIRE(value == Catch::Approx(cutoff));
            };
            check(0, 0, 9000);
            check(4, 0.5F, 5000);
            f.transition.zones = {};
            f.transition.clock = f.clock;
            f.transition.firstRequestId += f.batch.commandCount;
            f.Prepare();
            REQUIRE(engine.ApplyBatch(f.batch) == AudioAutomationStatus::Ok);
            check(4, 0.5F, 5000);
            check(8, 0.25F, 7000);
            check(12, 0, 9000);
        }

        TEST_CASE("A replaced filter binding rejects the entire zone batch without scheduling the valid send", "[audio][zones]") {
            ZoneFixture f;
            f.Prepare();
            AudioParameterAutomation engine(f.clock, f.scene);
            ++f.lanes[1].address.bindingGeneration;
            for (const auto &lane : f.lanes)
                REQUIRE(engine.Bind(lane) == AudioAutomationStatus::Ok);
            REQUIRE(engine.Seal() == AudioAutomationStatus::Ok);
            REQUIRE(engine.ApplyBatch(f.batch) == AudioAutomationStatus::MissingParameter);
            REQUIRE_FALSE(engine.HasRequest(f.Ramp(0).requestId));
            f.clock.sampleFrame = 8;
            REQUIRE(engine.Advance(f.clock) == AudioAutomationStatus::Ok);
            float send = -1;
            REQUIRE(engine.Value(f.lanes[0].address, send) == AudioAutomationStatus::Ok);
            REQUIRE(send == 0);
        }

        TEST_CASE("Stale shape, subject, timeline and graph references preserve the last valid zone batch", "[audio][zones]") {
            ZoneFixture f;
            f.Prepare();
            auto expected = AudioZoneStatus::StaleObservation;
            SECTION("Shape generation") {
                ++f.samples[1].shape.generation;
            }
            SECTION("Source reuse") {
                ++f.transition.source.generation;
            }
            SECTION("Listener reuse") {
                ++f.samples[0].identity.generation;
            }
            SECTION("Wrong subject") {
                f.samples[0].subject = AudioZoneSubject::Source;
            }
            SECTION("Stale frame") {
                ++f.transition.controlUpdate;
            }
            SECTION("Future frame") {
                f.samples[0].controlUpdate = 21;
            }
            SECTION("Mixed frames") {
                f.samples[2].controlUpdate = 20;
            }
            SECTION("Stale graph") {
                ++f.transition.graphGeneration;
                expected = AudioZoneStatus::InvalidBinding;
            }
            SECTION("Stale effect generation") {
                ++f.targets[2].address.bindingGeneration;
                expected = AudioZoneStatus::InvalidBinding;
            }
            f.transition.firstRequestId = 50;
            REQUIRE(PrepareAudioZoneTransition(f.transition, f.batch) == expected);
            REQUIRE(f.Ramp(0).requestId == 40);
            REQUIRE(f.Ramp(1).requestId == 41);
        }

        TEST_CASE("Zone preflight rejects malformed hierarchy, targets and ramps before publication", "[audio][zones]") {
            using enum AudioZoneStatus;
            ZoneFixture f;
            auto expected = InvalidHierarchy;
            SECTION("Cycle") {
                f.samples[0].region.parent = f.samples[1].region.id;
                f.samples[1].region.parent = f.samples[0].region.id;
            }
            SECTION("Missing parent") {
                f.samples[0].region.parent = AudioZoneId::Create(99).Value();
            }
            SECTION("Cross-subject nesting") {
                f.samples[0].region.parent = f.samples[2].region.id;
            }
            SECTION("Duplicate zone ID") {
                f.samples[1].region.id = f.samples[0].region.id;
                expected = InvalidRegion;
            }
            SECTION("Nonfinite distance") {
                f.samples[0].signedDistanceMetres = std::numeric_limits<float>::quiet_NaN();
                expected = InvalidRegion;
            }
            SECTION("Negative blend width") {
                f.samples[0].region.blendMetres = -1;
                expected = InvalidRegion;
            }
            SECTION("Duplicate target") {
                f.samples[0].region.targets = std::span(f.targets).first(2);
                expected = InvalidBinding;
            }
            SECTION("Out-of-range inactive target") {
                f.samples[2].signedDistanceMetres = 1;
                f.targets[2].value = -1;
                expected = InvalidBinding;
            }
            SECTION("Zero bindings") {
                f.transition.bindings = {};
                expected = InvalidBinding;
            }
            SECTION("Too-short ramp") {
                f.transition.durationFrames = 7;
                expected = InvalidTransition;
            }
            SECTION("Request ID overflow") {
                f.transition.firstRequestId = std::numeric_limits<std::uint64_t>::max();
                expected = InvalidTransition;
            }
            REQUIRE(PrepareAudioZoneTransition(f.transition, f.batch) == expected);
            REQUIRE(f.batch.commandCount == 0);
        }

        TEST_CASE("Maximum nested zone depth and full command capacity are admitted without truncation", "[audio][zones]") {
            ZoneFixture f;
            std::array<AudioZoneSample, MaximumAudioZones + 1> samples{};
            std::array<AudioAutomationParameter, MaximumScheduledAudioCommands + 1> lanes{};
            for (std::uint32_t i = 0; i < lanes.size(); ++i) {
                lanes[i] = f.lanes[0];
                lanes[i].address.send = AudioRouteId::Create(i + 9).Value();
            }
            for (std::uint32_t i = 0; i < samples.size(); ++i) {
                samples[i] = f.samples[0];
                samples[i].shape.slot = samples[i].region.shape.slot = i + 1;
                samples[i].region.id = AudioZoneId::Create(i + 1).Value();
                if (i != 0)
                    samples[i].region.parent = samples[i - 1].region.id;
            }
            f.transition.zones = std::span(samples).first(MaximumAudioZones);
            f.transition.bindings = std::span(lanes).first(MaximumScheduledAudioCommands);
            REQUIRE(PrepareAudioZoneTransition(f.transition, f.batch) == AudioZoneStatus::Ok);
            REQUIRE(f.batch.commandCount == MaximumScheduledAudioCommands);
            f.transition.bindings = lanes;
            REQUIRE(PrepareAudioZoneTransition(f.transition, f.batch) == AudioZoneStatus::Capacity);
            f.transition.bindings = f.lanes;
            f.transition.zones = samples;
            REQUIRE(PrepareAudioZoneTransition(f.transition, f.batch) == AudioZoneStatus::Capacity);
            REQUIRE(f.batch.commandCount == MaximumScheduledAudioCommands);
        }
    }  // namespace
}  // namespace Horo::Audio
