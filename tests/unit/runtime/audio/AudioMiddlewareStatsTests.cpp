#include "AllocationProbe.h"
#include "Horo/Audio/AudioMiddlewareStats.h"

#include <catch2/catch_test_macros.hpp>
#include <thread>

namespace Horo::Audio {
    namespace {
        using Status = MiddlewareStatsStatus;
        using Availability = MiddlewareAvailability;

        struct StatsFixture final {
            AudioRuntimeId owner{AudioRuntimeId::Create(29).Value()};
            AudioMiddlewareStatsScope scope{AudioContributionId::Create(9).Value(),
                                            AudioMiddlewareModel::EventBridge,
                                            {{owner, 3, 5}, 1, 7},
                                            12,
                                            14};
            AudioClockCorrelationSnapshot clock{{owner, 6, 2, 1, 96'000, 48'000, {11, 2'000'000'000}},
                                                13,
                                                9,
                                                3'000'000'000,
                                                2'000'000'000,
                                                4'000'000'000};
            AudioMiddlewareStatsBridge bridge{scope};
            AudioMiddlewareStatsSnapshot observation{};
            AudioMiddlewareStatsReport report{};

            StatsFixture() {
                observation.scope = scope;
                observation.revision = 1;
                observation.provenance = MiddlewareProvenance::Simulation;
                observation.timestamp = MiddlewareTimestamp{{owner, 6, 2, 1, 13, 9}, 3'500'000'000};
            }
        };
    }  // namespace

    TEST_CASE("Middleware maps producer time independently of measured zero and unsupported counters", "[audio][middleware][stats]") {
        StatsFixture f;
        auto &s = f.observation;
        s.sampleFrame = {Availability::Measured, 0};
        s.physical = {Availability::Unsupported, 0};
        s.callbackLoadPpm = {Availability::Measured, 1'250'000};
        REQUIRE(f.bridge.Publish(s) == Status::Published);
        s.sampleFrame.value = 7;
        REQUIRE(f.bridge.Consume(f.clock, f.report) == Status::Consumed);
        REQUIRE(f.report.snapshot.sampleFrame.availability == Availability::Measured);
        REQUIRE(f.report.snapshot.sampleFrame.value == 0);
        REQUIRE(f.report.snapshot.physical.availability == Availability::Unsupported);
        REQUIRE(f.report.snapshot.active.availability == Availability::Unknown);
        REQUIRE(f.report.snapshot.callbackLoadPpm.value == 1'250'000);
        REQUIRE(f.report.correlation.has_value());
        REQUIRE(f.report.correlation->status == AudioClockMappingStatus::Mapped);
        REQUIRE(f.report.correlation->sampleFrame == 120'000);
        ++s.revision;
        REQUIRE(f.bridge.Publish(s) == Status::Published);
        ++f.clock.clock.discontinuityRevision;
        REQUIRE(f.bridge.Consume(f.clock, f.report) == Status::Consumed);
        REQUIRE(f.report.correlation->status == AudioClockMappingStatus::StaleClock);
        REQUIRE(f.report.snapshot.sampleFrame.value == 7);
        s.timestamp.reset();
        ++s.revision;
        REQUIRE(f.bridge.Publish(s) == Status::Published);
        REQUIRE(f.bridge.Consume(f.clock, f.report) == Status::Consumed);
        REQUIRE_FALSE(f.report.correlation);
    }

    TEST_CASE("Middleware rejects foreign generations and malformed measurements without consuming a revision",
              "[audio][middleware][stats]") {
        StatsFixture f;
        auto &s = f.observation;
        for (auto *generation :
             {&s.scope.contentGeneration, &s.scope.adapterGeneration, &s.scope.device.callbackEpoch, &s.scope.device.formatRevision}) {
            ++*generation;
            REQUIRE(f.bridge.Publish(s) == Status::Stale);
            --*generation;
        }
        s.scope.model = AudioMiddlewareModel::BackendReplacement;
        REQUIRE(f.bridge.Publish(s) == Status::Stale);
        s.scope = f.scope;
        s.streamPressurePpm = {Availability::Measured, 1'000'001};
        REQUIRE(f.bridge.Publish(s) == Status::Invalid);
        --s.streamPressurePpm.value;
        s.memoryBytes = {Availability::Unsupported, 1};
        REQUIRE(f.bridge.Publish(s) == Status::Invalid);
        s.memoryBytes = {Availability::Measured, 1};
        REQUIRE(f.bridge.Publish(s) == Status::Published);
        REQUIRE(f.bridge.Consume(f.clock, f.report) == Status::Consumed);
        REQUIRE(f.bridge.Publish(s) == Status::Stale);
        REQUIRE(f.bridge.Consume(f.clock, f.report) == Status::Empty);
        REQUIRE(f.report.snapshot.memoryBytes.value == 1);
    }

    TEST_CASE("Incomplete middleware clock identities leave the same revision retryable", "[audio][middleware][stats]") {
        using Clock = AudioClockExpectation;
        for (const auto field : {&Clock::epoch, &Clock::clockGeneration, &Clock::discontinuityRevision, &Clock::producerClockDomain,
                                 &Clock::producerGeneration}) {
            StatsFixture f;
            auto incomplete = f.observation;
            incomplete.timestamp->expected.*field = 0;
            CHECK(f.bridge.Publish(incomplete) == Status::Invalid);
            CHECK(f.bridge.Consume(f.clock, f.report) == Status::Empty);
            CHECK(f.bridge.Publish(f.observation) == Status::Published);
            CHECK(f.bridge.Consume(f.clock, f.report) == Status::Consumed);
            REQUIRE(f.report.correlation);
            CHECK(f.report.correlation->status == AudioClockMappingStatus::Mapped);
            CHECK(f.report.transportDrops == 0);
        }
    }

    TEST_CASE("Telemetry pressure drops only new measurements and never blocks the callback owner", "[audio][middleware][stats]") {
        StatsFixture f;
        Status first{}, second{}, wrong{};
        std::size_t allocations{}, frees{};
        std::thread producer([&] {
            auto &s = f.observation;
            const auto before = Tests::AllocationProbe::Count();
            const auto released = Tests::AllocationProbe::FreeCount();
            first = f.bridge.Publish(s);
            ++s.revision;
            second = f.bridge.Publish(s);
            allocations = Tests::AllocationProbe::Count() - before;
            frees = Tests::AllocationProbe::FreeCount() - released;
            wrong = f.bridge.Consume(f.clock, f.report);
        });
        producer.join();
        REQUIRE(first == Status::Published);
        REQUIRE(second == Status::Full);
        REQUIRE(wrong == Status::WrongThread);
        REQUIRE(allocations == 0);
        REQUIRE(frees == 0);
        REQUIRE(f.bridge.Consume(f.clock, f.report) == Status::Consumed);
        REQUIRE(f.report.snapshot.revision == 1);
        REQUIRE(f.report.transportDrops == 1);
    }
}  // namespace Horo::Audio
