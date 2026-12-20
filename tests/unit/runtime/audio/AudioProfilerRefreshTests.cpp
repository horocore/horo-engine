#include "AllocationProbe.h"
#include "Horo/Audio/AudioMetrics.h"

#include <barrier>
#include <catch2/catch_test_macros.hpp>
#include <thread>
#include <utility>

namespace Horo::Audio {
    namespace {
        using enum AudioProfilerSampleState;
        constexpr auto Voices = static_cast<std::size_t>(AudioMetricGauge::ActiveVoices);
        constexpr auto Duration = static_cast<std::size_t>(AudioMetricTiming::CallbackDuration);
        constexpr auto Depth = static_cast<std::size_t>(AudioMetricGauge::ExtractionQueueDepth);

        TEST_CASE("Profiler readers distinguish a zero observation from an absent or repeated value", "[audio][profiler][refresh]") {
            AudioMetrics metrics{1, true};
            AudioProfilerFrame first, second;
            REQUIRE(metrics.TryRefresh(first));
            CHECK(first.gauges[Voices].state == Unavailable);
            CHECK(first.timings[Duration].state == Unavailable);
            REQUIRE(metrics.ObserveGauge(AudioMetricGauge::ActiveVoices, 0));
            REQUIRE(metrics.ObserveTiming(AudioMetricTiming::CallbackDuration, 0));
            const auto before = Tests::AllocationProbe::Count();
            const auto frees = Tests::AllocationProbe::FreeCount();
            const bool published = metrics.Publish();
            const bool refreshed = metrics.TryRefresh(first);
            const auto after = Tests::AllocationProbe::Count();
            const auto released = Tests::AllocationProbe::FreeCount();
            REQUIRE(published);
            REQUIRE(refreshed);
            CHECK(after == before);
            CHECK(released == frees);
            CHECK(first.gauges[Voices].state == Current);
            CHECK(first.gauges[Voices].value == 0);
            CHECK(first.timings[Duration].state == Current);
            REQUIRE(metrics.TryRefresh(first));
            CHECK(first.gauges[Voices].state == Stale);
            CHECK(first.timings[Duration].state == Stale);
            REQUIRE(metrics.TryRefresh(second));
            CHECK(second.gauges[Voices].state == Current);
            REQUIRE(metrics.ObserveGauge(AudioMetricGauge::ActiveVoices, 0));
            REQUIRE(metrics.Publish());
            REQUIRE(metrics.TryRefresh(first));
            CHECK(first.gauges[Voices].state == Current);
            CHECK(first.timings[Duration].state == Stale);
            REQUIRE_FALSE(metrics.ObserveGauge(AudioMetricGauge::ActiveVoices, -1));
            REQUIRE(metrics.Publish());
            REQUIRE(metrics.TryRefresh(first));
            CHECK(first.invalidObservations == 1);
            CHECK(first.gauges[Voices].state == Stale);
        }

        TEST_CASE("A memory sample above its own peak leaves profiler gauges stale", "[audio][profiler][refresh]") {
            constexpr auto Used = static_cast<std::size_t>(AudioMetricGauge::MemoryUsedBytes);
            constexpr auto Failures = static_cast<std::size_t>(AudioMetricCounter::MemoryAllocationFailures);
            AudioMetrics metrics{1, true};
            AudioProfilerFrame frame;
            std::array sources{AudioMetricMemorySource{1, {128, 64, 64, 1}}};
            REQUIRE(metrics.ObserveMemory(sources));
            REQUIRE(metrics.Publish());
            REQUIRE(metrics.TryRefresh(frame));
            REQUIRE(frame.gauges[Used].state == Current);

            sources[0].stats = {128, 65, 64, 2};
            CHECK_FALSE(metrics.ObserveMemory(sources));
            REQUIRE(metrics.Publish());
            REQUIRE(metrics.TryRefresh(frame));
            CHECK(frame.invalidObservations == 1);
            CHECK(frame.gauges[Used].state == Stale);
            CHECK(frame.gauges[Used].value == 64);
            CHECK(frame.counters[Failures] == 1);

            sources[0].stats.peakBytes = 65;
            REQUIRE(metrics.ObserveMemory(sources));
            REQUIRE(metrics.Publish());
            REQUIRE(metrics.TryRefresh(frame));
            CHECK(frame.gauges[Used].state == Current);
            CHECK(frame.gauges[Used].value == 65);
            CHECK(frame.counters[Failures] == 2);
        }

        TEST_CASE("Impossible queue depths preserve profiler readings and the event loss cursor", "[audio][profiler][refresh]") {
            constexpr auto Events = static_cast<std::size_t>(AudioMetricGauge::EventQueueDepth);
            constexpr auto Commands = static_cast<std::size_t>(AudioMetricGauge::CommandQueueDepth);
            AudioMetrics metrics{1, true};
            AudioProfilerFrame frame;
            REQUIRE(metrics.ObserveEventQueue(1, {.depth = MaximumAudioEventSlots, .droppedTelemetry = 3}));
            REQUIRE(metrics.ObserveCommandQueue({MaximumAudioCommandSlots, MaximumAudioCommandSlots}));
            REQUIRE(metrics.Publish());
            REQUIRE(metrics.TryRefresh(frame));
            CHECK(frame.gauges[Events].state == Current);
            CHECK(frame.gauges[Commands].state == Current);
            CHECK(frame.eventDrops == 3);

            CHECK_FALSE(metrics.ObserveEventQueue(2, {.depth = MaximumAudioEventSlots + 1, .droppedTelemetry = 20}));
            CHECK_FALSE(metrics.ObserveCommandQueue({MaximumAudioCommandSlots + 1, 0}));
            CHECK_FALSE(metrics.ObserveCommandQueue({0, MaximumAudioCommandSlots + 1}));
            REQUIRE(metrics.Publish());
            REQUIRE(metrics.TryRefresh(frame));
            CHECK(frame.invalidObservations == 3);
            CHECK(frame.gauges[Events].state == Stale);
            CHECK(frame.gauges[Events].value == MaximumAudioEventSlots);
            CHECK(frame.gauges[Commands].state == Stale);
            CHECK(frame.gauges[Commands].value == 2 * MaximumAudioCommandSlots);
            CHECK(frame.eventDrops == 0);

            REQUIRE(metrics.ObserveEventQueue(1, {.depth = 1, .droppedTelemetry = 4}));
            REQUIRE(metrics.Publish());
            REQUIRE(metrics.TryRefresh(frame));
            CHECK(frame.eventDrops == 1);
            CHECK(frame.gauges[Events].state == Current);
            CHECK(frame.gauges[Events].value == 1);
        }

        TEST_CASE("Profiler reports source loss separately from skipped revisions and coalescing", "[audio][profiler][refresh]") {
            AudioMetrics metrics{7, true};
            AudioProfilerFrame frame;
            const AudioDeviceEpoch epoch{{AudioRuntimeId::Create(7).Value(), 1, 1}, 1, 1};
            auto prepared = AudioMetricExtractionQueue::Create({epoch, 2, 2 * sizeof(AudioExtractionRecord), 8});
            REQUIRE(prepared.HasValue());
            auto queue = std::move(prepared).Value();
            REQUIRE(metrics.Publish());
            REQUIRE(metrics.TryRefresh(frame));
            REQUIRE(queue.TryRecord({epoch, 1, AudioExtractionKind::CallbackDuration, 0.1}) == AudioExtractionStatus::Queued);
            REQUIRE(queue.TryRecord({epoch, 1, AudioExtractionKind::MixerDuration, 0.05}) == AudioExtractionStatus::Queued);
            REQUIRE(queue.Flush() == 2);
            REQUIRE(queue.TryRecord({epoch, 2, AudioExtractionKind::EffectDuration, 0.01}) == AudioExtractionStatus::Queued);
            REQUIRE(queue.TryRecord({epoch, 2, AudioExtractionKind::EffectDuration, 0.02}) == AudioExtractionStatus::Coalesced);
            REQUIRE(queue.Flush() == 0);
            REQUIRE(metrics.ObserveExtractionQueue(1, queue.Stats()));
            REQUIRE(metrics.Publish());
            AudioExtractionRecord item;
            while (queue.TryConsume(item))
                REQUIRE(metrics.ObserveExtractedRecord(item));
            REQUIRE(metrics.ObserveEventQueue(1, {.droppedTelemetry = 3, .criticalRetries = 5}));
            REQUIRE(metrics.Publish());
            REQUIRE(metrics.TryRefresh(frame));
            CHECK(frame.skippedPublications == 1);
            CHECK(frame.extractionDrops == 2);
            CHECK(frame.eventDrops == 3);
            CHECK(frame.timings[Duration].state == Current);
            CHECK(frame.timings[static_cast<std::size_t>(AudioMetricTiming::EffectDuration)].state == Unavailable);
            CHECK(frame.gauges[Depth].state == Stale);
            REQUIRE(metrics.TryRefresh(frame));
            CHECK(frame.skippedPublications == 0);
            CHECK(frame.extractionDrops == 0);
            CHECK(frame.eventDrops == 0);
            REQUIRE(metrics.ObserveExtractionQueue(2, {.dropped = 1}));
            REQUIRE(metrics.Publish());
            REQUIRE(metrics.TryRefresh(frame));
            CHECK(frame.extractionDrops == 1);
            CHECK(frame.gauges[Depth].state == Current);
            CHECK(frame.gauges[Depth].value == 0);
            queue.Close();
            REQUIRE(queue.IsDrained());
        }

        TEST_CASE("Closing retains stale profiler evidence and preserves the OBS retirement reset", "[audio][profiler][refresh]") {
            AudioMetrics metrics{1, true};
            AudioProfilerFrame frame;
            REQUIRE(metrics.ObserveGauge(AudioMetricGauge::ActiveVoices, 5));
            REQUIRE(metrics.ObserveTiming(AudioMetricTiming::CallbackDuration, 0.03));
            REQUIRE(metrics.ObserveExtractionQueue(1, {.dropped = 4}));
            REQUIRE(metrics.Publish());
            REQUIRE(metrics.Close());
            const auto final = metrics.Snapshot();
            CHECK(final.closed);
            CHECK(final.gauges[Voices] == 0);
            CHECK(final.gaugeAvailable[Voices]);
            REQUIRE(metrics.TryRefresh(frame));
            CHECK(frame.closed);
            CHECK(frame.extractionDrops == 4);
            CHECK(frame.gauges[Voices].state == Stale);
            CHECK(frame.gauges[Voices].value == 5);
            CHECK(frame.timings[Duration].state == Stale);
            CHECK(frame.timings[Duration].value == 0.03);
            AudioMetrics disabled{2, false};
            REQUIRE(disabled.Publish());
            REQUIRE(disabled.TryRefresh(frame));
            CHECK_FALSE(frame.enabled);
            CHECK_FALSE(frame.closed);
            CHECK(frame.gauges[Voices].state == Unavailable);
            CHECK(frame.extractionDrops == 0);
            AudioMetrics replacement{3, true};
            REQUIRE(replacement.ObserveExtractionQueue(1, {.dropped = 1}));
            REQUIRE(replacement.Publish());
            REQUIRE(replacement.TryRefresh(frame));
            CHECK(frame.extractionDrops == 1);
            CHECK(frame.skippedPublications == 0);
        }

        TEST_CASE("Concurrent profiler and OBS readers see whole publications during repeated slot reuse", "[audio][profiler][refresh]") {
            AudioMetrics metrics{3, true};
            constexpr std::uint64_t Count = 30'000;
            std::barrier start{3};
            bool coherent = true;
            bool retained = true;
            std::thread profiler([&] {
                AudioProfilerFrame frame;
                start.arrive_and_wait();
                for (std::uint64_t i = 0; i < Count; ++i) {
                    const auto prior = frame.revision;
                    if (!metrics.TryRefresh(frame)) {
                        retained &= prior == frame.revision;
                        continue;
                    }
                    const auto revision = frame.revision;
                    const auto state = !revision ? Unavailable : revision == prior ? Stale : Current;
                    retained &= revision >= prior && frame.gauges[Voices].state == state && frame.timings[Duration].state == state &&
                                frame.gauges[Voices].value == revision && frame.timings[Duration].value == revision * 2;
                }
            });
            std::thread obs([&] {
                start.arrive_and_wait();
                std::uint64_t previous{};
                for (std::uint64_t i = 0; i < Count; ++i) {
                    const auto sample = metrics.Snapshot();
                    coherent &= sample.revision >= previous && sample.gauges[Voices] == sample.revision &&
                                sample.timingSequence[Duration] == sample.revision && sample.timings[Duration] == sample.revision * 2;
                    previous = sample.revision;
                }
            });
            start.arrive_and_wait();
            bool published = true;
            for (std::uint64_t i = 1; i <= Count; ++i) {
                published &= metrics.ObserveGauge(AudioMetricGauge::ActiveVoices, static_cast<double>(i));
                published &= metrics.ObserveTiming(AudioMetricTiming::CallbackDuration, static_cast<double>(i * 2));
                published &= metrics.Publish();
                const auto owner = metrics.Snapshot();
                published &= owner.revision == i && owner.gauges[Voices] == i;
            }
            profiler.join();
            obs.join();
            CHECK(published);
            CHECK(retained);
            CHECK(coherent);
            CHECK(metrics.Snapshot().revision == Count);
        }
    }  // namespace
}  // namespace Horo::Audio
