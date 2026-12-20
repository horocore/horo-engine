#include "AllocationProbe.h"
#include "Horo/Network/ReplicationScheduler.h"
#include "Horo/Network/ReplicationWorldBudget.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Network {
    namespace {
        struct WorldFixture {
            NetworkProjectSettingsInput input = DefaultNetworkProjectSettings(NetworkProjectSettingsId::Create(1).Value()).Value();
            NetworkSessionGeneration session = NetworkSessionGeneration::Create(1).Value();
            ReplicationAuthorityEpoch authority = ReplicationAuthorityEpoch::Create(2).Value();
            std::array<ReplicationWorkShare, 8> grants{};

            WorldFixture() {
                input.profile.maxGlobalInterestWorkPerTick.value = 11;
                input.profile.maxGlobalCaptureWorkPerTick.value = 7;
                input.profile.maxGlobalSchedulingWorkPerTick.value = 10;
                input.profile.maxCapturedObjectsPerTick.value = 3;
            }

            ReplicationWorldBudget Make(std::size_t capacity = 8) const {
                return ReplicationWorldBudget::Create(NetworkProjectSettings::Create(input).Value(), session, authority, 1, capacity)
                    .Value();
            }

            ReplicationPeerDemand Demand(std::uint64_t id, std::uint64_t tick = 0) const {
                constexpr ReplicationWorkDemand full{std::numeric_limits<std::uint64_t>::max(), 1};
                return {{session, authority, NetworkPeerId::Create(id).Value(), 1, tick}, full, full, full, full};
            }
        };
    }  // namespace

    TEST_CASE_METHOD(WorldFixture, "Idle recipients cannot bias a single work unit toward an adjacent busy peer",
                     "[network][world_budget]") {
        input.profile.maxGlobalSchedulingWorkPerTick.value = 1;
        auto world = Make();
        std::array requests{Demand(1), Demand(2), Demand(3), Demand(4), Demand(5), Demand(6), Demand(7), Demand(8)};
        for (std::size_t i = 1; i < requests.size() - 1; ++i)
            requests[i].schedulingMicros = {};
        std::uint64_t first{};
        for (std::uint64_t tick = 0; tick < 80; ++tick) {
            for (auto &row : requests)
                row.cut.tick = tick;
            REQUIRE(world.Reserve(requests, grants).Value().schedulingMicros == 1);
            first += grants.front().Limits().schedulingMicros;
        }
        CHECK(first == 40);
    }

    TEST_CASE_METHOD(WorldFixture, "World work is shared independently of connection iteration order", "[network][world_budget]") {
        auto forward = Make();
        auto reverse = Make();
        std::array requests{Demand(7), Demand(3), Demand(2), Demand(4)};
        auto reordered = requests;
        std::array<ReplicationWorkShare, 4> mirror{};
        std::array<ReplicationWorkLimits, 4> totals{};
        for (std::uint64_t tick = 0; tick < 40; ++tick) {
            for (auto &row : requests)
                row.cut.tick = tick;
            std::ranges::reverse_copy(requests, reordered.begin());
            const ReplicationWorkLimits caps{11, 7, 10, 3};
            REQUIRE(forward.Reserve(requests, grants).Value() == caps);
            REQUIRE(reverse.Reserve(reordered, mirror).Value() == caps);
            for (std::size_t i = 0; i < mirror.size(); ++i) {
                CHECK(grants[i].Cut() == mirror[i].Cut());
                CHECK(grants[i].Limits() == mirror[i].Limits());
                if (i)
                    CHECK(grants[i - 1].Cut().recipient < grants[i].Cut().recipient);
                const auto share = grants[i].Limits();
                totals[i].interestMicros += share.interestMicros;
                totals[i].captureMicros += share.captureMicros;
                totals[i].schedulingMicros += share.schedulingMicros;
                totals[i].capturedObjects += share.capturedObjects;
            }
        }
        for (const auto &total : totals)
            CHECK(total == ReplicationWorkLimits{110, 70, 100, 30});
    }

    TEST_CASE_METHOD(WorldFixture, "An indivisible record earns service without accumulating extra world capacity",
                     "[network][world_budget]") {
        auto world = Make();
        std::array requests{Demand(1), Demand(2)};
        requests[0].schedulingMicros = {10, 10};
        requests[1].interestMicros = {2, 1};
        std::uint64_t first{};
        for (std::uint64_t tick = 0; tick < 40; ++tick) {
            for (auto &row : requests)
                row.cut.tick = tick;
            auto issued = world.Reserve(requests, grants).Value();
            REQUIRE(issued.schedulingMicros <= 10);
            CHECK(grants[0].Limits().interestMicros == 9);
            const auto spent = grants[0].Limits().schedulingMicros;
            CHECK((spent == 0 || spent == 10));
            first += spent;
        }
        CHECK(first == 200);
    }

    TEST_CASE_METHOD(WorldFixture, "Malformed world cuts leave grants and previously earned credit unchanged", "[network][world_budget]") {
        auto world = Make(2);
        std::array requests{Demand(1), Demand(2)};
        requests[0].schedulingMicros = {10, 10};
        REQUIRE(world.Reserve(requests, grants).HasValue());
        const auto previous = grants;
        REQUIRE(world.Reserve(requests, grants).HasError());
        for (auto &row : requests)
            row.cut.tick = std::numeric_limits<std::uint64_t>::max();
        auto invalid = requests;
        SECTION("duplicate peer") {
            invalid[1].cut.recipient = invalid[0].cut.recipient;
        }
        SECTION("mixed tick") {
            --invalid[1].cut.tick;
        }
        SECTION("mixed generation") {
            ++invalid[1].cut.generation;
        }
        SECTION("foreign session") {
            invalid[1].cut.session = NetworkSessionGeneration::Create(9).Value();
        }
        SECTION("unserviceable minimum") {
            invalid[1].captureMicros.minimum = 8;
        }
        SECTION("impossible demand") {
            invalid[1].capturedObjects = {1, 2};
        }
        REQUIRE(world.Reserve(invalid, grants).HasError());
        REQUIRE(world.Reserve(requests, std::span{grants}.first(1)).HasError());
        REQUIRE(world.Reserve(std::array{Demand(1), Demand(2), Demand(3)}, grants).HasError());
        for (std::size_t i = 0; i < previous.size(); ++i) {
            CHECK(previous[i].Cut() == grants[i].Cut());
            CHECK(previous[i].Limits() == grants[i].Limits());
        }
        REQUIRE(world.Reserve(requests, grants).HasValue());
        CHECK(grants[0].Limits().schedulingMicros == 10);
        REQUIRE(world.Reserve(requests, grants).HasError());
    }

    TEST_CASE_METHOD(WorldFixture, "Bulk deltas cannot repeatedly consume required bytes between world work grants",
                     "[network][world_budget][schedule]") {
        input.profile.networkTickRate.value = 10;
        input.profile.targetBytesPerConnection.value = 10;
        input.profile.burstBytesPerConnection.value = 10;
        auto world = Make(2);
        std::array requests{Demand(1, 1), Demand(2, 1)};
        const auto settings = NetworkProjectSettings::Create(input).Value();
        const ReplicationAllowance limits{3, 10, 8, 10};
        auto peer = ReplicationScheduler::Create(settings, requests[0].cut, limits).Value();
        std::array records{ReplicationCandidate{NetworkObjectId::Create(authority, 1, 1).Value(), ReplicationTraffic::Spawn, 1, 1, 1, 10, 1,
                                                10},
                           ReplicationCandidate{NetworkObjectId::Create(authority, 2, 1).Value(), ReplicationTraffic::State, 1, 1, 1, 2, 1,
                                                1}};
        std::uint64_t spare{};
        SECTION("spawn needs the full burst") {}
        SECTION("control reserves only the bytes it needs") {
            records.front().traffic = ReplicationTraffic::Control;
            records.front().bytes = 8;
            spare = 2;
        }
        SECTION("an oversized spawn does not reserve anything") {
            records.front().bytes = 11;
            spare = 2;
        }
        SECTION("ordinary state does not reserve before its deadline") {
            records.front().traffic = ReplicationTraffic::State;
            records.front().priority = 2;
            spare = 2;
        }
        std::array<ReplicationDecision, 2> decisions{};
        REQUIRE(world.Reserve(requests, grants).HasValue());
        REQUIRE(grants.front().Limits().schedulingMicros == 5);
        const auto first = peer.ScheduleReserved(requests.front().cut, grants.front(), records, decisions).Value();
        CHECK(first.bytes == spare);
        CHECK(first.tokensRemaining == 10 - spare);
        CHECK(decisions.back().reason == (spare ? NetworkBudgetOutcome::Selected : NetworkBudgetOutcome::Reserved));

        // The second peer goes idle. Repeating this pattern used to drain two bytes on each odd tick,
        // leaving the full-burst spawn one byte short on every even tick that could actually process it.
        for (auto &row : requests)
            ++row.cut.tick;
        requests.back().schedulingMicros = {};
        REQUIRE(world.Reserve(requests, grants).HasValue());
        REQUIRE(grants.front().Limits().schedulingMicros == 10);
        records.back().eligibleSince = 2;
        const auto next = peer.ScheduleReserved(requests.front().cut, grants.front(), records, decisions).Value();
        if (records.front().traffic <= ReplicationTraffic::Spawn && records.front().bytes <= limits.bytes) {
            CHECK(decisions.front().status == ReplicationSelection::Selected);
            CHECK(next.bytes == records.front().bytes);
            CHECK(next.workMicros == 10);
        }
    }

    TEST_CASE_METHOD(WorldFixture, "A world share limits only its own peer tick and preserves negotiated limits and tokens",
                     "[network][world_budget]") {
        input.profile.targetBytesPerConnection.value = 1;
        input.profile.burstBytesPerConnection.value = 10;
        auto world = Make();
        std::array requests{Demand(1), Demand(2)};
        const auto settings = NetworkProjectSettings::Create(input).Value();
        const ReplicationAllowance limits{3, 10, 8, 7};
        auto peer = ReplicationScheduler::Create(settings, requests[0].cut, limits).Value();
        std::array<ReplicationCandidate, 3> records{};
        for (std::size_t i = 0; i < records.size(); ++i)
            records[i] = {NetworkObjectId::Create(authority, i + 1, 1).Value(), ReplicationTraffic::State, 0, 1, 1, 4, 1, 4};
        records.back().workMicros = 8;
        std::array<ReplicationDecision, 3> decisions{};
        REQUIRE(world.Reserve(requests, grants).HasValue());
        auto &cut = requests[0].cut;
        CHECK(peer.ScheduleReserved(cut, grants[1], records, decisions).HasError());
        input.profile.revision = NetworkProjectProfileRevision::Create(2).Value();
        auto other = Make();
        std::array<ReplicationWorkShare, 2> wrong{};
        REQUIRE(other.Reserve(requests, wrong).HasValue());
        CHECK(peer.ScheduleReserved(cut, wrong.front(), records, decisions).HasError());
        CHECK_FALSE(decisions.front().object.IsValid());
        const auto first = peer.ScheduleReserved(cut, grants[0], records, decisions);
        REQUIRE(first.HasValue());
        CHECK(first.Value().selected == 1);
        CHECK(first.Value().workMicros == 4);
        CHECK(first.Value().oversized == 1);
        CHECK(first.Value().deferred == 1);
        CHECK(first.Value().tokensRemaining == 6);
        CHECK(peer.ScheduleReserved(cut, grants.front(), records, decisions).HasError());
        for (auto &row : requests)
            ++row.cut.tick;
        requests.front().schedulingMicros = {};
        CHECK(peer.ScheduleReserved(cut, grants.front(), records, decisions).HasError());
        REQUIRE(world.Reserve(requests, grants).HasValue());
        auto idle = peer.ScheduleReserved(cut, grants.front(), records, decisions).Value();
        CHECK(idle.selected == 0);
        CHECK(idle.oversized == 1);
        CHECK(idle.deferred == 2);
        CHECK(idle.tokensRemaining == 6);
        for (auto &row : requests)
            ++row.cut.tick;
        requests.front().schedulingMicros = {10, 1};
        requests.back().schedulingMicros = {};
        REQUIRE(world.Reserve(requests, grants).HasValue());
        const auto next = peer.ScheduleReserved(cut, grants.front(), records, decisions).Value();
        CHECK(next.selected == 1);
        CHECK(next.tokensRemaining == 2);
    }

    TEST_CASE_METHOD(WorldFixture, "World reservations and weighted peer dispatch reuse activation storage", "[network][world_budget]") {
        const auto settings = NetworkProjectSettings::Create(input).Value();
        CHECK(ReplicationWorldBudget::Create(settings, session, authority, 1, 0).HasError());
        CHECK(ReplicationWorldBudget::Create(settings, session, authority, 1, input.profile.maxActiveConnections.value + 1).HasError());
        auto original = Make();
        auto world = std::move(original);
        std::array requests{Demand(2), Demand(1), Demand(3)};
        REQUIRE(original.Reserve(requests, grants).HasError());
        const auto first = requests[1].cut;
        auto scheduler = ReplicationScheduler::Create(settings, first, {1, 8, 2, 7}, ReplicationClassWeights{3, 1}).Value();
        const std::array records{ReplicationCandidate{NetworkObjectId::Create(authority, 1, 1).Value(), ReplicationTraffic::State, 0, 1, 1,
                                                      2, 1, 1},
                                 ReplicationCandidate{NetworkObjectId::Create(authority, 2, 1).Value(), ReplicationTraffic::Cosmetic, 0, 1,
                                                      1, 2, 1, 1}};
        std::array<ReplicationDecision, 2> decisions{};
        bool ok = true;
        Tests::AllocationProbe::Measurement allocations{};
        {
            Tests::AllocationProbe::ScopedMeasurement probe;
            for (std::uint64_t tick = 0; tick < 256; ++tick) {
                for (auto &row : requests)
                    row.cut.tick = tick;
                if (world.Reserve(requests, grants).HasError()) {
                    ok = false;
                    break;
                }
                const auto scheduled = scheduler.ScheduleReserved(requests[1].cut, grants[0], records, decisions);
                if (scheduled.HasError() || scheduled.Value().selected != 1) {
                    ok = false;
                    break;
                }
            }
            allocations = probe.Snapshot();
        }
        REQUIRE(ok);
        CHECK(allocations.requests == 0);
    }

    TEST_CASE_METHOD(WorldFixture, "Removed recipients cannot recover previously accumulated credit", "[network][world_budget]") {
        auto world = Make();
        std::array requests{Demand(1), Demand(2)};
        requests[0].schedulingMicros = {10, 10};
        REQUIRE(world.Reserve(requests, grants).HasValue());
        REQUIRE(grants[0].Limits().schedulingMicros == 0);
        const std::array remaining{Demand(2, 1)};
        REQUIRE(world.Reserve(remaining, grants).HasValue());
        for (auto &row : requests)
            row.cut.tick = 2;
        REQUIRE(world.Reserve(requests, grants).HasValue());
        CHECK(grants[0].Limits().schedulingMicros == 0);
    }
}  // namespace Horo::Network
