#include "Horo/Audio/AudioOutputPolicy.h"

#include <catch2/catch_test_macros.hpp>
#include <cmath>

namespace Horo::Audio {
    namespace {
        struct OutputFixture final {
            AudioBackendProbe probe;
            AudioDeviceSnapshot devices;
            AudioDeviceFormatRequest request;
            AudioNegotiatedDeviceFormat format;
            AudioOutputCandidate candidate;

            OutputFixture(const std::uint64_t token, const std::uint32_t rate) : candidate{probe, devices, request, format, {}, {}, token} {
                const auto owner = AudioRuntimeId::Create(token).Value();
                const AudioDeviceId id{owner, 1, 1};
                probe.compiled = true;
                probe.hostSupported = true;
                probe.availability = AudioBackendAvailability::Available;
                probe.revision = 1;
                probe.features.fill(AudioCapabilitySupport::Unsupported);
                devices.owner = owner;
                devices.revision = 2;
                devices.devices = {{id, "Headless", AudioDeviceClass::Headless}};
                request.device = id;
                request.preferred = {rate, MakeAudioSpeakerLayout(AudioSpeakerPreset::Stereo)};
                request.period = {64, 128, 256};
                format.device = id;
                format.discoveryRevision = 2;
                format.formatRevision = 3;
                format.effective = request.preferred;
                format.nativeSignal = request.preferred;
                format.nativeChannelForHoro = {0, 1};
                format.callbackFrames = 128;
                candidate.epoch = {id, 3, 5};
                candidate.clock = {owner, 5, 6, 7, 8, 9};
            }

            AudioOutputClockWindow Window(const std::uint64_t startFrame, const std::uint64_t frames) const {
                const auto &clock = candidate.clock;
                const auto observation = [&](const std::uint64_t frame, const std::uint64_t producerTime) {
                    return AudioClockCorrelationSnapshot{.clock = {clock.owner,
                                                                   clock.epoch,
                                                                   clock.clockGeneration,
                                                                   clock.discontinuityRevision,
                                                                   frame,
                                                                   format.effective.sampleRate,
                                                                   {candidate.endpoint, producerTime + candidate.endpoint * 100}},
                                                         .producerClockDomain = clock.producerClockDomain,
                                                         .producerGeneration = clock.producerGeneration,
                                                         .producerNanoseconds = producerTime,
                                                         .validFromNanoseconds = producerTime,
                                                         .validThroughNanoseconds = producerTime};
                };
                return {observation(startFrame, 0), observation(startFrame + frames, 1'000'000'000)};
            }
        };

        constexpr AudioOutputPolicy Pair{AudioOutputMode::GameAndPreview, {2048, 192'000}, AudioCapabilitySupport::Available};
    }  // namespace

    TEST_CASE("Game and preview route exclusively to their own epochs within combined budgets", "[audio][outputs]") {
        OutputFixture game(1, 48'000), preview(2, 48'000);
        auto policy = Pair;
        const auto plan = PlanAudioOutputs(policy, game.candidate, &preview.candidate);
        REQUIRE(plan.status == AudioOutputStatus::Accepted);
        REQUIRE(plan.cost.callbackBytes == policy.limits.callbackBytes);
        REQUIRE(plan.cost.samplesPerSecond == policy.limits.samplesPerSecond);
        REQUIRE(plan.RoutesTo(AudioOutputRole::Game, game.candidate.epoch));
        REQUIRE(plan.RoutesTo(AudioOutputRole::Preview, preview.candidate.epoch));
        REQUIRE_FALSE(plan.RoutesTo(AudioOutputRole::Game, preview.candidate.epoch));
        REQUIRE_FALSE(plan.RoutesTo(AudioOutputRole::Preview, game.candidate.epoch));
        auto stale = preview.candidate.epoch;
        ++stale.callbackEpoch;
        REQUIRE_FALSE(plan.RoutesTo(AudioOutputRole::Preview, stale));
        SECTION("block ceiling") {
            --policy.limits.callbackBytes;
        }
        SECTION("nominal signal ceiling") {
            --policy.limits.samplesPerSecond;
        }
        const auto over = PlanAudioOutputs(policy, game.candidate, &preview.candidate);
        REQUIRE(over.status == AudioOutputStatus::BudgetExceeded);
        REQUIRE_FALSE(over.game);
        REQUIRE_FALSE(over.preview);
    }

    TEST_CASE("Unavailable concurrent output requires an explicit preview-disable policy", "[audio][outputs]") {
        OutputFixture game(1, 48'000), preview(2, 44'100);
        auto policy = Pair;
        using enum AudioCapabilitySupport;
        for (const auto support : {Unknown, Unsupported, Unavailable}) {
            policy.concurrent = support;
            policy.fallback = AudioPreviewFallback::Reject;
            const auto rejected = PlanAudioOutputs(policy, game.candidate, &preview.candidate);
            REQUIRE(rejected.status == AudioOutputStatus::UnsupportedConcurrent);
            REQUIRE_FALSE(rejected.game);
            REQUIRE_FALSE(rejected.preview);
            policy.fallback = AudioPreviewFallback::DisableUnsupportedPreview;
            const auto degraded = PlanAudioOutputs(policy, game.candidate);
            REQUIRE(degraded.status == AudioOutputStatus::PreviewDisabled);
            REQUIRE(degraded.cost.callbackBytes == 1024);
            REQUIRE(degraded.cost.samplesPerSecond == 96'000);
            REQUIRE(degraded.RoutesTo(AudioOutputRole::Game, game.candidate.epoch));
            REQUIRE_FALSE(degraded.RoutesTo(AudioOutputRole::Preview, game.candidate.epoch));
            REQUIRE_FALSE(degraded.preview);
        }
        policy.concurrent = AudioCapabilitySupport::Available;
        REQUIRE(PlanAudioOutputs(policy, game.candidate).status == AudioOutputStatus::InvalidPreview);
        policy.mode = AudioOutputMode::GameOnly;
        REQUIRE(PlanAudioOutputs(policy, game.candidate).status == AudioOutputStatus::Accepted);
        REQUIRE(PlanAudioOutputs(policy, game.candidate, &preview.candidate).status == AudioOutputStatus::InvalidRequest);
    }

    TEST_CASE("Explicit fallback never hides invalid selections or creates a software mirror", "[audio][outputs]") {
        OutputFixture game(1, 48'000), preview(2, 44'100);
        auto policy = Pair;
        policy.fallback = AudioPreviewFallback::DisableUnsupportedPreview;
        auto alias = game.candidate;
        alias.endpoint = 2;
        REQUIRE(PlanAudioOutputs(policy, game.candidate, &alias).status == AudioOutputStatus::DuplicateEndpoint);
        auto expected = AudioOutputStatus::InvalidPreview;
        SECTION("alias across runtimes") {
            preview.candidate.endpoint = game.candidate.endpoint;
            expected = AudioOutputStatus::DuplicateEndpoint;
        }
        SECTION("unknown endpoint") {
            preview.candidate.endpoint = 0;
        }
        SECTION("stale discovery") {
            ++preview.devices.revision;
        }
        SECTION("stale generation") {
            ++preview.candidate.epoch.device.generation;
        }
        SECTION("callback mismatch") {
            ++preview.candidate.clock.epoch;
        }
        SECTION("invalid game") {
            ++game.candidate.epoch.formatRevision;
            expected = AudioOutputStatus::InvalidGame;
        }
        SECTION("software mirror") {
            policy.mode = AudioOutputMode::MirrorGame;
            expected = AudioOutputStatus::UnsupportedMirror;
        }
        const auto plan = PlanAudioOutputs(policy, game.candidate, &preview.candidate);
        REQUIRE(plan.status == expected);
        REQUIRE_FALSE(plan.game);
        REQUIRE_FALSE(plan.preview);
    }

    TEST_CASE("Native aggregate requires explicit endpoint and backend support and creates one route", "[audio][outputs]") {
        OutputFixture game(1, 48'000);
        auto policy = Pair;
        policy.mode = AudioOutputMode::NativeAggregate;
        game.candidate.nativeAggregate = true;
        REQUIRE(PlanAudioOutputs(policy, game.candidate).status == AudioOutputStatus::UnsupportedAggregate);
        game.probe.backend = game.devices.backend = AudioBackendKind::CoreAudio;
        game.devices.devices.front().deviceClass = AudioDeviceClass::Virtual;
        game.probe.features[static_cast<std::size_t>(AudioBackendCapability::AggregateDevices)] = AudioCapabilitySupport::Available;
        const auto plan = PlanAudioOutputs(policy, game.candidate);
        REQUIRE(plan.status == AudioOutputStatus::Accepted);
        REQUIRE(plan.game);
        REQUIRE_FALSE(plan.preview);
        game.candidate.nativeAggregate = false;
        REQUIRE(PlanAudioOutputs(policy, game.candidate).status == AudioOutputStatus::UnsupportedAggregate);
    }

    TEST_CASE("Relative drift uses independent clock advances over a common producer interval", "[audio][outputs]") {
        OutputFixture game(1, 48'000), preview(2, 44'100);
        const auto plan = PlanAudioOutputs(Pair, game.candidate, &preview.candidate);
        const auto primary = game.Window(48'000, 48'000);
        auto secondary = preview.Window(9'000'000, 44'100);
        REQUIRE(EstimateAudioOutputDriftPpm(plan, primary, secondary) == 0.0);
        auto fast = preview.Window(9'000'000, 44'541);
        const auto drift = EstimateAudioOutputDriftPpm(plan, primary, fast);
        REQUIRE(drift);
        REQUIRE(std::abs(*drift - 10'000.0) < 1e-6);
        {
            OutputFixture sameRate(2, 48'000);
            const auto pair = PlanAudioOutputs(Pair, game.candidate, &sameRate.candidate);
            const auto slow = EstimateAudioOutputDriftPpm(pair, primary, sameRate.Window(20, 47'952));
            REQUIRE(slow);
            REQUIRE(std::abs(*slow + 1'000.0) < 1e-6);
        }
        {
            ++preview.candidate.clock.producerClockDomain;
            const auto unrelated = PlanAudioOutputs(Pair, game.candidate, &preview.candidate);
            REQUIRE(unrelated.status == AudioOutputStatus::Accepted);
            REQUIRE_FALSE(EstimateAudioOutputDriftPpm(unrelated, primary, preview.Window(0, 44'100)));
        }
    }

    TEST_CASE("A replaced preview route requires a matching independent clock before dispatch or drift estimation", "[audio][outputs]") {
        OutputFixture game(1, 48'000), preview(2, 48'000);
        auto plan = PlanAudioOutputs(Pair, game.candidate, &preview.candidate);
        REQUIRE(plan.status == AudioOutputStatus::Accepted);
        const auto primary = game.Window(0, 48'000);
        auto secondary = preview.Window(0, 48'000);
        SECTION("device reopened before its clock was replaced") {
            ++plan.preview->epoch.callbackEpoch;
        }
        SECTION("preview destination inherited a foreign runtime") {
            plan.preview->epoch.device.owner = AudioRuntimeId::Create(3).Value();
        }
        SECTION("preview has no selected rate") {
            plan.preview->sampleRate = 0;
        }
        SECTION("preview exceeds the supported rate") {
            plan.preview->sampleRate = MaximumAudioSampleRate + 1;
        }
        SECTION("preview accidentally aliases the game route") {
            plan.preview = plan.game;
            secondary = primary;
        }
        CHECK_FALSE(plan.RoutesTo(AudioOutputRole::Preview, plan.preview->epoch));
        CHECK_FALSE(EstimateAudioOutputDriftPpm(plan, primary, secondary));
        CHECK(plan.RoutesTo(AudioOutputRole::Game, game.candidate.epoch));
    }

    TEST_CASE("A preview cannot outlive an incomplete game route", "[audio][outputs]") {
        OutputFixture game(1, 48'000), preview(2, 44'100);
        auto plan = PlanAudioOutputs(Pair, game.candidate, &preview.candidate);
        REQUIRE(plan.status == AudioOutputStatus::Accepted);
        SECTION("game format revision is missing") {
            plan.game->epoch.formatRevision = 0;
        }
        SECTION("game rate is below the supported range") {
            plan.game->sampleRate = MinimumAudioSampleRate - 1;
        }
        CHECK_FALSE(plan.RoutesTo(AudioOutputRole::Game, plan.game->epoch));
        CHECK_FALSE(plan.RoutesTo(AudioOutputRole::Preview, preview.candidate.epoch));
        CHECK_FALSE(EstimateAudioOutputDriftPpm(plan, game.Window(0, 48'000), preview.Window(0, 44'100)));
    }

    TEST_CASE("Incomparable output clock observations leave drift unknown", "[audio][outputs]") {
        OutputFixture game(1, 48'000), preview(2, 44'100);
        const auto plan = PlanAudioOutputs(Pair, game.candidate, &preview.candidate);
        const auto primary = game.Window(48'000, 48'000);
        auto secondary = preview.Window(9'000'000, 44'100);
        SECTION("pause") {
            secondary.last.clock.state = AudioSampleClockState::Paused;
        }
        SECTION("discontinuity") {
            ++secondary.last.clock.discontinuityRevision;
        }
        SECTION("clock reset") {
            ++secondary.first.clock.generation;
        }
        SECTION("epoch change") {
            ++secondary.last.clock.epoch;
        }
        SECTION("rate change") {
            ++secondary.last.clock.sampleRate;
        }
        SECTION("backward cursor") {
            secondary.last.clock.sampleFrame = 0;
        }
        SECTION("different local clock") {
            ++secondary.last.clock.observedAt.clockDomain;
        }
        SECTION("different interval") {
            ++secondary.last.producerNanoseconds;
            ++secondary.last.validThroughNanoseconds;
        }
        REQUIRE_FALSE(EstimateAudioOutputDriftPpm(plan, primary, secondary));
    }
}  // namespace Horo::Audio
