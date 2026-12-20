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

            ReplicationScheduler Weighted(ReplicationClassWeights weights) const {
                return ReplicationScheduler::Create(NetworkProjectSettings::Create(input).Value(), cut, limits, weights).Value();
            }

            ReplicationCandidate Item(std::uint64_t id, ReplicationTraffic traffic = ReplicationTraffic::State) const {
                return {NetworkObjectId::Create(cut.authority, id, 1).Value(), traffic, 1, 1, 1, 5, 1, 3};
            }
        };
    }  // namespace

    TEST_CASE_METHOD(SchedulingFixture, "A full update window rotates under byte field work and message pressure",
                     "[network][schedule][window]") {
        SECTION("message cap") {
            limits.messages = 1;
        }
        SECTION("byte cap") {
            limits.bytes = 9;
        }
        SECTION("field cap") {
            limits.fields = 1;
        }
        SECTION("work cap") {
            limits.workMicros = 5;
        }
        const auto project = NetworkProjectSettings::Create(input).Value();
        ReplicationUpdateWindow window;
        std::array items{Item(1), Item(2), Item(3)};
        for (std::size_t tick = 1; tick <= 24; ++tick) {
            cut.tick = tick;
            const auto admitted = window.Select(project, cut, limits, items);
            REQUIRE(admitted.HasValue());
            REQUIRE(admitted.Value() == std::vector<std::size_t>{(tick - 1) % 3});
            REQUIRE(window.Confirm(cut.tick, items[admitted.Value().front()].object));
            REQUIRE(window.Select(project, cut, limits, items).Value().empty());
        }
    }

    TEST_CASE_METHOD(SchedulingFixture, "Full update windows expose deadline pressure without rescheduling repeated commits",
                     "[network][schedule][window][debugger]") {
        input.profile.maxEligibleStarvationTicks.value = 2;
        limits.messages = 1;
        const auto project = NetworkProjectSettings::Create(input).Value();
        const NetworkDiagnosticSource source{1, 2, 3, 4};
        const ReplicationUpdateProbe probe{std::make_shared<NetworkDebugger>(), source};
        REQUIRE(probe.debugger->Begin(source, true));
        ReplicationUpdateWindow window;
        CHECK(window.LastReport().cut.tick == 0);
        const std::array items{Item(1), Item(2), Item(3), Item(4)};
        for (cut.tick = 1; cut.tick <= 40; ++cut.tick) {
            const auto admitted = window.Select(project, cut, limits, items, probe);
            REQUIRE(admitted.HasValue());
            const auto slot = (cut.tick - 1) % items.size();
            REQUIRE(admitted.Value() == std::vector<std::size_t>{slot});
            REQUIRE(window.Confirm(cut.tick, items[slot].object));
            REQUIRE(window.Select(project, cut, limits, items, probe).Value().empty());
        }
        const auto report = window.LastReport();
        CHECK(report.cut.tick == 40);
        CHECK(report.schedule.selected == 1);
        CHECK(report.schedule.deferred == 3);
        CHECK(report.schedule.missedDeadlines == 1);
        CHECK(report.schedule.recovery == ReplicationRecovery::Resync);
        CHECK(window.Select(project, cut, limits, {}, probe).HasValue());
        CHECK(window.LastReport().schedule.deferred == 0);
        REQUIRE(probe.debugger->Publish(source, 1));
        const auto snapshot = probe.debugger->Snapshot();
        REQUIRE(snapshot.scheduling.size == 32);
        CHECK(snapshot.scheduling.dropped == 8);
        const auto &last = snapshot.scheduling.records.back();
        CHECK(last.tick == 40);
        CHECK(last.object == items[0].object);
        CHECK(last.recipient == cut.recipient);
        CHECK(last.age == input.profile.maxEligibleStarvationTicks.value);
        CHECK(last.reason == NetworkBudgetOutcome::Messages);
    }

    TEST_CASE_METHOD(SchedulingFixture, "An empty send batch still reports every overdue record and the oldest token shortfall",
                     "[network][schedule][window][debugger]") {
        input.profile.maxEligibleStarvationTicks.value = 2;
        input.profile.networkTickRate.value = 5;
        input.profile.targetBytesPerConnection.value = 5;
        input.profile.burstBytesPerConnection.value = 5;
        const auto project = NetworkProjectSettings::Create(input).Value();
        const ReplicationUpdateProbe probe{std::make_shared<NetworkDebugger>(), {1, 2, 3, 4}};
        REQUIRE(probe.debugger->Begin(probe.source, true));
        ReplicationUpdateWindow window;
        const std::array items{Item(1), Item(2), Item(3)};
        REQUIRE(window.Select(project, cut, limits, items, probe).Value() == std::vector<std::size_t>{0});
        REQUIRE(window.Confirm(cut.tick, items[0].object));
        for (cut.tick = 2; cut.tick <= 5; ++cut.tick)
            REQUIRE(window.Select(project, cut, limits, items, probe).Value().empty());
        const auto report = window.LastReport();
        CHECK(report.schedule.selected == 0);
        CHECK(report.schedule.deferred == items.size());
        CHECK(report.schedule.missedDeadlines == items.size());
        CHECK(report.schedule.recovery == ReplicationRecovery::Resync);
        REQUIRE(probe.debugger->Publish(probe.source, 1));
        const auto history = probe.debugger->Snapshot().scheduling;
        REQUIRE(history.size == 5);
        const auto &last = history.records[history.size - 1];
        CHECK(last.tick == 5);
        CHECK(last.object == items[1].object);
        CHECK(last.age == input.profile.maxEligibleStarvationTicks.value);
        CHECK(last.reason == NetworkBudgetOutcome::Tokens);
        REQUIRE(window.Select(project, cut, limits, items, probe).Value() == std::vector<std::size_t>{1});
    }

    TEST_CASE_METHOD(SchedulingFixture, "A retired debugger activation cannot observe a newer update window",
                     "[network][schedule][window][debugger]") {
        const auto project = NetworkProjectSettings::Create(input).Value();
        const ReplicationUpdateProbe probe{std::make_shared<NetworkDebugger>(), {1, 2, 3, 4}};
        REQUIRE(probe.debugger->Begin(probe.source, true));
        const NetworkDiagnosticSource next{1, 3, 3, 4};
        REQUIRE(probe.debugger->Begin(next, true));
        ReplicationUpdateWindow window;
        const std::array items{Item(1), Item(2), Item(3)};
        REQUIRE(window.Select(project, cut, limits, items, probe).Value() == std::vector<std::size_t>{0, 1});
        ++cut.tick;
        auto invalid = items;
        invalid.front().bytes = limits.bytes + 1;
        CHECK(window.Select(project, cut, limits, invalid, {probe.debugger, next}).HasError());
        CHECK(window.LastReport().cut.tick == 1);
        CHECK(window.LastReport().schedule.deferred == 1);
        REQUIRE(probe.debugger->Publish(next, 1));
        CHECK(probe.debugger->Snapshot().scheduling.size == 0);
    }

    TEST_CASE_METHOD(SchedulingFixture, "Unreliable full updates wake on dirty evidence and refresh after a lost packet",
                     "[network][schedule][window][cadence]") {
        const auto project = NetworkProjectSettings::Create(input).Value();
        ReplicationUpdateWindow window;
        const std::array items{Item(1), Item(2)};
        const auto role = ReplicationRoleRevision::Create(1).Value();
        std::array activity{ReplicationUpdateActivity{items[0].object, role, 1, 1, {4}},
                            ReplicationUpdateActivity{items[1].object, role, 1, 1, {4}}};
        const auto select = [&](std::uint64_t tick) {
            cut.tick = tick;
            for (auto &row : activity)
                row.committedTick = tick;
            return window.Select(project, cut, limits, items, {}, activity);
        };
        REQUIRE(select(1).Value() == std::vector<std::size_t>{0, 1});
        REQUIRE(window.Confirm(1, items[0].object));
        // The second send failed locally. It stays eligible even if the source remains unchanged.
        REQUIRE(select(2).Value() == std::vector<std::size_t>{1});
        REQUIRE(window.Confirm(2, items[1].object));
        REQUIRE(select(3).Value().empty());
        CHECK(window.LastReport().quiet == 2);
        CHECK(window.LastReport().schedule.bytes == 0);
        ++activity[1].publicationRevision;
        REQUIRE(select(4).Value() == std::vector<std::size_t>{1});
        CHECK(window.LastReport().woken == 1);
        REQUIRE(window.Confirm(4, items[1].object));
        // Local acceptance does not prove remote delivery of the unchanged first record.
        REQUIRE(select(5).Value() == std::vector<std::size_t>{0});
        CHECK(window.LastReport().refreshes == 1);
        REQUIRE(window.Confirm(5, items[0].object));
        activity[1].refreshInterval = {2};
        REQUIRE(select(6).Value() == std::vector<std::size_t>{1});
        CHECK(window.LastReport().intervalChanges == 1);
        CHECK(window.LastReport().refreshes == 1);
        REQUIRE(window.Confirm(6, items[1].object));
        window.Revoke(items[1].object);
        activity[1].role = ReplicationRoleRevision::Create(2).Value();
        activity[1].publicationRevision = 1;
        CHECK(select(7).Value() == std::vector<std::size_t>{1});
        cut.tick = 8;
        CHECK(window.Select(project, cut, limits, items).Value() == std::vector<std::size_t>{0, 1});
    }

    TEST_CASE_METHOD(SchedulingFixture, "Repeated dirty revisions preserve age while quiet records consume no allowance",
                     "[network][schedule][window][cadence]") {
        limits.messages = 1;
        const auto project = NetworkProjectSettings::Create(input).Value();
        ReplicationUpdateWindow window;
        const std::array items{Item(1), Item(2), Item(3)};
        const auto role = ReplicationRoleRevision::Create(1).Value();
        std::array activity{ReplicationUpdateActivity{items[0].object, role, 1, 1, {60}},
                            ReplicationUpdateActivity{items[1].object, role, 1, 1, {60}},
                            ReplicationUpdateActivity{items[2].object, role, 1, 1, {60}}};
        for (cut.tick = 1; cut.tick <= 20; ++cut.tick) {
            for (auto &row : activity)
                row.committedTick = cut.tick;
            ++activity[0].publicationRevision;
            ++activity[2].publicationRevision;
            const auto admitted = window.Select(project, cut, limits, items, {}, activity);
            REQUIRE(admitted.HasValue());
            // The first pass serves all three. The two changing objects then alternate.
            const auto expected = cut.tick <= 3 ? cut.tick - 1 : 2 * (cut.tick % 2);
            REQUIRE(admitted.Value() == std::vector<std::size_t>{expected});
            REQUIRE(window.Confirm(cut.tick, items[expected].object));
            CHECK(window.LastReport().quiet == (cut.tick > 2 ? 1 : 0));
        }
    }

    TEST_CASE_METHOD(SchedulingFixture, "Stale activity cannot suppress a refresh or spend a committed cut",
                     "[network][schedule][window][cadence]") {
        const auto project = NetworkProjectSettings::Create(input).Value();
        ReplicationUpdateWindow window;
        const std::array items{Item(1), Item(2)};
        const auto role = ReplicationRoleRevision::Create(1).Value();
        std::array activity{ReplicationUpdateActivity{items[0].object, role, 1, 3, {4}},
                            ReplicationUpdateActivity{items[1].object, role, 1, 3, {4}}};
        REQUIRE(window.Select(project, cut, limits, items, {}, activity).Value().size() == 2);
        for (const auto &item : items)
            REQUIRE(window.Confirm(cut.tick, item.object));
        ++cut.tick;
        for (auto &row : activity)
            row.committedTick = cut.tick;
        auto stale = activity;
        SECTION("older commit") {
            --stale[1].committedTick;
        }
        SECTION("regressed dirty revision") {
            --stale[1].publicationRevision;
        }
        SECTION("another occurrence") {
            stale[1].object = stale[1].object.NextGeneration().Value();
        }
        SECTION("unrevoked role") {
            stale[1].role = ReplicationRoleRevision::Create(2).Value();
        }
        SECTION("zero revision") {
            stale[1].publicationRevision = 0;
        }
        SECTION("zero interval") {
            stale[1].refreshInterval = {};
        }
        SECTION("interval beyond the profile limit") {
            stale[1].refreshInterval.value = project.Profile().maxEligibleStarvationTicks.value + 1;
        }
        SECTION("duplicate quiet rows") {
            auto duplicate = items;
            duplicate[1] = duplicate[0];
            stale[1] = stale[0];
            CHECK(window.Select(project, cut, limits, duplicate, {}, stale).HasError());
        }
        CHECK(window.Select(project, cut, limits, items, {}, stale).HasError());
        CHECK(window.Select(project, cut, limits, items, {}, std::span{activity}.first(1)).HasError());
        CHECK(window.LastReport().cut.tick == 1);
        REQUIRE(window.Select(project, cut, limits, items, {}, activity).Value().empty());
        CHECK(window.LastReport().quiet == items.size());
        ++cut.tick;
        activity[1].committedTick = cut.tick;
        REQUIRE(window.Select(project, cut, limits, std::span{items}.last(1), {}, std::span{activity}.last(1)).Value().empty());
        ++cut.tick;
        for (auto &row : activity)
            row.committedTick = cut.tick;
        CHECK(window.Select(project, cut, limits, items, {}, activity).Value() == std::vector<std::size_t>{0});
    }

    TEST_CASE_METHOD(SchedulingFixture, "Full updates preserve canonical order and discard revoked eligibility",
                     "[network][schedule][window]") {
        const auto project = NetworkProjectSettings::Create(input).Value();
        ReplicationUpdateWindow window;
        std::array items{Item(1), Item(2), Item(3)};
        REQUIRE(window.Select(project, cut, limits, items).Value() == std::vector<std::size_t>{0, 1});
        REQUIRE(window.Confirm(cut.tick, items[0].object));
        REQUIRE(window.Confirm(cut.tick, items[1].object));
        ++cut.tick;
        SECTION("oldest slot wins but wire order stays canonical") {
            REQUIRE(window.Select(project, cut, limits, items).Value() == std::vector<std::size_t>{0, 2});
        }
        SECTION("a new generation does not inherit the previous slot's age") {
            items[2].object = NetworkObjectId::Create(cut.authority, 3, 2).Value();
            REQUIRE(window.Select(project, cut, limits, items).Value() == std::vector<std::size_t>{0, 1});
        }
        SECTION("handoff drops the previous role's eligibility without changing the connection budget") {
            window.Revoke(items[2].object);
            REQUIRE(window.Select(project, cut, limits, items).Value() == std::vector<std::size_t>{0, 1});
        }
        SECTION("revocation removes previous eligibility") {
            REQUIRE(window.Select(project, cut, limits, {}).Value().empty());
            CHECK_FALSE(window.Confirm(cut.tick, items[0].object));
            CHECK_FALSE(window.Confirm(cut.tick, items[1].object));
            ++cut.tick;
            REQUIRE(window.Select(project, cut, limits, items).Value() == std::vector<std::size_t>{0, 1});
        }
    }

    TEST_CASE_METHOD(SchedulingFixture, "A stale malformed or oversized full update cannot reset or charge its window",
                     "[network][schedule][window]") {
        const auto project = NetworkProjectSettings::Create(input).Value();
        ReplicationUpdateWindow window;
        std::array items{Item(1), Item(2), Item(3)};
        REQUIRE(window.Select(project, cut, limits, items).HasValue());
        REQUIRE(window.Confirm(cut.tick, items[0].object));
        REQUIRE(window.Confirm(cut.tick, items[1].object));
        ++cut.tick;
        auto stale = cut;
        stale.session = NetworkSessionGeneration::Create(2).Value();
        CHECK(window.Select(project, stale, limits, items).HasError());
        stale = cut;
        ++stale.generation;
        CHECK(window.Select(project, stale, limits, items).HasError());
        auto other = limits;
        ++other.messages;
        CHECK(window.Select(project, cut, other, items).HasError());
        auto invalid = items;
        invalid[1].bytes = limits.bytes + 1;
        CHECK(window.Select(project, cut, limits, invalid).HasError());
        invalid = items;
        invalid[2].traffic = ReplicationTraffic::Control;
        CHECK(window.Select(project, cut, limits, invalid).HasError());
        invalid = items;
        std::swap(invalid[0], invalid[2]);
        CHECK(window.Select(project, cut, limits, invalid).HasError());
        REQUIRE(window.Select(project, cut, limits, items).Value() == std::vector<std::size_t>{0, 2});
        --cut.tick;
        CHECK(window.Select(project, cut, limits, items).HasError());
    }

    TEST_CASE_METHOD(SchedulingFixture, "Repeated reservations cannot conceal an overdue local handoff", "[network][schedule][window]") {
        input.profile.maxEligibleStarvationTicks.value = 2;
        const auto project = NetworkProjectSettings::Create(input).Value();
        ReplicationUpdateWindow window;
        std::array items{Item(1), Item(2)};
        const auto role = ReplicationRoleRevision::Create(1).Value();
        std::array watches{ReplicationUpdateActivity{items[0].object, role, 1, 1, {2}},
                           ReplicationUpdateActivity{items[1].object, role, 1, 1, {2}}};
        std::span<ReplicationUpdateActivity> activity;
        SECTION("per-tick updates") {}
        SECTION("watched revisions") {
            activity = watches;
        }
        const auto select = [&](std::uint64_t tick) {
            cut.tick = tick;
            for (auto &watch : activity) {
                watch.committedTick = tick;
                watch.publicationRevision = tick;
            }
            return window.Select(project, cut, limits, items, {}, activity);
        };
        for (auto tick = 1u; tick <= 3; ++tick) {
            REQUIRE(select(tick).Value().size() == 2);
            CHECK(window.LastReport().overdueHandoffs == 0);
            CHECK(window.LastReport().Recovery() == ReplicationRecovery::None);
            if (tick == 1)
                REQUIRE(window.Confirm(tick, items.front().object));
        }
        REQUIRE(select(4).Value().size() == 2);
        CHECK(window.LastReport().schedule.missedDeadlines == 0);
        CHECK(window.LastReport().overdueHandoffs == 1);
        CHECK(window.LastReport().oldestUnconfirmed == items.back().object);
        CHECK(window.LastReport().Recovery() == ReplicationRecovery::Resync);
        REQUIRE(select(5).Value().size() == 2);
        CHECK(window.LastReport().overdueHandoffs == 2);
        CHECK(window.LastReport().oldestUnconfirmed == items.back().object);
        REQUIRE(window.Confirm(5, items.front().object));
        window.Revoke(items.back().object);
        REQUIRE(select(6).Value().size() == 2);
        CHECK(window.LastReport().overdueHandoffs == 0);
        CHECK_FALSE(window.LastReport().oldestUnconfirmed.IsValid());
        CHECK(window.LastReport().Recovery() == ReplicationRecovery::None);
    }

    TEST_CASE_METHOD(SchedulingFixture, "A partially published update preserves unsent age and ignores stale handoffs",
                     "[network][schedule][window]") {
        const auto project = NetworkProjectSettings::Create(input).Value();
        ReplicationUpdateWindow window;
        std::array items{Item(1), Item(2), Item(3)};
        REQUIRE(window.Select(project, cut, limits, items).Value() == std::vector<std::size_t>{0, 1});
        CHECK_FALSE(window.Confirm(cut.tick, items[2].object));
        CHECK_FALSE(window.Confirm(cut.tick + 1, items[1].object));
        REQUIRE(window.Confirm(cut.tick, items[0].object));
        CHECK_FALSE(window.Confirm(cut.tick, items[0].object));
        ++cut.tick;
        CHECK(window.Select(project, cut, limits, items).Value() == std::vector<std::size_t>{1, 2});
        CHECK_FALSE(window.Confirm(cut.tick - 1, items[1].object));
    }

    TEST_CASE_METHOD(SchedulingFixture, "A new projection cannot refill the connection burst after ownership transfer",
                     "[network][schedule][window]") {
        input.profile.networkTickRate.value = 3;
        input.profile.targetBytesPerConnection.value = 5;
        input.profile.burstBytesPerConnection.value = 5;
        const auto project = NetworkProjectSettings::Create(input).Value();
        ReplicationUpdateWindow window;
        std::array items{Item(1), Item(2)};
        REQUIRE(window.Select(project, cut, limits, items).Value() == std::vector<std::size_t>{0});
        window.Revoke(items[0].object);
        REQUIRE_FALSE(window.Confirm(cut.tick, items[0].object));
        for (auto tick : {2, 3}) {
            cut.tick = tick;
            REQUIRE(window.Select(project, cut, limits, items).Value().empty());
        }
        cut.tick = 4;
        CHECK(window.Select(project, cut, limits, items).Value() == std::vector<std::size_t>{1});
    }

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

    TEST_CASE_METHOD(SchedulingFixture, "Weighted contention divides bytes across differently priced replaceable records",
                     "[network][schedule][fairness]") {
        limits.messages = 1;
        auto scheduler = Weighted({2, 1});
        std::array items{Item(1), Item(2, ReplicationTraffic::Cosmetic)};
        items[0].bytes = 2;
        items[1].bytes = 3;
        std::array<std::uint64_t, 2> bytes{};
        for (cut.tick = 1; cut.tick <= 80; ++cut.tick) {
            const auto report = scheduler.Schedule(cut, items, output).Value();
            REQUIRE(report.selected == 1);
            REQUIRE(report.missedDeadlines == 0);
            const auto selected = output.front().sourceIndex;
            bytes[selected] += report.bytes;
            items[selected].eligibleSince = cut.tick + 1;
        }
        CHECK(bytes[0] == 120);
        CHECK(bytes[1] == 60);
    }

    TEST_CASE_METHOD(SchedulingFixture, "Weighted scheduling validates both shares and preserves strict lifecycle priority",
                     "[network][schedule][fairness]") {
        const auto settings = NetworkProjectSettings::Create(input).Value();
        for (const auto weights : {ReplicationClassWeights{0, 1}, ReplicationClassWeights{1, 0}})
            CHECK(ReplicationScheduler::Create(settings, cut, limits, weights).HasError());

        auto scheduler = Weighted({1, 1});
        std::array items{Item(1), Item(2, ReplicationTraffic::Cosmetic), Item(3), Item(4, ReplicationTraffic::Cosmetic)};
        items[2].priority = 2;
        items[3].relevance = 3;
        const auto report = scheduler.Schedule(cut, items, output).Value();
        CHECK(report.selected == 2);
        CHECK(report.cosmeticDeficit == 0);
        const std::array<std::size_t, 4> expected{2, 3, 0, 1};
        for (std::size_t i = 0; i < expected.size(); ++i) {
            CHECK(output[i].sourceIndex == expected[i]);
            CHECK(output[i].dispatchOrder == i);
            CHECK(output[i].object == items[expected[i]].object);
            CHECK(output[i].cut == cut);
        }
        cut.tick = std::numeric_limits<std::uint64_t>::max();
        items[2] = Item(3, ReplicationTraffic::Spawn);
        items[3] = Item(4, ReplicationTraffic::Control);
        const auto saturated = scheduler.Schedule(cut, items, output).Value();
        CHECK(output[0].sourceIndex == 3);
        CHECK(output[1].sourceIndex == 2);
        CHECK(saturated.cosmeticDeficit == 0);
        CHECK(saturated.missedDeadlines == 2);
        CHECK(saturated.recovery == ReplicationRecovery::Resync);
    }

    TEST_CASE_METHOD(SchedulingFixture, "Extreme weighted charges cap independently of oversized work and tick gaps",
                     "[network][schedule][fairness]") {
        constexpr auto maxWeight = std::numeric_limits<std::uint16_t>::max();
        constexpr auto maxBytes = NetworkByteCount::MaximumValue;
        constexpr auto bound = static_cast<std::int64_t>(maxBytes) * maxWeight;
        input.profile.networkTickRate.value = 1;
        input.profile.targetBytesPerConnection.value = maxBytes;
        input.profile.burstBytesPerConnection.value = maxBytes;
        limits.bytes = maxBytes;
        std::array items{Item(1), Item(2, ReplicationTraffic::Cosmetic)};
        for (const bool blockedState : {false, true}) {
            cut.tick = 1;
            auto ledger = Weighted(blockedState ? ReplicationClassWeights{maxWeight, 1} : ReplicationClassWeights{1, maxWeight});
            items[0].bytes = blockedState ? std::numeric_limits<std::uint64_t>::max() : maxBytes;
            items[1].bytes = blockedState ? maxBytes : std::numeric_limits<std::uint64_t>::max();
            for (const auto tick : std::array<std::uint64_t, 3>{1, 2, std::numeric_limits<std::uint64_t>::max()}) {
                cut.tick = tick;
                const auto report = ledger.Schedule(cut, items, output).Value();
                CHECK(report.selected == 1);
                CHECK(report.oversized == 1);
                CHECK(report.bytes == maxBytes);
                CHECK(report.cosmeticDeficit == (blockedState ? -bound : bound));
            }
        }
    }

    TEST_CASE_METHOD(SchedulingFixture, "Weight debt survives rejected cuts and moves but clears on idle or generation replacement",
                     "[network][schedule][fairness]") {
        limits.messages = 1;
        auto initial = Weighted({1, 1});
        std::array items{Item(1), Item(2, ReplicationTraffic::Cosmetic)};
        REQUIRE(initial.Schedule(cut, items, output).Value().cosmeticDeficit == 5);
        auto active = std::move(initial);
        ++cut.tick;
        CHECK(initial.Schedule(cut, items, output).HasError());
        auto stale = cut;
        ++stale.generation;
        CHECK(active.Schedule(stale, {}, output).HasError());
        SECTION("move preserves service debt") {
            CHECK(active.Schedule(cut, items, output).Value().cosmeticDeficit == 0);
            CHECK(output[0].sourceIndex == 1);
        }
        SECTION("an absent class cannot bank credit") {
            CHECK(active.Schedule(cut, std::span(items).first(1), output).Value().cosmeticDeficit == 0);
            ++cut.tick;
            CHECK(active.Schedule(cut, items, output).Value().cosmeticDeficit == 5);
            CHECK(output[0].sourceIndex == 0);
            ++cut.tick;
            CHECK(active.Schedule(cut, {}, {}).Value().cosmeticDeficit == 0);
        }
        SECTION("a new generation starts at a neutral balance") {
            ++cut.generation;
            auto replacement = Weighted({1, 1});
            CHECK(replacement.Schedule(cut, items, output).Value().cosmeticDeficit == 5);
            CHECK(output[0].sourceIndex == 0);
        }
    }

    TEST_CASE_METHOD(SchedulingFixture, "Weighted dispatch retains exact eligibility when decision ages saturate",
                     "[network][schedule][fairness]") {
        input.profile.maxEligibleStarvationTicks.value = 2;
        cut.tick = std::numeric_limits<std::uint64_t>::max();
        limits.messages = 1;
        auto scheduler = Weighted({1, 1});
        std::array items{Item(1), Item(2, ReplicationTraffic::Cosmetic)};
        items[0].eligibleSince = cut.tick - 3;
        items[1].eligibleSince = cut.tick - 4;
        const auto report = scheduler.Schedule(cut, items, output).Value();
        REQUIRE(report.selected == 1);
        REQUIRE(report.deferred == 1);
        REQUIRE(output[0].sourceIndex == 1);
        REQUIRE(output[1].sourceIndex == 0);
        for (std::size_t i = 0; i < items.size(); ++i) {
            const auto &decision = output[i];
            CHECK(decision.age == 2);
            CHECK(decision.eligibleSince == items[decision.sourceIndex].eligibleSince);
        }
    }

    TEST_CASE_METHOD(SchedulingFixture, "Deadline promotion overrides class debt and reserves tokens until recovery",
                     "[network][schedule][fairness]") {
        input.profile.maxEligibleStarvationTicks.value = 2;
        input.profile.networkTickRate.value = 5;
        input.profile.targetBytesPerConnection.value = 5;
        input.profile.burstBytesPerConnection.value = 5;
        auto scheduler = Weighted({100, 1});
        std::array items{Item(1), Item(2, ReplicationTraffic::Cosmetic)};
        items[1].bytes = 1;
        // A cheap cosmetic wins the second cut and leaves state well behind its weighted share.
        REQUIRE(scheduler.Schedule(cut, items, output).Value().selected == 1);
        ++cut.tick;
        REQUIRE(scheduler.Schedule(cut, items, output).Value().cosmeticDeficit < 0);
        REQUIRE(output[0].sourceIndex == 1);
        items[0].bytes = 1;
        items[1].bytes = 5;
        items[1].eligibleSince = 3;
        for (cut.tick = 3; cut.tick <= 9; ++cut.tick) {
            items[0].eligibleSince = cut.tick;
            const auto report = scheduler.Schedule(cut, items, output).Value();
            if (cut.tick < 5) {
                CHECK(output[0].sourceIndex == 0);
                CHECK(report.selected == 1);
            } else if (cut.tick < 9) {
                CHECK(output[0].sourceIndex == 1);
                CHECK(report.selected == 0);
                CHECK(report.missedDeadlines == 1);
                CHECK(report.recovery == ReplicationRecovery::Resync);
            } else {
                CHECK(report.selected == 1);
                CHECK(output[0].sourceIndex == 1);
                CHECK(report.bytes == 5);
                CHECK(report.missedDeadlines == 0);
            }
        }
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
