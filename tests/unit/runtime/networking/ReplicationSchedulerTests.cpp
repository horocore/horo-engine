#include "Horo/Network/ReplicationScheduler.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Network {
    namespace {
        struct SchedulingFixture {
            InterestQuery cut{NetworkSessionGeneration::Create(1).Value(), ReplicationAuthorityEpoch::Create(2).Value(),
                              NetworkPeerId::Create(3).Value(), 1, 1};
            NetworkProjectSettingsInput input = DefaultNetworkProjectSettings(NetworkProjectSettingsId::Create(1).Value()).Value();
            ReplicationAllowance limits{2, 10, 3, 7};
            std::array<ReplicationDecision, 4> output{};

            ReplicationScheduler Make() const {
                return ReplicationScheduler::Create(NetworkProjectSettings::Create(input).Value(), cut, limits).Value();
            }

            ReplicationCandidate Item(std::uint64_t id, ReplicationTraffic traffic = ReplicationTraffic::State) const {
                return {NetworkObjectId::Create(cut.authority, id, 1).Value(), traffic, 1, 1, 1, 5, 1, 3};
            }
        };
    }  // namespace

    TEST_CASE_METHOD(SchedulingFixture, "Required records precede bulk deltas and respect every allowance", "[network][schedule]") {
        auto scheduler = Make();
        std::array items{Item(1), Item(2, ReplicationTraffic::Spawn), Item(3, ReplicationTraffic::Control), Item(4)};
        auto report = scheduler.Schedule(cut, items, output).Value();
        REQUIRE(report.selected == 2);
        CHECK(report.bytes == 10);
        CHECK(report.workMicros == 6);
        CHECK(report.fields == 2);
        CHECK(report.deferred == 2);
        CHECK(output[0].object == items[2].object);
        CHECK(output[1].object == items[1].object);
        CHECK(output[2].status == ReplicationSelection::Deferred);
        CHECK(scheduler.Schedule(cut, items, output).HasError());
    }

    TEST_CASE_METHOD(SchedulingFixture, "Schedule validates the full cut before token consumption", "[network][schedule]") {
        auto scheduler = Make();
        std::array items{Item(1), Item(2)};
        items[1].object = items[0].object;
        CHECK(scheduler.Schedule(cut, items, output).HasError());
        items[1] = Item(2);
        auto stale = cut;
        ++stale.generation;
        CHECK(scheduler.Schedule(stale, items, output).HasError());
        CHECK(scheduler.Schedule(cut, items, std::span(output).first(1)).HasError());
        REQUIRE(scheduler.Schedule(cut, items, output).Value().selected == 2);
    }

    TEST_CASE_METHOD(SchedulingFixture, "A scheduling cut admits only one generation per object slot", "[network][schedule]") {
        input.profile.targetBytesPerConnection.value = 10;
        input.profile.burstBytesPerConnection.value = 10;
        auto scheduler = Make();
        std::array items{Item(1), Item(1)};
        items[1].object = NetworkObjectId::Create(cut.authority, 1, 2).Value();
        REQUIRE(scheduler.Schedule(cut, items, output).HasError());
        CHECK_FALSE(output[0].object.IsValid());
        CHECK_FALSE(output[1].object.IsValid());

        items[0] = items[1];
        items[1] = Item(2);
        const auto retry = scheduler.Schedule(cut, items, output);
        REQUIRE(retry.HasValue());
        CHECK(retry.Value().selected == 2);
        CHECK(retry.Value().tokensRemaining == 0);
    }

    TEST_CASE_METHOD(SchedulingFixture, "Fractional bandwidth recovers without starving a pending spawn", "[network][schedule]") {
        input.profile.networkTickRate.value = 3;
        input.profile.targetBytesPerConnection.value = 5;
        input.profile.burstBytesPerConnection.value = 5;
        auto scheduler = Make();
        std::array items{Item(1, ReplicationTraffic::Spawn), Item(2)};
        items[1].bytes = 1;
        REQUIRE(scheduler.Schedule(cut, items, output).Value().bytes == 5);
        for (auto tick : {2, 3}) {
            cut.tick = tick;
            CHECK(scheduler.Schedule(cut, items, output).Value().selected == 0);
        }
        cut.tick = 4;
        CHECK(scheduler.Schedule(cut, items, output).Value().selected == 1);
        cut.tick = std::numeric_limits<std::uint64_t>::max();
        CHECK(scheduler.Schedule(cut, items, output).Value().bytes == 5);
    }

    TEST_CASE_METHOD(SchedulingFixture, "Negotiated caps cannot expand project limits and peers never share tokens",
                     "[network][schedule]") {
        input.profile.maxMessagesPerConnectionPerTick.value = 1;
        input.profile.maxSerializedFieldsPerConnectionPerTick.value = 2;
        input.profile.maxGlobalSchedulingWorkPerTick.value = 3;
        input.profile.targetBytesPerConnection.value = 5;
        input.profile.burstBytesPerConnection.value = 5;
        limits = {100, 100, 100, 100};
        auto local = Make();
        auto peer = cut.recipient;
        cut.recipient = NetworkPeerId::Create(4).Value();
        auto remote = Make();
        std::array items{Item(1), Item(2), Item(3), Item(4)};
        items[0].fields = 3;
        items[1].workMicros = std::numeric_limits<std::uint64_t>::max();
        items[2].bytes = std::numeric_limits<std::uint64_t>::max();
        REQUIRE(local.Schedule(cut, items, output).HasError());
        auto remoteResult = remote.Schedule(cut, items, output).Value();
        REQUIRE(remoteResult.oversized == 3);
        CHECK(remoteResult.selected == 1);
        CHECK(remoteResult.tokensRemaining == 0);
        cut.recipient = peer;
        auto localResult = local.Schedule(cut, items, output).Value();
        CHECK(localResult.selected == 1);
        CHECK(localResult.tokensRemaining == 0);
    }

    TEST_CASE_METHOD(SchedulingFixture, "Priority, relevance, age and exact costs determine a repeatable schedule", "[network][schedule]") {
        std::array items{Item(1), Item(2), Item(3), Item(4)};
        cut.tick = 2;
        for (auto &item : items)
            item.eligibleSince = 2;
        items[1].priority = 2;
        items[2].priority = 2;
        items[2].relevance = 3;
        items[3].eligibleSince = 1;
        auto first = Make();
        auto second = Make();
        std::array<ReplicationDecision, 4> replay{};
        for (std::uint64_t tick = 2; tick < 202; ++tick) {
            cut.tick = tick;
            auto result = first.Schedule(cut, items, output).Value();
            auto repeated = second.Schedule(cut, items, replay).Value();
            REQUIRE(result.selected == 2);
            REQUIRE(result.bytes == repeated.bytes);
            for (std::size_t i = 0; i < items.size(); ++i) {
                REQUIRE(output[i].sourceIndex == replay[i].sourceIndex);
                REQUIRE(output[i].status == replay[i].status);
                if (output[i].status == ReplicationSelection::Selected)
                    items[output[i].sourceIndex].eligibleSince = tick + 1;
            }
            if (tick == 2) {
                CHECK(output[0].sourceIndex == 3);
                CHECK(output[1].sourceIndex == 2);
            }
            CHECK(output[0].sourceIndex / 2 == (tick % 2 == 0 ? 1 : 0));
        }
    }

    TEST_CASE_METHOD(SchedulingFixture, "Retired and malformed ledgers cannot spend a second allowance", "[network][schedule]") {
        auto original = Make();
        auto active = std::move(original);
        std::array items{Item(1), Item(2)};
        CHECK(original.Schedule(cut, items, output).HasError());
        items[1].workMicros = 0;
        CHECK(active.Schedule(cut, items, output).HasError());
        items[1] = Item(2);
        items[1].fields = 3;
        auto report = active.Schedule(cut, items, output).Value();
        CHECK(report.selected == 1);
        CHECK(report.deferred == 1);
        CHECK(report.fields == 1);
        ++cut.tick;
        items[1] = Item(2);
        items[1].workMicros = 5;
        CHECK(active.Schedule(cut, items, output).Value().selected == 1);
    }

    TEST_CASE_METHOD(SchedulingFixture, "A continuously eligible cosmetic overtakes fresh state at its service deadline",
                     "[network][schedule]") {
        input.profile.maxEligibleStarvationTicks.value = 3;
        limits.messages = 1;
        auto scheduler = Make();
        std::array items{Item(1), Item(2, ReplicationTraffic::Cosmetic)};
        for (cut.tick = 1; cut.tick <= 4; ++cut.tick) {
            items[0].eligibleSince = cut.tick;
            REQUIRE(scheduler.Schedule(cut, items, output).Value().selected == 1);
        }
        CHECK(output[0].object == items[1].object);
    }

    TEST_CASE_METHOD(SchedulingFixture, "Unserviceable lifecycle work escalates once and retires only that recipient",
                     "[network][schedule]") {
        input.profile.maxEligibleStarvationTicks.value = 2;
        input.profile.saturationGraceTicks.value = 2;
        auto scheduler = Make();
        std::array items{Item(1, ReplicationTraffic::Spawn)};
        items[0].bytes = 11;
        for (cut.tick = 1; cut.tick < 5; ++cut.tick) {
            auto report = scheduler.Schedule(cut, items, output).Value();
            CHECK(report.oversized == 1);
            CHECK(report.recovery == ReplicationRecovery::Resync);
            CHECK(report.missedDeadlines == (cut.tick >= 3 ? 1 : 0));
        }
        CHECK(scheduler.Schedule(cut, items, output).Value().recovery == ReplicationRecovery::Disconnect);
        CHECK(output[0].age == 2);
        ++cut.tick;
        CHECK(scheduler.Schedule(cut, items, output).HasError());
        ++cut.generation;
        auto fresh = Make();
        items[0] = Item(1);
        CHECK(fresh.Schedule(cut, items, output).Value().recovery == ReplicationRecovery::None);
    }

    TEST_CASE_METHOD(SchedulingFixture, "Required capacity survives cosmetic debt at maximum tick", "[network][schedule]") {
        limits.messages = 1;
        auto scheduler = Make();
        std::array items{Item(1, ReplicationTraffic::Control), Item(2, ReplicationTraffic::Cosmetic)};
        CHECK(scheduler.Schedule(cut, items, output).Value().recovery == ReplicationRecovery::Coalesce);
        cut.tick = std::numeric_limits<std::uint64_t>::max();
        items[0].eligibleSince = cut.tick;
        auto report = scheduler.Schedule(cut, items, output).Value();
        CHECK(report.missedDeadlines == 1);
        CHECK(report.recovery == ReplicationRecovery::Resync);
        CHECK(output[1].age == input.profile.maxEligibleStarvationTicks.value);
        CHECK(output[0].object == items[0].object);
        items[1].eligibleSince = cut.tick;
        auto other = Make();
        CHECK(other.Schedule(cut, items, output).Value().missedDeadlines == 0);
    }

    TEST_CASE_METHOD(SchedulingFixture, "A selected recipient's budget evidence cannot affect the schedule",
                     "[network][schedule][debugger]") {
        NetworkDebugger debugger;
        const NetworkDiagnosticSource source{1, 2, 3, 4};
        REQUIRE(debugger.Begin(source, true));
        limits.messages = 1;
        auto measured = Make();
        auto reference = Make();
        std::array items{Item(1, ReplicationTraffic::Spawn), Item(2)};
        items[1].priority = 11;
        NetworkObjectProbe probe{debugger, source, cut.session, cut.recipient, items[1].object};
        std::array<ReplicationDecision, 2> expected{};
        for (cut.tick = 1; cut.tick <= 40; ++cut.tick) {
            const auto observed = measured.Schedule(cut, items, output, &probe).Value();
            const auto control = reference.Schedule(cut, items, expected).Value();
            CHECK(observed.tokensRemaining == control.tokensRemaining);
            CHECK(observed.selected == control.selected);
            CHECK(output[0].object == expected[0].object);
            CHECK(output[1].status == expected[1].status);
        }
        REQUIRE(debugger.Publish(source, 1));
        const auto snapshot = debugger.Snapshot();
        REQUIRE(snapshot.scheduling.size == 32);
        CHECK(snapshot.scheduling.dropped == 8);
        const auto &last = snapshot.scheduling.records.back();
        CHECK(last.tick == 40);
        CHECK(last.age == 39);
        CHECK(last.priority == 11);
        CHECK(last.object == items[1].object);
        CHECK(last.recipient == cut.recipient);
        CHECK(last.reason == NetworkBudgetOutcome::Messages);
        CHECK(last.bytes == 5);
        const NetworkDiagnosticSource next{1, 3, 3, 4};
        REQUIRE(debugger.Begin(next, true));
        REQUIRE(measured.Schedule(cut, items, output, &probe).HasValue());
        REQUIRE(debugger.Publish(next, 2));
        CHECK(debugger.Snapshot().scheduling.size == 0);
    }

    TEST_CASE_METHOD(SchedulingFixture, "Budget diagnostics identify the first limiting resource", "[network][schedule][debugger]") {
        NetworkDebugger debugger;
        const NetworkDiagnosticSource source{1, 2, 3, 4};
        REQUIRE(debugger.Begin(source, true));
        std::array items{Item(1, ReplicationTraffic::Spawn), Item(2)};
        NetworkObjectProbe probe{debugger, source, cut.session, cut.recipient, items[1].object};
        auto expected = NetworkBudgetOutcome::Selected;
        bool refill = false;
        SECTION("selected") {}
        SECTION("oversized") {
            items[1].bytes = 11;
            expected = NetworkBudgetOutcome::Oversized;
        }
        SECTION("bytes") {
            limits.bytes = 9;
            expected = NetworkBudgetOutcome::Bytes;
        }
        SECTION("fields") {
            limits.fields = 1;
            expected = NetworkBudgetOutcome::Fields;
        }
        SECTION("work") {
            limits.workMicros = 5;
            expected = NetworkBudgetOutcome::Work;
        }
        SECTION("fractional refill") {
            input.profile.networkTickRate.value = 3;
            input.profile.targetBytesPerConnection.value = 5;
            input.profile.burstBytesPerConnection.value = 5;
            refill = true;
            SECTION("pending required record") {
                expected = NetworkBudgetOutcome::Reserved;
                items[1].bytes = 1;
            }
            SECTION("insufficient tokens") {
                expected = NetworkBudgetOutcome::Tokens;
                probe.object = items[0].object;
            }
        }
        auto scheduler = Make();
        if (refill) {
            REQUIRE(scheduler.Schedule(cut, items, output).HasValue());
            ++cut.tick;
        }
        REQUIRE(scheduler.Schedule(cut, items, output, &probe).HasValue());
        REQUIRE(debugger.Publish(source, 1));
        const auto snapshot = debugger.Snapshot();
        REQUIRE(snapshot.scheduling.size == 1);
        CHECK(snapshot.scheduling.records[0].reason == expected);
        REQUIRE(debugger.Request(source, snapshot.revision, NetworkCaptureAction::Clear));
        REQUIRE(debugger.Publish(source, 2));
        CHECK(debugger.Snapshot().scheduling.size == 0);
    }
}  // namespace Horo::Network
