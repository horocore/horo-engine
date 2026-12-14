#include "Horo/Audio/AudioEventQueue.h"
#include "Horo/Audio/AudioProfilerCapture.h"

#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Audio {
    namespace {
        /** @brief Pair callback time at 2 s with engine time at 3 s and the 48 kHz sample cursor. */
        AudioProfilerAnchor Anchor() {
            const auto owner = AudioRuntimeId::Create(29).Value();
            return {.device = {{owner, 3, 5}, 1, 7},
                    .expected = {owner, 6, 2, 1, 13, 9},
                    .correlation =
                        {{owner, 6, 2, 1, 96'000, 48'000, {11, 2'000'000'000}}, 13, 9, 3'000'000'000, 2'000'000'000, 4'000'000'000},
                    .uncertaintyNanoseconds = 125'000};
        }
    }  // namespace

    TEST_CASE("Profiler retains actual underrun and deadline cursors independently of projected sample time", "[audio][profiler]") {
        const auto anchor = Anchor();
        auto created = AudioEventQueue::Create({.owner = anchor.expected.owner,
                                                .storageIdentity = AudioMemoryPoolId::Create(23).Value(),
                                                .commandEpoch = anchor.expected.epoch,
                                                .callbackEpoch = anchor.device,
                                                .clockDomain = 11,
                                                .slots = 4,
                                                .criticalSlots = 2,
                                                .budgetBytes = 64 * 1024});
        REQUIRE(created.HasValue());
        auto queue = std::move(created).Value();
        const AudioCallbackEvent underrun{anchor.device, 71'936, {11, 1'500'000'000}, AudioCallbackUnderrun{64}};
        const AudioCallbackEvent deadline{anchor.device,
                                          120'000,
                                          {11, 2'500'000'000},
                                          AudioCallbackFault{AudioCallbackFaultCode::DeadlineExceeded}};
        REQUIRE(queue.TryPublishDevice(underrun) == AudioEventPublishStatus::Published);
        REQUIRE(queue.TryPublishDevice(deadline) == AudioEventPublishStatus::Published);
        AudioControlEventRecord record;
        REQUIRE(queue.TryConsume(record));
        const auto early = CaptureAudioProfilerPoint(anchor, std::get<AudioCallbackEvent>(record.event));
        REQUIRE(early);
        CHECK(early->event.sampleFrame == 71'936);
        CHECK(early->engineTime.clockDomain == 13);
        CHECK(early->engineTime.nanoseconds == 2'500'000'000);
        CHECK(early->earliestFrame == 71'994);
        CHECK(early->latestFrame == 72'006);
        REQUIRE(queue.TryConsume(record));
        const auto late = CaptureAudioProfilerPoint(anchor, std::get<AudioCallbackEvent>(record.event));
        REQUIRE(late);
        CHECK(late->engineTime.nanoseconds == 3'500'000'000);
        CHECK(late->earliestFrame == 119'994);
        CHECK(late->latestFrame == 120'006);
        CHECK(std::get<AudioCallbackFault>(late->event.fact).code == AudioCallbackFaultCode::DeadlineExceeded);
    }

    TEST_CASE("A shared profiler clock must include the recorded callback timestamp in its uncertainty", "[audio][profiler]") {
        auto anchor = Anchor();
        auto &snapshot = anchor.correlation;
        snapshot.producerClockDomain = snapshot.clock.observedAt.clockDomain;
        anchor.expected.producerClockDomain = snapshot.producerClockDomain;
        snapshot.validFromNanoseconds = 1'000'000'000;
        const AudioCallbackEvent event{anchor.device, 96'000, snapshot.clock.observedAt, AudioCallbackUnderrun{}};
        const auto observed = event.timestamp.nanoseconds;
        SECTION("Engine observation leads") {
            snapshot.producerNanoseconds = observed + anchor.uncertaintyNanoseconds;
            REQUIRE(CaptureAudioProfilerPoint(anchor, event));
            ++snapshot.producerNanoseconds;
        }
        SECTION("Engine observation trails") {
            snapshot.producerNanoseconds = observed - anchor.uncertaintyNanoseconds;
            REQUIRE(CaptureAudioProfilerPoint(anchor, event));
            --snapshot.producerNanoseconds;
        }
        CHECK_FALSE(CaptureAudioProfilerPoint(anchor, event));
    }

    TEST_CASE("Profiler rejects stale identities and incomplete uncertainty intervals", "[audio][profiler]") {
        auto anchor = Anchor();
        AudioCallbackEvent event{anchor.device, 96'000, {11, 2'000'000'000}, AudioCallbackUnderrun{}};
        REQUIRE(CaptureAudioProfilerPoint(anchor, event));
        SECTION("Reopened device") {
            ++event.epoch.callbackEpoch;
        }
        SECTION("Rewound transport") {
            ++anchor.expected.discontinuityRevision;
        }
        SECTION("Foreign timestamp") {
            ++event.timestamp.clockDomain;
        }
        SECTION("Paused") {
            anchor.correlation.clock.state = AudioSampleClockState::Paused;
        }
        SECTION("Outside left boundary") {
            event.timestamp.nanoseconds = 1'000'000'000;
        }
        SECTION("Outside right boundary") {
            event.timestamp.nanoseconds = 3'000'000'000;
        }
        SECTION("Overflow") {
            event.timestamp.nanoseconds = std::numeric_limits<std::uint64_t>::max();
        }
        SECTION("Underflow") {
            anchor.correlation.producerNanoseconds = 1;
            anchor.correlation.validFromNanoseconds = 0;
            event.timestamp.nanoseconds = 0;
        }
        CHECK_FALSE(CaptureAudioProfilerPoint(anchor, event));
    }
}  // namespace Horo::Audio
