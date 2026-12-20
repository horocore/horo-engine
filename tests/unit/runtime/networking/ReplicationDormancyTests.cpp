#include "Horo/Network/ReplicationDormancy.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>

namespace Horo::Network {
    namespace {
        struct DormancyFixture {
            InterestQuery cut{NetworkSessionGeneration::Create(1).Value(), ReplicationAuthorityEpoch::Create(2).Value(),
                              NetworkPeerId::Create(3).Value(), 9, 1};
            NetworkProjectSettings settings =
                NetworkProjectSettings::Create(DefaultNetworkProjectSettings(NetworkProjectSettingsId::Create(4).Value()).Value()).Value();
            ReplicationDormancyPolicy policy{{1}, {4}, {6}};
            ReplicationActivity activity = Activity(1);

            ReplicationActivity Activity(std::uint64_t slot) const {
                const auto object = NetworkObjectId::Create(cut.authority, slot, 1).Value();
                return {{ReplicationRoleRevision::Create(1).Value(),
                         cut.session,
                         object,
                         ReplicationSchemaId::Create(7).Value(),
                         {1, 0},
                         ReplicationExecutionRole::AuthorityServer,
                         {},
                         {}},
                        2,
                        1,
                        ReplicationProximity::Distant};
            }

            ReplicationDormancy Make(std::uint64_t slot = 1) const {
                return ReplicationDormancy::Create(settings, cut, Activity(slot).authority.object, policy).Value();
            }

            ReplicationDecision Decision(ReplicationSelection status = ReplicationSelection::Selected) const {
                return {.object = activity.authority.object,
                        .status = status,
                        .cut = cut,
                        .traffic = ReplicationTraffic::State,
                        .eligibleSince = cut.tick};
            }

            void Send(ReplicationDormancy &ledger, std::uint64_t eligibleSince) const {
                auto decision = Decision();
                decision.eligibleSince = eligibleSince;
                REQUIRE(ledger.CommitSent(cut, activity, decision).HasValue());
            }

            ReplicationDormancy Sleeping() {
                auto ledger = Make();
                const auto initial = ledger.Evaluate(cut, activity).Value();
                REQUIRE(initial.wake == ReplicationWake::Entry);
                REQUIRE(initial.fullState);
                REQUIRE(initial.eligibleSince == cut.tick);
                Send(ledger, cut.tick);
                cut.tick += policy.sleepAfter.value;
                const auto idle = ledger.Evaluate(cut, activity).Value();
                REQUIRE(idle.previous == ReplicationFrequency::Reduced);
                REQUIRE(idle.frequency == ReplicationFrequency::Dormant);
                REQUIRE_FALSE(idle.eligibleSince);
                return ledger;
            }
        };
    }  // namespace

    TEST_CASE_METHOD(DormancyFixture, "A required publication wakes immediately and remains eligible through saturation",
                     "[network][dormancy]") {
        auto ledger = Sleeping();
        const auto wakeTick = ++cut.tick;
        ++activity.publicationRevision;
        activity.required = true;
        const auto wake = ledger.Evaluate(cut, activity).Value();
        CHECK(wake.wake == ReplicationWake::Required);
        CHECK(wake.previous == ReplicationFrequency::Dormant);
        CHECK(wake.eligibleSince == wakeTick);
        CHECK(wake.required);
        CHECK_FALSE(wake.fullState);
        for (const auto status : {ReplicationSelection::Deferred, ReplicationSelection::Oversized})
            CHECK(ledger.CommitSent(cut, activity, Decision(status)).HasError());
        activity.required = false;
        ++activity.publicationRevision;
        cut.tick += 1000;
        const auto delayed = ledger.Evaluate(cut, activity).Value();
        CHECK(delayed.eligibleSince == wakeTick);
        CHECK(delayed.required);
        CHECK(delayed.frequency != ReplicationFrequency::Dormant);
        Send(ledger, wakeTick);
        CHECK(ledger.CommitSent(cut, activity, Decision()).HasError());
        ++cut.tick;
        CHECK_FALSE(ledger.Evaluate(cut, activity).Value().eligibleSince);
    }

    TEST_CASE_METHOD(DormancyFixture, "Only a selected state or spawn can retire a required wake", "[network][dormancy]") {
        auto ledger = Sleeping();
        const auto wakeTick = ++cut.tick;
        ++activity.publicationRevision;
        activity.required = true;
        auto scheduler = ReplicationScheduler::Create(settings, cut, {1, 100, 4, 100}).Value();
        const auto select = [&](ReplicationTraffic traffic) {
            const auto pending = ledger.Evaluate(cut, activity).Value();
            REQUIRE(pending.eligibleSince == wakeTick);
            REQUIRE(pending.required);
            const std::array candidates{ReplicationCandidate{activity.authority.object, traffic, *pending.eligibleSince, 1, 1, 1, 1, 1}};
            std::array<ReplicationDecision, 1> output{};
            REQUIRE(scheduler.Schedule(cut, candidates, output).Value().selected == 1);
            return output.front();
        };
        for (auto traffic : {ReplicationTraffic::Cosmetic, ReplicationTraffic::Control}) {
            const auto unrelated = select(traffic);
            CHECK(ledger.CommitSent(cut, activity, unrelated).HasError());
            activity.required = false;
            ++cut.tick;
        }
        SECTION("state update") {
            const auto update = select(ReplicationTraffic::State);
            REQUIRE(ledger.CommitSent(cut, activity, update).HasValue());
        }
        SECTION("full spawn") {
            const auto spawn = select(ReplicationTraffic::Spawn);
            REQUIRE(ledger.CommitSent(cut, activity, spawn).HasValue());
        }
        ++cut.tick;
        const auto clean = ledger.Evaluate(cut, activity).Value();
        CHECK_FALSE(clean.eligibleSince);
        CHECK_FALSE(clean.required);
    }

    TEST_CASE_METHOD(DormancyFixture, "Distant updates coalesce without resetting cadence and nearby movement accelerates them",
                     "[network][dormancy]") {
        auto ledger = Make();
        REQUIRE(ledger.Evaluate(cut, activity).HasValue());
        Send(ledger, cut.tick);
        for (cut.tick = 2; cut.tick < 5; ++cut.tick) {
            ++activity.publicationRevision;
            CHECK_FALSE(ledger.Evaluate(cut, activity).Value().eligibleSince);
        }
        CHECK(ledger.Evaluate(cut, activity).Value().eligibleSince == 5u);
        Send(ledger, cut.tick);
        ++cut.tick;
        ++activity.publicationRevision;
        CHECK_FALSE(ledger.Evaluate(cut, activity).Value().eligibleSince);
        ++cut.tick;
        activity.proximity = ReplicationProximity::Near;
        const auto near = ledger.Evaluate(cut, activity).Value();
        CHECK(near.previous == ReplicationFrequency::Reduced);
        CHECK(near.frequency == ReplicationFrequency::Active);
        CHECK(near.eligibleSince == cut.tick);
        Send(ledger, cut.tick);
        ++cut.tick;
        activity.proximity = ReplicationProximity::Irrelevant;
        ++activity.publicationRevision;
        activity.required = true;
        const auto hidden = ledger.Evaluate(cut, activity).Value();
        CHECK(hidden.frequency == ReplicationFrequency::Irrelevant);
        CHECK_FALSE(hidden.eligibleSince);
        ++cut.tick;
        activity.proximity = ReplicationProximity::Distant;
        const auto reentry = ledger.Evaluate(cut, activity).Value();
        CHECK(reentry.wake == ReplicationWake::Entry);
        CHECK(reentry.fullState);
        CHECK(reentry.eligibleSince == cut.tick);
    }

    TEST_CASE_METHOD(DormancyFixture, "Ownership and descriptor replacement invalidate dormant decisions", "[network][dormancy]") {
        auto ledger = Sleeping();
        const auto previous = activity;
        ++cut.tick;
        SECTION("Owner always uses the active tier") {
            activity.authority.autonomousOwner = cut.recipient;
            CHECK(ledger.Evaluate(cut, activity).HasError());
            activity.authority.revision = ReplicationRoleRevision::Create(2).Value();
            const auto update = ledger.Evaluate(cut, activity).Value();
            CHECK(update.wake == ReplicationWake::Ownership);
            CHECK(update.frequency == ReplicationFrequency::Active);
            CHECK(update.fullState);
        }
        SECTION("A new schema requires a fresh descriptor generation") {
            ++activity.authority.schemaVersion.minor;
            CHECK(ledger.Evaluate(cut, activity).HasError());
            ++activity.descriptorGeneration;
            const auto update = ledger.Evaluate(cut, activity).Value();
            CHECK(update.wake == ReplicationWake::Descriptor);
            CHECK(update.fullState);
        }
        CHECK(ledger.CommitSent(cut, previous, Decision()).HasError());
        Send(ledger, cut.tick);
        ++cut.tick;
        CHECK(ledger.Evaluate(cut, previous).HasError());
        CHECK_FALSE(ledger.Evaluate(cut, activity).Value().eligibleSince);
    }

    TEST_CASE_METHOD(DormancyFixture, "A selection cannot retire another recipient or tick's pending state", "[network][dormancy]") {
        auto ledger = Make();
        const auto first = ledger.Evaluate(cut, activity).Value();
        REQUIRE(first.eligibleSince);
        auto foreign = cut;
        SECTION("another peer") {
            foreign.recipient = NetworkPeerId::Create(4).Value();
        }
        SECTION("an earlier tick") {
            ++cut.tick;
            REQUIRE(ledger.Evaluate(cut, activity).Value().eligibleSince == first.eligibleSince);
        }
        SECTION("another generation") {
            ++foreign.generation;
        }
        SECTION("another session") {
            foreign.session = NetworkSessionGeneration::Create(2).Value();
        }

        const std::array candidates{
            ReplicationCandidate{activity.authority.object, ReplicationTraffic::State, *first.eligibleSince, 1, 1, 1, 1, 1}};
        std::array<ReplicationDecision, 1> output{};
        auto other = ReplicationScheduler::Create(settings, foreign, {1, 100, 4, 100}).Value();
        REQUIRE(other.Schedule(foreign, candidates, output).Value().selected == 1);
        REQUIRE(ledger.CommitSent(cut, activity, output.front()).HasError());

        ++cut.tick;
        const auto pending = ledger.Evaluate(cut, activity).Value();
        CHECK(pending.eligibleSince == first.eligibleSince);
        CHECK(pending.required);
        CHECK(pending.fullState);
        auto current = ReplicationScheduler::Create(settings, cut, {1, 100, 4, 100}).Value();
        REQUIRE(current.Schedule(cut, candidates, output).Value().selected == 1);
        REQUIRE(ledger.CommitSent(cut, activity, output.front()).HasValue());
    }

    TEST_CASE_METHOD(DormancyFixture, "Dormancy handoff requires the exact continuous eligibility tick", "[network][dormancy]") {
        auto ledger = Make();
        const auto first = ledger.Evaluate(cut, activity).Value();
        REQUIRE(first.eligibleSince);
        const auto newer = ++cut.tick;
        const auto deadline = settings.Profile().maxEligibleStarvationTicks.value;
        SECTION("a fresh candidate cannot retire an older required update") {}
        SECTION("different eligibility ticks have the same saturated age") {
            cut.tick += deadline;
        }
        const auto pending = ledger.Evaluate(cut, activity).Value();
        REQUIRE(pending.required);
        REQUIRE(pending.fullState);
        REQUIRE(pending.eligibleSince == first.eligibleSince);
        const auto select = [&](std::uint64_t since) {
            auto scheduler = ReplicationScheduler::Create(settings, cut, {1, 100, 4, 100}).Value();
            const std::array candidates{ReplicationCandidate{activity.authority.object, ReplicationTraffic::State, since, 1, 1, 1, 1, 1}};
            std::array<ReplicationDecision, 1> output{};
            REQUIRE(scheduler.Schedule(cut, candidates, output).Value().selected == 1);
            return output.front();
        };
        const auto unrelated = select(newer);
        const auto current = select(*pending.eligibleSince);
        if (cut.tick != newer) {
            CHECK(unrelated.age == deadline);
            CHECK(current.age == unrelated.age);
        }
        CHECK(ledger.CommitSent(cut, activity, unrelated).HasError());
        REQUIRE(ledger.CommitSent(cut, activity, current).HasValue());
        ++cut.tick;
        const auto clean = ledger.Evaluate(cut, activity).Value();
        CHECK_FALSE(clean.eligibleSince);
        CHECK_FALSE(clean.required);
        CHECK_FALSE(clean.fullState);
    }

    TEST_CASE_METHOD(DormancyFixture, "Coalescing leaves a deferred object older than a competing fresh publication",
                     "[network][dormancy]") {
        auto scheduler = ReplicationScheduler::Create(settings, cut, {1, 100, 4, 100}).Value();
        std::array ledgers{Make(1), Make(2)};
        std::array facts{Activity(1), Activity(2)};
        std::array<ReplicationCandidate, 2> candidates{};
        std::array<ReplicationDecision, 2> output{};
        for (cut.tick = 1; cut.tick <= 20; ++cut.tick) {
            for (std::size_t i = 0; i < ledgers.size(); ++i) {
                ++facts[i].publicationRevision;
                facts[i].required = true;
                const auto state = ledgers[i].Evaluate(cut, facts[i]).Value();
                REQUIRE(state.eligibleSince);
                candidates[i] = {facts[i].authority.object, ReplicationTraffic::State, *state.eligibleSince, 1, 1, 1, 1, 1};
            }
            const auto report = scheduler.Schedule(cut, candidates, output).Value();
            REQUIRE(report.selected == 1u);
            const auto chosen = output.front().sourceIndex;
            CHECK(chosen == (cut.tick - 1) % 2);
            REQUIRE(ledgers[chosen].CommitSent(cut, facts[chosen], output.front()).HasValue());
        }
    }

    TEST_CASE_METHOD(DormancyFixture, "Dormancy rejects invalid profiles, foreign cuts, stale handoffs and retired objects",
                     "[network][dormancy]") {
        const auto object = activity.authority.object;
        CHECK(ReplicationDormancy::Create(settings, cut, object, {{0}, {2}, {6}}).HasError());
        CHECK(ReplicationDormancy::Create(settings, cut, object, {{3}, {2}, {6}}).HasError());
        CHECK(ReplicationDormancy::Create(settings, cut, object, {{1}, {121}, {200}}).HasError());
        CHECK(ReplicationDormancy::Create(settings, cut, object, {{1}, {4}, {0}}).HasError());
        auto ledger = Make();
        REQUIRE(ledger.Evaluate(cut, activity).HasValue());
        CHECK(ledger.Evaluate(cut, activity).HasError());
        auto stale = cut;
        ++stale.generation;
        ++stale.tick;
        CHECK(ledger.Evaluate(stale, activity).HasError());
        CHECK(ledger.CommitSent(stale, activity, Decision()).HasError());
        ++cut.tick;
        auto replacement = activity;
        replacement.authority.object = object.NextGeneration().Value();
        CHECK(ledger.Evaluate(cut, replacement).HasError());
        replacement = activity;
        replacement.authority.role = ReplicationExecutionRole::SimulatedClient;
        replacement.authority.localPeer = cut.recipient;
        CHECK(ledger.Evaluate(cut, replacement).HasError());
        CHECK(ledger.Evaluate(cut, activity).Value().eligibleSince == 1u);
        Send(ledger, 1);
        cut.tick = std::numeric_limits<std::uint64_t>::max();
        REQUIRE(ledger.Evaluate(cut, activity).Value().frequency == ReplicationFrequency::Dormant);
        ledger.Shutdown();
        CHECK(ledger.Evaluate(cut, activity).HasError());
        CHECK(ledger.CommitSent(cut, activity, Decision()).HasError());
    }

    TEST_CASE_METHOD(DormancyFixture, "A waiting optional update can become required without a second change", "[network][dormancy]") {
        auto ledger = Make();
        REQUIRE(ledger.Evaluate(cut, activity).HasValue());
        Send(ledger, cut.tick);
        ++cut.tick;
        ++activity.publicationRevision;
        CHECK_FALSE(ledger.Evaluate(cut, activity).Value().eligibleSince);
        ++cut.tick;
        activity.required = true;
        const auto promoted = ledger.Evaluate(cut, activity).Value();
        CHECK(promoted.wake == ReplicationWake::Required);
        CHECK(promoted.eligibleSince == cut.tick);
        ++cut.tick;
        activity.proximity = ReplicationProximity::Near;
        const auto waiting = ledger.Evaluate(cut, activity).Value();
        CHECK(waiting.wake == ReplicationWake::None);
        CHECK(waiting.eligibleSince == promoted.eligibleSince);
        auto old = activity;
        --old.publicationRevision;
        ++cut.tick;
        CHECK(ledger.Evaluate(cut, old).HasError());
        CHECK(ledger.Evaluate(cut, activity).Value().eligibleSince == promoted.eligibleSince);
        REQUIRE(promoted.eligibleSince);
        Send(ledger, *promoted.eligibleSince);
        ++cut.tick;
        const auto clean = ledger.Evaluate(cut, activity).Value();
        CHECK_FALSE(clean.required);
        CHECK_FALSE(clean.eligibleSince);
    }

    TEST_CASE_METHOD(DormancyFixture, "Ordinary dormant wake, role refresh, and revocation update pending age exactly once",
                     "[network][dormancy]") {
        auto ledger = Sleeping();
        ++cut.tick;
        ++activity.publicationRevision;
        const auto changed = ledger.Evaluate(cut, activity).Value();
        CHECK(changed.wake == ReplicationWake::Changed);
        CHECK(changed.eligibleSince == cut.tick);
        CHECK_FALSE(changed.required);
        ++cut.tick;
        activity.authority.revision = ReplicationRoleRevision::Create(2).Value();
        const auto transfer = ledger.Evaluate(cut, activity).Value();
        CHECK(transfer.wake == ReplicationWake::Ownership);
        CHECK(transfer.fullState);
        CHECK(transfer.eligibleSince == changed.eligibleSince);
        ++cut.tick;
        activity.proximity = ReplicationProximity::Irrelevant;
        CHECK_FALSE(ledger.Evaluate(cut, activity).Value().eligibleSince);
        CHECK(ledger.CommitSent(cut, activity, Decision()).HasError());
        ++cut.tick;
        activity.proximity = ReplicationProximity::Near;
        CHECK(ledger.Evaluate(cut, activity).Value().eligibleSince == cut.tick);
        ledger.Shutdown();
        ledger.Shutdown();
        CHECK(ledger.CommitSent(cut, activity, Decision()).HasError());
        ++cut.tick;
        CHECK(ledger.Evaluate(cut, activity).HasError());
    }
}  // namespace Horo::Network
